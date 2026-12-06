<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-rules

phosphor-rules is the generic window and context rule engine. It has one composable match-expression language, one
registry of actions, one serialization format, and one evaluation pipeline with a match cache.

## Responsibility

The library matches a window or a context against a set of rules, and resolves the actions that apply. It has no QML
and no D-Bus. `RuleStore` is its only QObject.

The library has no action vocabulary. The `ActionRegistry` starts empty. The library or app that owns the meaning of
an action registers its descriptor and its evaluator scopes at the composition root of each process, before a rule
loads.

## Key types

| Header | Purpose |
|---|---|
| `MatchTypes.h` | `Field` / `Operator` enums and strict string conversion |
| `WindowQuery.h` | The attribute bag that an expression is evaluated against |
| `MatchExpression.h` | Composable leaf/composite predicate tree, JSON, cached regex |
| `RuleAction.h` | `RuleAction`, `ActionDescriptor`, `ParamSchema`, `EvaluatorScope` and `ActionRegistry` |
| `Rule.h` | `{ id, name, enabled, priority, match, actions, managed }` |
| `RuleSet.h` | Ordered collection, monotonic revision, `rules.json` I/O |
| `RuleEvaluator.h` | Descending-priority resolution and the `(windowId, revision)` match cache |

## Use

```cpp
#include <PhosphorRules/PhosphorRules.h>

using namespace PhosphorRules;

// At the composition root: register the vocabulary once.
ActionRegistry::instance().registerAction(ActionDescriptor{
    .type = QStringLiteral("setColor"),
    .slotFor = [](const QJsonObject&) { return QStringLiteral("color"); },
    .validate = [](const QJsonObject& p) { return p.value(QStringLiteral("value")).isString(); },
    .allowedKeys = {QStringLiteral("value")},
});

RuleAction color;
color.type = QStringLiteral("setColor");
color.params.insert(QStringLiteral("value"), QStringLiteral("#ff336699"));

Rule rule;
rule.id = QUuid::createUuid();
rule.name = QStringLiteral("example color");
rule.priority = 100;
rule.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, QStringLiteral("org.example.App"));
rule.actions = {color};

RuleSet set;
set.addRule(rule);             // false if the rule is invalid or its id is taken
RuleEvaluator evaluator(set);  // the caller keeps the set alive

WindowQuery query;
query.appId = QStringLiteral("org.example.App");
const ResolvedActions result = evaluator.resolve(query);
if (const std::optional<RuleAction> applied = result.slot(QStringLiteral("color"))) {
    // apply applied->params
}
```

## Evaluation model

`RuleEvaluator::resolve()` walks the rule set in **descending priority**. A stable sort breaks ties by list order.
For each matching enabled rule, it keeps the **first action that fills each slot**. Actions in different slots
stack. The evaluator ignores a second action for a slot that is already filled. A matching rule with a terminal
action in the evaluator's terminal scope stops the walk.

`ResolvedActions` makes a difference between a **slot-unfilled** result (`std::nullopt`) and a
**slot-filled-with-empty-params** result.

An empty `All{}` match expression is the **always-true catch-all**.

## Evaluator scopes

A consumer runs one `RuleEvaluator` for each slice of the rule set that it resolves. An `EvaluatorScope` describes
one of them as data: the terminal types that it honors, and the actions that it resolves (by domain and by tag).
`RuleEvaluator::useEvaluatorScope(scope)` reads the terminal types from it. `Rule::validationIssues()` reads
every registered scope to flag an action that a co-located terminal action cancels.

## Serialization

`RuleSet` reads and writes `rules.json` at `"_version": 4`. `fromJson` **refuses** all other versions. Schema
migration is the job of the config layer, never of the library. A malformed rule, or an action of a registered type
whose params its descriptor rejects, is dropped with a logged diagnostic, and the set still loads.

An action of a type that the process did not register is kept as it is, with a warning, and written back unchanged.
No evaluator resolves it. Thus a process that registers only part of a vocabulary cannot delete the rest from the
file.

## Dependencies

- `Qt6::Core` (no `Qt6::Gui`)
- `PhosphorProtocol::Types`: PUBLIC, for `WindowType`
- `PhosphorIdentity`: PRIVATE, supplies the `AppIdMatches` operator

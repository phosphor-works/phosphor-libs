// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The action registry as machinery: it starts empty, it holds what a
// consumer registers, and it answers the structural questions (slot,
// terminal flag, domain, tags, param kinds, evaluator scopes) from the
// registered data alone.

#include "RuleTestHelpers.h"

#include <QTest>

using namespace PhosphorRules;
using namespace PhosphorRules::TestHelpers;
using namespace PhosphorRules::TestVocabulary;

class TestActionRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The library ships no vocabulary: before a consumer registers one, the
    /// registry holds no action and no evaluator scope. Runs first, before
    /// anything in this process registers.
    void libraryRegistersNothingByDefault()
    {
        const ActionRegistry& registry = ActionRegistry::instance();
        QVERIFY(registry.registeredTypes().isEmpty());
        QVERIFY(registry.evaluatorScopes().isEmpty());

        // With nothing registered, the strict action loader rejects any type.
        QVERIFY(!RuleAction::fromJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("anything")}}).has_value());
    }

    void registerAndUnregister()
    {
        ActionRegistry& registry = ActionRegistry::instance();
        registry.registerAction(ActionDescriptor{
            .type = QStringLiteral("sample"),
            .slotFor =
                [](const QJsonObject&) {
                    return QStringLiteral("sample-slot");
                },
            .domain = ActionDomain::Context,
            .params = {ParamSchema{.key = QStringLiteral("v"), .kind = QStringLiteral("pickerOfMine")}},
            .tags = {QStringLiteral("mine")},
        });
        QVERIFY(registry.isRegistered(QStringLiteral("sample")));
        const RuleAction action{QStringLiteral("sample"), {}};
        QCOMPARE(registry.slotFor(action), QStringLiteral("sample-slot"));
        QVERIFY(registry.validate(action));
        QVERIFY(!registry.isTerminal(action));
        QCOMPARE(registry.domainFor(action), ActionDomain::Context);
        QVERIFY(registry.hasTag(QStringLiteral("sample"), QLatin1StringView("mine")));
        QCOMPARE(registry.typesWithTag(QLatin1StringView("mine")), QStringList{QStringLiteral("sample")});
        QCOMPARE(registry.paramKeyOfKind(QStringLiteral("sample"), QLatin1StringView("pickerOfMine")),
                 QStringLiteral("v"));

        QVERIFY(registry.unregisterAction(QStringLiteral("sample")));
        QVERIFY(!registry.unregisterAction(QStringLiteral("sample")));
        QVERIFY(!registry.isRegistered(QStringLiteral("sample")));
        QVERIFY(!registry.validate(action));
        QCOMPARE(registry.slotFor(action), QString());
        QCOMPARE(registry.domainFor(action), ActionDomain::Window);
    }

    /// A non-terminal action that resolves to no slot is not valid.
    void validateNeedsASlotForNonTerminalActions()
    {
        ActionRegistry& registry = ActionRegistry::instance();
        registry.registerAction(ActionDescriptor{
            .type = QStringLiteral("slotless"),
            .slotFor =
                [](const QJsonObject&) {
                    return QString();
                },
        });
        QVERIFY(!registry.validate(RuleAction{QStringLiteral("slotless"), {}}));
        QVERIFY(registry.unregisterAction(QStringLiteral("slotless")));
    }

    void evaluatorScopesAreSortedAndReplaceable()
    {
        ActionRegistry& registry = ActionRegistry::instance();
        registry.registerEvaluatorScope(EvaluatorScope{.name = QStringLiteral("zeta")});
        registry.registerEvaluatorScope(EvaluatorScope{.name = QStringLiteral("alpha")});
        registry.registerEvaluatorScope(
            EvaluatorScope{.name = QStringLiteral("zeta"), .terminalTypes = {QStringLiteral("x")}});
        const QList<EvaluatorScope> scopes = registry.evaluatorScopes();
        QCOMPARE(scopes.size(), 2);
        QCOMPARE(scopes.at(0).name, QStringLiteral("alpha"));
        QCOMPARE(scopes.at(1).name, QStringLiteral("zeta"));
        QCOMPARE(registry.evaluatorScope(QStringLiteral("zeta"))->terminalTypes, QStringList{QStringLiteral("x")});
        QVERIFY(registry.unregisterEvaluatorScope(QStringLiteral("zeta")));
        QVERIFY(registry.unregisterEvaluatorScope(QStringLiteral("alpha")));
        QVERIFY(!registry.unregisterEvaluatorScope(QStringLiteral("alpha")));
        QVERIFY(!registry.evaluatorScope(QStringLiteral("alpha")).has_value());
    }

    /// The scope filters: domain, include tags, exclude tags, terminals, and
    /// an unregistered type that no scope resolves.
    void scopeResolvesReadsOnlyTheRegisteredData()
    {
        registerTestVocabulary();
        const ActionRegistry& registry = ActionRegistry::instance();
        const EvaluatorScope all = *registry.evaluatorScope(QString(Scope::All));
        const EvaluatorScope placement = *registry.evaluatorScope(QString(Scope::Placement));
        const EvaluatorScope appearance = *registry.evaluatorScope(QString(Scope::Appearance));

        QVERIFY(registry.scopeResolves(all, excludeAnimationsAction()));
        QVERIFY(registry.scopeResolves(all, engineMode(QStringLiteral("m"))));

        QVERIFY(registry.scopeResolves(placement, floatAction()));
        QVERIFY(!registry.scopeResolves(placement, setOpacity(0.5))); // excluded tag
        QVERIFY(!registry.scopeResolves(placement, innerGap(4))); // context domain
        QVERIFY(!registry.scopeResolves(placement, excludeDecorationsAction())); // terminal

        QVERIFY(registry.scopeResolves(appearance, borderWidth(2)));
        QVERIFY(!registry.scopeResolves(appearance, floatAction())); // lacks the included tag

        const RuleAction unknown{QStringLiteral("someoneElsesAction"), {}};
        QVERIFY(!registry.scopeResolves(all, unknown));
    }

    /// An evaluator takes its terminal scope from the registered data.
    void evaluatorHonoursTheRegisteredScope()
    {
        registerTestVocabulary();
        RuleSet set;
        const MatchExpression any;
        QVERIFY(set.addRule(makeRule(QStringLiteral("deco"), 10, any, {excludeDecorationsAction()})));
        QVERIFY(set.addRule(makeRule(QStringLiteral("float"), 5, any, {floatAction()})));
        RuleEvaluator evaluator(set);
        evaluator.useEvaluatorScope(*ActionRegistry::instance().evaluatorScope(QString(Scope::Placement)));
        WindowQuery q;
        q.appId = QStringLiteral("org.example.app");
        const ResolvedActions resolved = evaluator.resolve(q);
        QVERIFY(!resolved.isExcluded());
        QVERIFY(resolved.hasSlot(QString(ActionSlot::Float)));
    }
};

QTEST_GUILESS_MAIN(TestActionRegistry)
#include "test_actionregistry.moc"

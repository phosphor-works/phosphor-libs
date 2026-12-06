// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/WindowQuery.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

#include "TestVocabulary.h"

using namespace PhosphorRules;
using namespace PhosphorRules::TestVocabulary;

namespace {

QJsonObject leafJson(const QString& field, const QString& op, const QJsonValue& value)
{
    return QJsonObject{{QStringLiteral("field"), field}, {QStringLiteral("op"), op}, {QStringLiteral("value"), value}};
}

} // namespace

class TestFieldRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:

    void init()
    {
        unregisterTestFields();
    }

    void cleanup()
    {
        unregisterTestFields();
    }

    // ── The registry ──────────────────────────────────────────────────

    void testStartsEmpty()
    {
        // The library registers no field of its own: every domain term comes
        // from the consumer that owns it.
        QVERIFY(FieldRegistry::instance().registeredFields().isEmpty());
        QCOMPARE(allFields().size(), BuiltinFieldCount);
    }

    void testRegisteredFieldBehavesAsBuiltin()
    {
        registerTestFields();
        const FieldRegistry& registry = FieldRegistry::instance();
        QCOMPARE(registry.registeredFields(),
                 (QList<Field>{TestField::Group, TestField::IsPinned, TestField::Stage, TestField::Load}));
        QCOMPARE(allFields().size(), BuiltinFieldCount + 4);
        QCOMPARE(allFields().last(), TestField::Load);

        QCOMPARE(fieldToString(TestField::Stage), QStringLiteral("stage"));
        QCOMPARE(fieldFromString(QStringLiteral("STAGE")), TestField::Stage);
        QCOMPARE(fieldFromString(QStringLiteral("isPinned")), TestField::IsPinned);
        QVERIFY(fieldIsKnown(TestField::Group));

        QVERIFY(fieldIsString(TestField::Group));
        QVERIFY(fieldIsBool(TestField::IsPinned));
        QVERIFY(fieldIsNumeric(TestField::Load));
        QVERIFY(!fieldIsContext(TestField::Group));
        QVERIFY(fieldIsContext(TestField::Stage));
        QVERIFY(fieldIsContext(TestField::Load));

        QVERIFY(windowSourcedFields().contains(TestField::Group));
        QVERIFY(windowSourcedFields().contains(TestField::IsPinned));
        QVERIFY(!windowSourcedFields().contains(TestField::Stage));
        QVERIFY(!windowSourcedFields().contains(TestField::Load));

        // Its own operator list where it has one, else the operators of its kind.
        QCOMPARE(operatorsFor(TestField::Stage), QList<Operator>{Operator::Equals});
        QCOMPARE(operatorsFor(TestField::Load),
                 (QList<Operator>{Operator::Equals, Operator::GreaterThan, Operator::LessThan}));
        QVERIFY(!operatorsFor(TestField::Group).contains(Operator::AppIdMatches));
        QVERIFY(operatorsFor(TestField::Group).contains(Operator::Regex));
    }

    void testUnknownFieldHasNothing()
    {
        const Field unknown{FirstRegisteredField + 99};
        QVERIFY(!fieldIsKnown(unknown));
        QVERIFY(fieldToString(unknown).isEmpty());
        QVERIFY(!fieldType(unknown).has_value());
        QVERIFY(!fieldIsContext(unknown));
        QVERIFY(operatorsFor(unknown).isEmpty());
        QVERIFY(!fieldFromString(QStringLiteral("group")).has_value());
    }

    void testRefusesBadDefinitions()
    {
        FieldRegistry& registry = FieldRegistry::instance();
        // An id in the built-in range.
        QVERIFY(!registry.registerField(FieldDefinition{.field = Field::Title, .wire = QStringLiteral("x")}));
        QVERIFY(!registry.registerField(
            FieldDefinition{.field = Field{FirstRegisteredField - 1}, .wire = QStringLiteral("x")}));
        // No wire string.
        QVERIFY(!registry.registerField(FieldDefinition{.field = TestField::Group}));
        // The wire string of a built-in field, in any case.
        QVERIFY(!registry.registerField(FieldDefinition{.field = TestField::Group, .wire = QStringLiteral("TITLE")}));
        QVERIFY(registry.registeredFields().isEmpty());

        // The wire string of another registered id.
        QVERIFY(registry.registerField(FieldDefinition{.field = TestField::Group, .wire = QStringLiteral("group")}));
        QVERIFY(
            !registry.registerField(FieldDefinition{.field = TestField::IsPinned, .wire = QStringLiteral("Group")}));
        QCOMPARE(registry.registeredFields(), QList<Field>{TestField::Group});
    }

    void testReplaceAndUnregister()
    {
        FieldRegistry& registry = FieldRegistry::instance();
        QVERIFY(registry.registerField(FieldDefinition{.field = TestField::Group,
                                                       .wire = QStringLiteral("group"),
                                                       .source = FieldSource::Window}));
        // Registering the same id again replaces it, wire string and source too.
        QVERIFY(registry.registerField(FieldDefinition{.field = TestField::Group,
                                                       .wire = QStringLiteral("team"),
                                                       .source = FieldSource::Context}));
        QVERIFY(!fieldFromString(QStringLiteral("group")).has_value());
        QCOMPARE(fieldFromString(QStringLiteral("team")), TestField::Group);
        QVERIFY(!windowSourcedFields().contains(TestField::Group));
        QVERIFY(fieldIsContext(TestField::Group));

        QVERIFY(registry.unregisterField(TestField::Group));
        QVERIFY(!registry.unregisterField(TestField::Group));
        QVERIFY(!fieldFromString(QStringLiteral("team")).has_value());
        QVERIFY(!fieldIsKnown(TestField::Group));
    }

    // ── WindowQuery ───────────────────────────────────────────────────

    void testQueryCarriesRegisteredValues()
    {
        registerTestFields();
        WindowQuery q;
        // A field with no value and no default is absent. One with an empty
        // default is present, like a built-in context string.
        QVERIFY(!q.valueForField(TestField::Group).has_value());
        QVERIFY(!q.valueForField(TestField::Load).has_value());
        QVERIFY(q.valueForField(TestField::Stage).has_value());
        QVERIFY(q.valueForField(TestField::Stage)->toString().isEmpty());
        QVERIFY(!q.hasWindow());

        q.registeredValues.insert(TestField::Stage, QString(StageToken::Live));
        q.registeredValues.insert(TestField::Load, 3);
        QCOMPARE(q.valueForField(TestField::Stage)->toString(), QStringLiteral("live"));
        QCOMPARE(q.valueForField(TestField::Load)->toInt(), 3);
        // Context values make no window.
        QVERIFY(!q.hasWindow());

        q.registeredValues.insert(TestField::IsPinned, false);
        QVERIFY(q.hasWindow());
        QCOMPARE(q.valueForField(TestField::IsPinned)->toBool(), false);
    }

    void testQueryIgnoresUnregisteredValues()
    {
        WindowQuery q;
        q.registeredValues.insert(TestField::Group, QStringLiteral("a"));
        // Not registered: absent, and no window.
        QVERIFY(!q.valueForField(TestField::Group).has_value());
        QVERIFY(!q.hasWindow());
        registerTestFields();
        QCOMPARE(q.valueForField(TestField::Group)->toString(), QStringLiteral("a"));
        QVERIFY(q.hasWindow());
    }

    // ── MatchExpression on registered fields ──────────────────────────

    void testLeafOnRegisteredFieldEvaluates()
    {
        registerTestFields();
        const auto live = MatchExpression::makeLeaf(TestField::Stage, Operator::Equals, QString(StageToken::Live));
        const auto busy = MatchExpression::makeLeaf(TestField::Load, Operator::GreaterThan, 1);
        const auto pinned = MatchExpression::makeLeaf(TestField::IsPinned, Operator::Equals, true);
        QVERIFY(live.isValid());
        QVERIFY(busy.isValid());
        QVERIFY(pinned.isValid());
        QVERIFY(live.isContextOnly());
        QVERIFY(busy.isContextOnly());
        QVERIFY(!pinned.isContextOnly());

        WindowQuery q;
        QVERIFY(!live.evaluate(q));
        QVERIFY(!busy.evaluate(q)); // absent count
        QVERIFY(!pinned.evaluate(q));
        q.registeredValues.insert(TestField::Stage, QString(StageToken::Live));
        q.registeredValues.insert(TestField::Load, 2);
        q.registeredValues.insert(TestField::IsPinned, true);
        QVERIFY(live.evaluate(q));
        QVERIFY(busy.evaluate(q));
        QVERIFY(pinned.evaluate(q));

        // A negated absent window field matches, as for a built-in one: the
        // context resolvers refuse it through windowSourcedFields().
        const auto notPinned = MatchExpression::makeNone({pinned});
        QVERIFY(notPinned.evaluate(WindowQuery{}));
        QVERIFY(notPinned.negatesAnyField(windowSourcedFields()));
    }

    void testRegisteredOperatorsAreEnforced()
    {
        registerTestFields();
        // Stage allows Equals alone, so a substring leaf is invalid and the
        // loader drops it.
        QVERIFY(!MatchExpression::makeLeaf(TestField::Stage, Operator::Contains, QStringLiteral("li")).isValid());
        QVERIFY(!MatchExpression::fromJson(
                     leafJson(QStringLiteral("stage"), QStringLiteral("contains"), QStringLiteral("li")))
                     .has_value());
        // Group takes the string operators of its kind, but not AppIdMatches.
        QVERIFY(MatchExpression::makeLeaf(TestField::Group, Operator::Contains, QStringLiteral("a")).isValid());
        QVERIFY(!MatchExpression::makeLeaf(TestField::Group, Operator::AppIdMatches, QStringLiteral("a")).isValid());
        // The numeric checks apply to a registered Int field.
        QVERIFY(!MatchExpression::makeLeaf(TestField::Load, Operator::Equals, QStringLiteral("abc")).isValid());
        QVERIFY(!MatchExpression::makeLeaf(TestField::Load, Operator::Equals, 1.5).isValid());
        // The empty Equals check applies to a registered context string field.
        QVERIFY(!MatchExpression::makeLeaf(TestField::Stage, Operator::Equals, QString()).isValid());
    }

    void testRegisteredLeafJsonRoundTrip()
    {
        registerTestFields();
        const QJsonObject json = leafJson(QStringLiteral("stage"), QStringLiteral("equals"), QStringLiteral("draft"));
        const auto expr = MatchExpression::fromJson(json);
        QVERIFY(expr.has_value());
        QVERIFY(!expr->isOpaque());
        QCOMPARE(expr->predicate().field, TestField::Stage);
        QCOMPARE(expr->toJson(), json);
    }

    // ── Opaque leaves ─────────────────────────────────────────────────

    void testUnknownFieldLeafIsKeptOpaque()
    {
        // No field is registered: "stage" is unknown here. The leaf loads,
        // never matches, and writes back exactly as it was.
        const QJsonObject unknownLeaf =
            leafJson(QStringLiteral("stage"), QStringLiteral("equals"), QStringLiteral("live"));
        const auto leaf = MatchExpression::fromJson(unknownLeaf);
        QVERIFY(leaf.has_value());
        QVERIFY(leaf->isOpaque());
        QVERIFY(leaf->hasOpaqueLeaf());
        QVERIFY(leaf->isValid());
        QVERIFY(!leaf->isContextOnly());
        QCOMPARE(leaf->toJson(), unknownLeaf);
        QVERIFY(!leaf->evaluate(WindowQuery{}));

        // Under a negation it still never matches: a none{} over a leaf that
        // the process cannot evaluate would otherwise match every window.
        const QJsonObject negated{{QStringLiteral("none"), QJsonArray{unknownLeaf}}};
        const auto none = MatchExpression::fromJson(negated);
        QVERIFY(none.has_value());
        QVERIFY(!none->isOpaque());
        QVERIFY(none->hasOpaqueLeaf());
        QVERIFY(!none->evaluate(WindowQuery{}));
        QCOMPARE(none->toJson(), negated);

        // Beside a known leaf that matches, the whole expression still never
        // matches, in any composite.
        const QJsonObject known = leafJson(QStringLiteral("appId"), QStringLiteral("equals"), QStringLiteral("a"));
        WindowQuery q;
        q.appId = QStringLiteral("a");
        for (const QString& key : {QStringLiteral("all"), QStringLiteral("any")}) {
            const auto mixed = MatchExpression::fromJson(QJsonObject{{key, QJsonArray{known, unknownLeaf}}});
            QVERIFY(mixed.has_value());
            QVERIFY(!mixed->evaluate(q));
        }
        // An opaque leaf references no field the process knows.
        QVERIFY(!none->referencesAnyField(windowSourcedFields()));
        QVERIFY(!none->negatesAnyField(windowSourcedFields()));
    }

    void testUnknownFieldLeafStillNeedsOperatorAndValue()
    {
        // An unknown operator or a missing value is malformed, field or not.
        QVERIFY(!MatchExpression::fromJson(leafJson(QStringLiteral("stage"), QStringLiteral("nope"), 1)).has_value());
        QVERIFY(!MatchExpression::fromJson(QJsonObject{{QStringLiteral("field"), QStringLiteral("stage")},
                                                       {QStringLiteral("op"), QStringLiteral("equals")}})
                     .has_value());
        QVERIFY(!MatchExpression::fromJson(leafJson(QString(), QStringLiteral("equals"), 1)).has_value());
    }

    void testRuleWithUnknownFieldSurvivesARoundTrip()
    {
        // A rule of a vocabulary that this process did not register loads,
        // and writes back the same match, so a save cannot delete it.
        TestVocabulary::registerTestVocabulary();
        const QJsonObject match{
            {QStringLiteral("all"),
             QJsonArray{leafJson(QStringLiteral("appId"), QStringLiteral("equals"), QStringLiteral("a")),
                        leafJson(QStringLiteral("load"), QStringLiteral("greaterThan"), 2)}}};
        QJsonObject json{
            {QStringLiteral("id"), QStringLiteral("{00000000-0000-0000-0000-000000000001}")},
            {QStringLiteral("name"), QStringLiteral("r")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("priority"), 100},
            {QStringLiteral("match"), match},
            {QStringLiteral("actions"), QJsonArray{QJsonObject{{QStringLiteral("type"), QString(ActionType::Float)}}}},
        };
        const auto rule = Rule::fromJson(json);
        QVERIFY(rule.has_value());
        QVERIFY(rule->match.hasOpaqueLeaf());
        QCOMPARE(rule->toJson().value(QStringLiteral("match")).toObject(), match);

        // Once the field is registered, the same JSON loads a real leaf.
        registerTestFields();
        const auto known = Rule::fromJson(json);
        QVERIFY(known.has_value());
        QVERIFY(!known->match.hasOpaqueLeaf());
        WindowQuery q;
        q.appId = QStringLiteral("a");
        q.registeredValues.insert(TestField::Load, 3);
        QVERIFY(known->match.evaluate(q));
    }
};

QTEST_GUILESS_MAIN(TestFieldRegistry)
#include "test_fieldregistry.moc"

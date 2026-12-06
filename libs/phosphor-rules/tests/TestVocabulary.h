// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The action vocabulary of the phosphor-rules tests. The library ships none,
// so the tests register this small one: actions of each shape the machinery
// handles (context and window domain, two types that share a slot, a slot
// scoped by a param, three scoped exclusions and a blanket one) and the
// evaluator scopes that go with them. It also has four registered match
// fields, one of each shape (see TestField). It is test data only. A real
// vocabulary comes from the library or app that owns it.

#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleAction.h>

#include <QJsonObject>
#include <QJsonValue>

namespace PhosphorRules::TestVocabulary {

namespace ActionType {
inline constexpr QLatin1StringView SetEngineMode{"setEngineMode"};
inline constexpr QLatin1StringView SetSnappingLayout{"setSnappingLayout"};
inline constexpr QLatin1StringView SetTilingAlgorithm{"setTilingAlgorithm"};
inline constexpr QLatin1StringView SetScrollingTemplate{"setScrollingTemplate"};
inline constexpr QLatin1StringView SetInnerGap{"setInnerGap"};
inline constexpr QLatin1StringView Exclude{"exclude"};
inline constexpr QLatin1StringView ExcludePlacement{"excludePlacement"};
inline constexpr QLatin1StringView ExcludeDecorations{"excludeDecorations"};
inline constexpr QLatin1StringView ExcludeAnimations{"excludeAnimations"};
inline constexpr QLatin1StringView Float{"float"};
inline constexpr QLatin1StringView RestorePosition{"restorePosition"};
inline constexpr QLatin1StringView OverrideAnimationShader{"overrideAnimationShader"};
inline constexpr QLatin1StringView SetOpacity{"setOpacity"};
inline constexpr QLatin1StringView SetBorderWidth{"setBorderWidth"};
inline constexpr QLatin1StringView SetBorderColorActive{"setBorderColorActive"};
inline constexpr QLatin1StringView SetBorderColorInactive{"setBorderColorInactive"};
inline constexpr QLatin1StringView OpenFullscreen{"openFullscreen"};
inline constexpr QLatin1StringView ScrollFactor{"scrollFactor"};
} // namespace ActionType

namespace ActionSlot {
inline constexpr QLatin1StringView EngineMode{"engine-mode"};
inline constexpr QLatin1StringView Layout{"layout"};
inline constexpr QLatin1StringView ScrollingTemplate{"scrolling-template"};
inline constexpr QLatin1StringView InnerGap{"inner-gap"};
inline constexpr QLatin1StringView Manage{"manage"};
inline constexpr QLatin1StringView DecorationExclude{"decoration-exclude"};
inline constexpr QLatin1StringView AnimExclude{"anim-exclude"};
inline constexpr QLatin1StringView Float{"float"};
inline constexpr QLatin1StringView RestorePosition{"restore-position"};
inline constexpr QLatin1StringView AnimShaderPrefix{"anim-shader:"};
inline constexpr QLatin1StringView Opacity{"opacity"};
inline constexpr QLatin1StringView BorderWidth{"border-width"};
inline constexpr QLatin1StringView BorderColorActive{"border-color-active"};
inline constexpr QLatin1StringView BorderColorInactive{"border-color-inactive"};
inline constexpr QLatin1StringView OpenFullscreen{"open-fullscreen"};
inline constexpr QLatin1StringView ScrollFactor{"scroll-factor"};
} // namespace ActionSlot

namespace ActionParam {
inline constexpr QLatin1StringView Mode{"mode"};
inline constexpr QLatin1StringView LayoutId{"layoutId"};
inline constexpr QLatin1StringView Algorithm{"algorithm"};
inline constexpr QLatin1StringView Value{"value"};
inline constexpr QLatin1StringView Event{"event"};
inline constexpr QLatin1StringView EffectId{"effectId"};
} // namespace ActionParam

namespace Tag {
inline constexpr QLatin1StringView Effect{"effect"};
inline constexpr QLatin1StringView EffectVerdict{"effectVerdict"};
} // namespace Tag

namespace Scope {
inline constexpr QLatin1StringView All{"all"};
inline constexpr QLatin1StringView Placement{"placement"};
inline constexpr QLatin1StringView Appearance{"appearance"};
} // namespace Scope

namespace detail {

inline ActionDescriptor::SlotResolver constantSlot(QLatin1StringView slot)
{
    return [slot = QString(slot)](const QJsonObject&) {
        return slot;
    };
}

inline bool hasString(const QJsonObject& p, QLatin1StringView key)
{
    return p.value(key).isString() && !p.value(key).toString().isEmpty();
}

inline bool hasNumber(const QJsonObject& p, QLatin1StringView key)
{
    return p.value(key).isDouble();
}

inline bool hasBool(const QJsonObject& p, QLatin1StringView key)
{
    return p.value(key).isBool();
}

inline bool acceptAny(const QJsonObject&)
{
    return true;
}

inline void add(ActionRegistry& r, QLatin1StringView type, QLatin1StringView slot, ActionDescriptor::Validator validate,
                ActionDomain domain, QStringList keys, QStringList tags = {}, bool terminal = false)
{
    r.registerAction(ActionDescriptor{
        .type = QString(type),
        .slotFor = constantSlot(slot),
        .validate = std::move(validate),
        .terminal = terminal,
        .allowedKeys = std::move(keys),
        .domain = domain,
        .tags = std::move(tags),
    });
}

} // namespace detail

/// Register the test vocabulary and its evaluator scopes in @p registry.
inline void registerTestVocabulary(ActionRegistry& registry = ActionRegistry::instance())
{
    using namespace detail;
    const QString value(ActionParam::Value);
    const auto str = [](QLatin1StringView key) {
        return [key](const QJsonObject& p) {
            return hasString(p, key);
        };
    };
    const auto num = [](const QJsonObject& p) {
        return hasNumber(p, ActionParam::Value);
    };
    const auto boolean = [](const QJsonObject& p) {
        return hasBool(p, ActionParam::Value);
    };
    const QString effect(Tag::Effect);
    const QString verdict(Tag::EffectVerdict);

    // Context domain. The snapping layout and the tiling algorithm share one slot.
    add(registry, ActionType::SetEngineMode, ActionSlot::EngineMode, str(ActionParam::Mode), ActionDomain::Context,
        {QString(ActionParam::Mode)});
    add(registry, ActionType::SetSnappingLayout, ActionSlot::Layout, str(ActionParam::LayoutId), ActionDomain::Context,
        {QString(ActionParam::LayoutId)});
    add(registry, ActionType::SetTilingAlgorithm, ActionSlot::Layout, str(ActionParam::Algorithm),
        ActionDomain::Context, {QString(ActionParam::Algorithm)});
    add(registry, ActionType::SetScrollingTemplate, ActionSlot::ScrollingTemplate, str(ActionParam::LayoutId),
        ActionDomain::Context, {QString(ActionParam::LayoutId)});
    add(registry, ActionType::SetInnerGap, ActionSlot::InnerGap, num, ActionDomain::Context, {value});

    // The exclusions: one blanket, three scoped.
    add(registry, ActionType::Exclude, ActionSlot::Manage, acceptAny, ActionDomain::Window, {}, {}, true);
    add(registry, ActionType::ExcludePlacement, ActionSlot::Manage, acceptAny, ActionDomain::Window, {}, {}, true);
    add(registry, ActionType::ExcludeDecorations, ActionSlot::DecorationExclude, acceptAny, ActionDomain::Window, {},
        {}, true);
    add(registry, ActionType::ExcludeAnimations, ActionSlot::AnimExclude, acceptAny, ActionDomain::Window, {}, {},
        true);

    // Window domain: placement, appearance (tagged) and verdicts (tagged).
    add(registry, ActionType::Float, ActionSlot::Float, acceptAny, ActionDomain::Window, {});
    add(registry, ActionType::RestorePosition, ActionSlot::RestorePosition, boolean, ActionDomain::Window, {value});
    add(registry, ActionType::SetOpacity, ActionSlot::Opacity, num, ActionDomain::Window, {value}, {effect});
    add(registry, ActionType::SetBorderWidth, ActionSlot::BorderWidth, num, ActionDomain::Window, {value}, {effect});
    add(registry, ActionType::SetBorderColorActive, ActionSlot::BorderColorActive, str(ActionParam::Value),
        ActionDomain::Window, {value}, {effect});
    add(registry, ActionType::SetBorderColorInactive, ActionSlot::BorderColorInactive, str(ActionParam::Value),
        ActionDomain::Window, {value}, {effect});
    add(registry, ActionType::OpenFullscreen, ActionSlot::OpenFullscreen, boolean, ActionDomain::Window, {value},
        {verdict});
    add(registry, ActionType::ScrollFactor, ActionSlot::ScrollFactor, num, ActionDomain::Window, {value}, {verdict});

    // The event-scoped action: its slot is the prefix plus its `event` param.
    registry.registerAction(ActionDescriptor{
        .type = QString(ActionType::OverrideAnimationShader),
        .slotFor =
            [](const QJsonObject& p) {
                const QString event = p.value(ActionParam::Event).toString();
                return event.isEmpty() ? QString() : QString(ActionSlot::AnimShaderPrefix) + event;
            },
        .validate =
            [](const QJsonObject& p) {
                return hasString(p, ActionParam::Event) && p.value(ActionParam::EffectId).isString();
            },
        .allowedKeys = {QString(ActionParam::Event), QString(ActionParam::EffectId)},
        .domain = ActionDomain::Window,
        .params = {ParamSchema{.key = QString(ActionParam::Event), .kind = QStringLiteral("event")},
                   ParamSchema{.key = QString(ActionParam::EffectId), .kind = QStringLiteral("string")}},
        .tags = {effect},
    });

    // Three evaluators: the blanket exclusion stops every one of them, and
    // each scoped exclusion stops the one evaluator of its slice.
    registry.registerEvaluatorScope(EvaluatorScope{
        .name = QString(Scope::All),
        .terminalTypes = {QString(ActionType::Exclude)},
        .resolvesTerminalActions = true,
    });
    registry.registerEvaluatorScope(EvaluatorScope{
        .name = QString(Scope::Placement),
        .terminalTypes = {QString(ActionType::Exclude), QString(ActionType::ExcludePlacement)},
        .domain = ActionDomain::Window,
        .excludeTags = {effect, verdict},
    });
    registry.registerEvaluatorScope(EvaluatorScope{
        .name = QString(Scope::Appearance),
        .terminalTypes = {QString(ActionType::Exclude), QString(ActionType::ExcludeAnimations)},
        .includeTags = {effect},
    });
}

/// The registered match fields of the tests, one of each shape.
namespace TestField {
/// A window string field, absent when the query has no value ("group").
inline constexpr Field Group{FirstRegisteredField};
/// A window bool field ("isPinned").
inline constexpr Field IsPinned{FirstRegisteredField + 1};
/// A context string field with a closed vocabulary, Equals only, and an empty
/// default, so it is present on every query ("stage").
inline constexpr Field Stage{FirstRegisteredField + 2};
/// A context int field, absent when the query has no value ("load").
inline constexpr Field Load{FirstRegisteredField + 3};
} // namespace TestField

/// The wire values of TestField::Stage.
namespace StageToken {
inline constexpr QLatin1StringView Draft{"draft"};
inline constexpr QLatin1StringView Live{"live"};
} // namespace StageToken

/// Register the test fields in @p registry.
inline void registerTestFields(FieldRegistry& registry = FieldRegistry::instance())
{
    registry.registerField(FieldDefinition{
        .field = TestField::Group,
        .wire = QStringLiteral("group"),
        .type = FieldType::String,
        .source = FieldSource::Window,
    });
    registry.registerField(FieldDefinition{
        .field = TestField::IsPinned,
        .wire = QStringLiteral("isPinned"),
        .type = FieldType::Bool,
        .source = FieldSource::Window,
    });
    registry.registerField(FieldDefinition{
        .field = TestField::Stage,
        .wire = QStringLiteral("stage"),
        .type = FieldType::String,
        .source = FieldSource::Context,
        .operators = {Operator::Equals},
        .defaultValue = QString(),
        .kind = QStringLiteral("stage"),
        .enumWireValues = {QString(StageToken::Draft), QString(StageToken::Live)},
    });
    registry.registerField(FieldDefinition{
        .field = TestField::Load,
        .wire = QStringLiteral("load"),
        .type = FieldType::Int,
        .source = FieldSource::Context,
    });
}

/// Remove the test fields from @p registry.
inline void unregisterTestFields(FieldRegistry& registry = FieldRegistry::instance())
{
    for (const Field field : {TestField::Group, TestField::IsPinned, TestField::Stage, TestField::Load}) {
        registry.unregisterField(field);
    }
}

} // namespace PhosphorRules::TestVocabulary

// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// Shared concise constructors for the phosphor-rules test suite. Header
// only — every test that needs them includes this directly.

#include "TestVocabulary.h"

#include <PhosphorRules/PhosphorRules.h>

#include <QJsonObject>
#include <QUuid>

namespace PhosphorRules::TestHelpers {

using namespace PhosphorRules::TestVocabulary;

inline RuleAction engineMode(const QString& mode)
{
    RuleAction a;
    a.type = QString(ActionType::SetEngineMode);
    a.params.insert(ActionParam::Mode, mode);
    return a;
}

inline RuleAction snappingLayout(const QString& layoutId)
{
    RuleAction a;
    a.type = QString(ActionType::SetSnappingLayout);
    a.params.insert(ActionParam::LayoutId, layoutId);
    return a;
}

inline RuleAction tilingAlgorithm(const QString& algorithm)
{
    RuleAction a;
    a.type = QString(ActionType::SetTilingAlgorithm);
    a.params.insert(ActionParam::Algorithm, algorithm);
    return a;
}

inline RuleAction scrollingTemplate(const QString& layoutId)
{
    RuleAction a;
    a.type = QString(ActionType::SetScrollingTemplate);
    a.params.insert(ActionParam::LayoutId, layoutId);
    return a;
}

inline RuleAction excludeAction()
{
    RuleAction a;
    a.type = QString(ActionType::Exclude);
    return a;
}

inline RuleAction floatAction()
{
    RuleAction a;
    a.type = QString(ActionType::Float);
    return a;
}

inline RuleAction excludePlacementAction()
{
    RuleAction a;
    a.type = QString(ActionType::ExcludePlacement);
    return a;
}

inline RuleAction excludeDecorationsAction()
{
    RuleAction a;
    a.type = QString(ActionType::ExcludeDecorations);
    return a;
}

inline RuleAction excludeAnimationsAction()
{
    RuleAction a;
    a.type = QString(ActionType::ExcludeAnimations);
    return a;
}

inline RuleAction overrideShader(const QString& event, const QString& effectId)
{
    RuleAction a;
    a.type = QString(ActionType::OverrideAnimationShader);
    a.params.insert(ActionParam::Event, event);
    a.params.insert(ActionParam::EffectId, effectId);
    return a;
}

inline RuleAction setOpacity(double value)
{
    RuleAction a;
    a.type = QString(ActionType::SetOpacity);
    a.params.insert(ActionParam::Value, value);
    return a;
}

inline RuleAction borderWidth(int px)
{
    RuleAction a;
    a.type = QString(ActionType::SetBorderWidth);
    a.params.insert(ActionParam::Value, px);
    return a;
}

inline RuleAction borderColor(const QString& hex)
{
    RuleAction a;
    a.type = QString(ActionType::SetBorderColorActive);
    a.params.insert(ActionParam::Value, hex);
    return a;
}

inline RuleAction borderColorInactive(const QString& hex)
{
    RuleAction a;
    a.type = QString(ActionType::SetBorderColorInactive);
    a.params.insert(ActionParam::Value, hex);
    return a;
}

inline RuleAction innerGap(int px)
{
    RuleAction a;
    a.type = QString(ActionType::SetInnerGap);
    a.params.insert(ActionParam::Value, px);
    return a;
}

inline RuleAction restorePosition(bool value)
{
    RuleAction a;
    a.type = QString(ActionType::RestorePosition);
    a.params.insert(ActionParam::Value, value);
    return a;
}

inline Rule makeRule(const QString& name, int priority, const MatchExpression& match, const QList<RuleAction>& actions)
{
    Rule r;
    r.id = QUuid::createUuid();
    r.name = name;
    r.enabled = true;
    r.priority = priority;
    r.match = match;
    r.actions = actions;
    return r;
}

/// The context match of a (screen, desktop, activity) tuple: one leaf for
/// each pinned dimension, the catch-all when none is pinned.
inline MatchExpression contextMatch(const QString& screenId, int virtualDesktop, const QString& activity)
{
    QList<MatchExpression> children;
    if (!screenId.isEmpty()) {
        children.append(MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, screenId));
    }
    if (virtualDesktop > 0) {
        children.append(MatchExpression::makeLeaf(Field::VirtualDesktop, Operator::Equals, virtualDesktop));
    }
    if (!activity.isEmpty()) {
        children.append(MatchExpression::makeLeaf(Field::Activity, Operator::Equals, activity));
    }
    if (children.isEmpty()) {
        return MatchExpression();
    }
    if (children.size() == 1) {
        return children.first();
    }
    return MatchExpression::makeAll(children);
}

/// A context rule for @p screenId with a mode and a layout, its id derived
/// from the screen id so that the same screen always gives the same id.
inline Rule screenRule(const QString& screenId)
{
    Rule r;
    r.id = QUuid::createUuidV5(QUuid(QStringLiteral("{5c1e2d3a-7b4f-4e6a-9c8d-0a1b2c3d4e5f}")), screenId);
    r.name = screenId;
    r.priority = 300;
    r.match = contextMatch(screenId, 0, QString());
    r.actions = {engineMode(QStringLiteral("snapping")),
                 snappingLayout(QStringLiteral("{11111111-2222-3333-4444-555555555555}"))};
    return r;
}

} // namespace PhosphorRules::TestHelpers

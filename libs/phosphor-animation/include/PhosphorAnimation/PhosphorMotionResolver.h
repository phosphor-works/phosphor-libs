// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorAnimation/PhosphorProfile.h>
#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorAnimation/Profile.h>
#include <PhosphorAnimation/phosphoranimation_export.h>

#include <QtCore/QEasingCurve>
#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

namespace PhosphorAnimation {

/**
 * @brief Resolves a motion profile into the `duration` and `easing` of a Qt Quick animation.
 *
 * The QML type `PhosphorMotionAnimation` of the `org.phosphor.animation` module is a
 * `PropertyAnimation` (qml/PhosphorMotionAnimation.qml) that binds its `duration` and
 * `easing` to one of these objects:
 *
 * ```qml
 * Behavior on opacity {
 *     PhosphorMotionAnimation { profile: "overlay.fade" }
 * }
 * ```
 *
 * Qt Quick's own animation then does the timing, the interpolation and the property
 * writes. A QML `Behavior` takes only a Qt Quick animation type, and Qt has no public
 * C++ base class for one. Thus the animation is a QML component, and this resolver is
 * its C++ part.
 *
 * ## Profile
 *
 * `profile` is a `QVariant` that holds one of these:
 *
 *   - a `QString` path, resolved with inheritance through the default
 *     `PhosphorProfileRegistry`. A registry edit at the path or at one of its ancestors,
 *     and a reload of the registry, resolve it again on the thread of this object.
 *   - a `PhosphorProfile` value, used as it is, with no live update.
 *
 * A path that the registry does not know yet resolves to the library default
 * (OutCubic, 150 ms) until the registry registers it.
 *
 * ## Curve
 *
 * A cubic-bezier `Easing` becomes one `QEasingCurve::BezierSpline` segment with the
 * same control points. Every other curve (spring, elastic, bounce, a curve that a
 * consumer registered) is sampled into `kBezierSplineSegments` segments, bounded to
 * the overshoot envelope of `Limits::MinCurveProgress` and `Limits::MaxCurveProgress`.
 * A spring therefore plays its step response with a fixed duration. A spring that must
 * keep its velocity across a retarget needs `AnimatedValue<T>` instead.
 *
 * ## A change while the animation runs
 *
 * Qt Quick copies the `duration` and the `easing` of an animation when the animation
 * starts. A new profile or a new `durationOverride` therefore applies to the next start,
 * and the animation that runs keeps its curve and its duration.
 */
class PHOSPHORANIMATION_EXPORT PhosphorMotionResolver : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    /// A `QString` path or a `PhosphorProfile` value. See the class documentation.
    Q_PROPERTY(QVariant profile READ profile WRITE setProfile NOTIFY profileChanged FINAL)

    /// The duration in milliseconds that replaces the duration of the profile, when it is
    /// 0 or more. The curve of the profile stays. A negative value uses the duration of
    /// the profile, and -1 is the default.
    ///
    /// 0 is a real value that means "no animation". A bound
    /// `Kirigami.Units.shortDuration` is 0 when the user sets the animation speed of
    /// Plasma to 0, and the animation must then be instant.
    Q_PROPERTY(
        int durationOverride READ durationOverride WRITE setDurationOverride NOTIFY durationOverrideChanged FINAL)

    /// The duration in milliseconds that the animation plays.
    Q_PROPERTY(int duration READ duration NOTIFY durationChanged FINAL)

    /// The easing curve that the animation plays, always a `QEasingCurve::BezierSpline`.
    Q_PROPERTY(QEasingCurve easing READ easing NOTIFY easingChanged FINAL)

public:
    /// The number of cubic Bezier segments that sample a curve that is not a plain cubic
    /// bezier. It must stay below 11: Qt 6.11 corrupts the heap in
    /// `QQuickPropertyAnimation::setEasing` with a `BezierSpline` of 11 or more segments.
    /// 8 is visually correct at durations of 150 to 300 ms.
    static constexpr int kBezierSplineSegments = 8;

    explicit PhosphorMotionResolver(QObject* parent = nullptr);
    ~PhosphorMotionResolver() override;

    QVariant profile() const;
    void setProfile(const QVariant& p);

    int durationOverride() const;
    void setDurationOverride(int ms);

    int duration() const;
    QEasingCurve easing() const;

    /// The profile that the resolver uses now, before the library defaults fill the
    /// fields that are not set. For tests and for C++ code that reads the result.
    const Profile& resolvedProfile() const;

    /// The `QEasingCurve::BezierSpline` that plays the curve of @p profile, or the
    /// library default curve when the profile has none.
    static QEasingCurve easingFor(const Profile& profile);

Q_SIGNALS:
    void profileChanged();
    void durationOverrideChanged();
    void durationChanged();
    void easingChanged();

private:
    void resolveFromVariant(const QVariant& p);
    void rebindToRegistryPath(const QString& path);
    void disconnectRegistrySignal();
    void applyResolvedProfile(const Profile& p);
    void updateDuration();

    /// True when @p candidate is @p descendant or one of its ancestors in the dot-separated
    /// paths of ProfilePaths. `Global` is an ancestor of every path that is not empty.
    static bool isAncestorOrSelf(const QString& candidate, const QString& descendant);

    QVariant m_profile; ///< The input from QML: a QString or a PhosphorProfile.
    Profile m_resolvedProfile;
    QString m_boundPath; ///< Not empty when the input is a path, for the live update.
    int m_durationOverride = -1;
    int m_duration = 0;
    QEasingCurve m_easing;
    QMetaObject::Connection m_registryChangedConnection;
    QMetaObject::Connection m_registryReloadedConnection;
};

} // namespace PhosphorAnimation

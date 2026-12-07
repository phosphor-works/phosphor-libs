// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick

// A PropertyAnimation that plays a motion profile. PhosphorMotionResolver turns the
// profile into the duration and the easing curve. Qt Quick copies both when the
// animation starts, so a profile that changes while the animation runs applies to the
// next start.
PropertyAnimation {
    id: root

    // A profile path (a string) or a PhosphorProfile value.
    property alias profile: motionResolver.profile
    // The duration in milliseconds that replaces the duration of the profile when it is
    // 0 or more. -1 uses the duration of the profile.
    property alias durationOverride: motionResolver.durationOverride
    readonly property PhosphorMotionResolver resolver: PhosphorMotionResolver {
        id: motionResolver
    }

    duration: motionResolver.duration
    easing: motionResolver.easing
}

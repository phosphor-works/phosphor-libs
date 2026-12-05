// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QRect>
#include <QRectF>
#include <QSet>
#include <QString>

namespace PhosphorCompositor {

/**
 * @brief Compositor-agnostic per-window tiling state helpers
 *
 * Pure functions over the plugin's own state maps, with no compositor API.
 * Which windows a placement mode holds is not kept here: the plugin owns
 * that record itself.
 */
namespace TilingStateHelpers {

// ═══════════════════════════════════════════════════════════════════════════════
// Window closed cleanup (pure state bookkeeping)
// ═══════════════════════════════════════════════════════════════════════════════

/**
 * @brief Bundles per-window state maps for cleanup operations.
 *
 * Avoids passing 8+ individual references to cleanupClosedWindowState().
 * The caller constructs this from their member variables.
 */
struct TilingWindowState
{
    QSet<QString>& notifiedWindows;
    QHash<QString, QString>& notifiedWindowScreens;
    QSet<QString>& minimizeFloatedWindows;
    QHash<QString, QRect>& tileTargetZones;
    QHash<QString, QRect>& centeredWaylandZones;
    QSet<QString>& monocleMaximizedWindows;
    QHash<QString, QHash<QString, QRectF>>& preTileGeometries;
};

/**
 * @brief Clean up all state tracking for a closed window.
 *
 * Removes the window from all QSet/QHash state maps.
 * Does NOT handle D-Bus calls or compositor-specific cleanup.
 */
inline void cleanupClosedWindowState(const QString& windowId, TilingWindowState& state)
{
    state.notifiedWindows.remove(windowId);
    state.notifiedWindowScreens.remove(windowId);
    state.minimizeFloatedWindows.remove(windowId);
    state.tileTargetZones.remove(windowId);
    state.centeredWaylandZones.remove(windowId);
    state.monocleMaximizedWindows.remove(windowId);
    // Sweep the pre-tile geometry out of EVERY screen bucket: a window that
    // crossed screens before closing would otherwise leak a geometry entry in
    // the old screen's bucket forever.
    for (auto it = state.preTileGeometries.begin(); it != state.preTileGeometries.end();) {
        it->remove(windowId);
        if (it->isEmpty()) {
            it = state.preTileGeometries.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace TilingStateHelpers
} // namespace PhosphorCompositor

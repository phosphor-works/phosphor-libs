// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorSurface/phosphorsurface_export.h>

#include <QLatin1Char>
#include <QList>
#include <QString>
#include <QStringList>

namespace PhosphorSurfaceShaders {

/// One row of the decoration surface table: a dot path that a decoration
/// profile can be set at.
///
/// The library holds only the mechanism and the two rows that every host
/// shares (see builtInDecorationSurfaces()). Each host registers the surfaces
/// that it draws or stores, once at startup, before it parses or resolves a
/// DecorationProfileTree. The ancestors of a row are supported too: an
/// override at `window` cascades to `window.tiled` through the walk up the
/// path in DecorationProfileTree::resolve.
struct DecorationSurface
{
    /// The dot path, for example `popup.menu`.
    QString path;
    /// The path and every path below it resolve without the tree baseline.
    /// A family that the user's look for their own windows must not reach (a
    /// foreign window, or a surface that takes a different pack family) sets
    /// it on the root of its subtree.
    bool baselineIsolated = false;
    /// Every path below this one is supported, also when no row names it. A
    /// process that stores the tree for another process sets it on the family
    /// whose leaves the other process names.
    bool openSubtree = false;

    friend bool operator==(const DecorationSurface&, const DecorationSurface&) = default;
};

/// The root of the desktop shell's surfaces. The shell process owns these
/// windows, not the host or an application, so the subtree is
/// baseline-isolated: a shell surface stays undecorated until a chain is
/// engaged at `shell` or below it.
inline QString decorationShellRootPath()
{
    return QStringLiteral("shell");
}

/// The mouse pointer. A compositor's pointer pass draws it from pointer packs,
/// not surface packs, so it is baseline-isolated: a surface chain of the
/// baseline must never resolve onto the cursor.
inline QString decorationPointerPath()
{
    return QStringLiteral("pointer");
}

/// The rows that the library holds: the `shell` root and `pointer`, both
/// baseline-isolated. They name no surface of an app.
PHOSPHORSURFACE_EXPORT QList<DecorationSurface> builtInDecorationSurfaces();

/// Add @p surfaces to the table of this process. A path that is already in the
/// table keeps its place and gains the flags that the new row sets. A row whose
/// path is not a dot path (empty, or with an empty segment) is ignored with a
/// warning. Thread-safe. Register before the first parse or resolve: a parse
/// before it drops the overrides at paths that are not yet in the table.
PHOSPHORSURFACE_EXPORT void registerDecorationSurfaces(const QList<DecorationSurface>& surfaces);

/// The table of this process in registration order, the built-in rows first.
PHOSPHORSURFACE_EXPORT QList<DecorationSurface> registeredDecorationSurfaces();

/// Set the table back to the built-in rows. For tests only.
PHOSPHORSURFACE_EXPORT void resetDecorationSurfaces();

/// Walk @p path up one level in the dot hierarchy ("window.floating" ->
/// "window" -> ""). The one ancestor walk that decorationSupportedSurfacePaths()
/// and DecorationProfileTree::resolve() share. The tree's baseline is the
/// global default, so the walk ends at "".
inline QString decorationParentPath(const QString& path)
{
    if (path.isEmpty())
        return QString();
    const int dotIdx = path.lastIndexOf(QLatin1Char('.'));
    return (dotIdx < 0) ? QString() : path.left(dotIdx);
}

/// Every path that can carry a decoration profile: each row of the table and
/// each ancestor of a row, without duplicates. A path below an open subtree
/// that no row names is not in the list. Consumers read the list as a set.
PHOSPHORSURFACE_EXPORT QStringList decorationSupportedSurfacePaths();

/// Can @p path carry a decoration profile? True for a path in
/// decorationSupportedSurfacePaths() and for a path below an open subtree.
/// DecorationProfileTree::fromJson drops an override at any other path.
PHOSPHORSURFACE_EXPORT bool decorationSurfaceSupported(const QString& path);

/// Does @p path resolve without the tree baseline? True for a row that sets
/// DecorationSurface::baselineIsolated and for every path below that row. The
/// test compares whole segments, so `shellfish` is not below `shell`.
/// DecorationProfileTree::resolve and withSeedDefaults both read it, so the
/// two cannot disagree.
PHOSPHORSURFACE_EXPORT bool decorationPathIsBaselineIsolated(const QString& path);

} // namespace PhosphorSurfaceShaders

// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSurface/DecorationSurfaceRegistry.h>

#include <QLoggingCategory>

#include <algorithm>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QSet>
#include <QWriteLocker>

namespace PhosphorSurfaceShaders {

namespace {

Q_LOGGING_CATEGORY(lcDecorationSurfaces, "phosphorsurfaceshaders.decorationsurfaces")

/// The table of the process and the lookups derived from it. The lookups are
/// rebuilt on each registration, which happens a few times at startup, so a
/// query is one set lookup or a short prefix scan under a read lock.
struct Table
{
    QList<DecorationSurface> rows;
    QStringList supportedList;
    QSet<QString> supported;
    /// Each isolated or open row path with its trailing dot, for the prefix test.
    QStringList isolatedPrefixes;
    QStringList openPrefixes;

    void rebuild()
    {
        supportedList.clear();
        supported.clear();
        isolatedPrefixes.clear();
        openPrefixes.clear();
        for (const DecorationSurface& row : std::as_const(rows)) {
            for (QString cursor = row.path; !cursor.isEmpty(); cursor = decorationParentPath(cursor)) {
                if (!supported.contains(cursor)) {
                    supported.insert(cursor);
                    supportedList.append(cursor);
                }
            }
            if (row.baselineIsolated)
                isolatedPrefixes.append(row.path + QLatin1Char('.'));
            if (row.openSubtree)
                openPrefixes.append(row.path + QLatin1Char('.'));
        }
    }
};

QReadWriteLock& tableLock()
{
    static QReadWriteLock lock;
    return lock;
}

Table& table()
{
    static Table t = [] {
        Table out;
        out.rows = builtInDecorationSurfaces();
        out.rebuild();
        return out;
    }();
    return t;
}

bool isDotPath(const QString& path)
{
    return !path.isEmpty() && !path.split(QLatin1Char('.')).contains(QString());
}

bool hasPrefixIn(const QString& path, const QStringList& prefixes)
{
    for (const QString& prefix : prefixes) {
        if (path.startsWith(prefix))
            return true;
    }
    return false;
}

} // namespace

QList<DecorationSurface> builtInDecorationSurfaces()
{
    return {
        {decorationShellRootPath(), /*baselineIsolated=*/true, /*openSubtree=*/false},
        {decorationPointerPath(), /*baselineIsolated=*/true, /*openSubtree=*/false},
    };
}

void registerDecorationSurfaces(const QList<DecorationSurface>& surfaces)
{
    QWriteLocker locker(&tableLock());
    Table& t = table();
    bool changed = false;
    for (const DecorationSurface& row : surfaces) {
        if (!isDotPath(row.path)) {
            qCWarning(lcDecorationSurfaces)
                << "Ignoring a decoration surface whose path is not a dot path:" << row.path;
            continue;
        }
        auto it = std::find_if(t.rows.begin(), t.rows.end(), [&](const DecorationSurface& r) {
            return r.path == row.path;
        });
        if (it == t.rows.end()) {
            t.rows.append(row);
            changed = true;
            continue;
        }
        const DecorationSurface merged{it->path, it->baselineIsolated || row.baselineIsolated,
                                       it->openSubtree || row.openSubtree};
        if (!(merged == *it)) {
            *it = merged;
            changed = true;
        }
    }
    if (changed)
        t.rebuild();
}

QList<DecorationSurface> registeredDecorationSurfaces()
{
    QReadLocker locker(&tableLock());
    return table().rows;
}

void resetDecorationSurfaces()
{
    QWriteLocker locker(&tableLock());
    Table& t = table();
    t.rows = builtInDecorationSurfaces();
    t.rebuild();
}

QStringList decorationSupportedSurfacePaths()
{
    QReadLocker locker(&tableLock());
    return table().supportedList;
}

bool decorationSurfaceSupported(const QString& path)
{
    QReadLocker locker(&tableLock());
    const Table& t = table();
    return t.supported.contains(path) || hasPrefixIn(path, t.openPrefixes);
}

bool decorationPathIsBaselineIsolated(const QString& path)
{
    QReadLocker locker(&tableLock());
    const Table& t = table();
    return hasPrefixIn(path + QLatin1Char('.'), t.isolatedPrefixes);
}

} // namespace PhosphorSurfaceShaders

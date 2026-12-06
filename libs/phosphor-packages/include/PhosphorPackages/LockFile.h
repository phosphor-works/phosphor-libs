// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/Manifest.h>
#include <PhosphorPackages/Version.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QMap>
#include <QString>
#include <QStringList>

namespace PhosphorPackages {

/// One installed package: what it is, where it came from, and the hash of
/// its files.
struct PHOSPHORPACKAGES_EXPORT LockEntry
{
    QString id;
    Version version;
    Manifest::Kind kind = Manifest::Kind::Package;
    /// The source as the user or the dependent package gave it.
    QString source;
    /// The commit of the tag, for a Git source.
    QString commit;
    /// The hex SHA-256 of the archive file, for an archive source.
    QString archiveSha256;
    /// The tree hash of its files (Tree).
    QString tree;
    /// For a package that the user added: the range that they asked for.
    /// Empty for a library that only other packages require.
    QString range;
    /// The packages that require it, by ID.
    QStringList requiredBy;
    /// The name of the package index that gave its source, else empty. An
    /// update takes only the versions that this index lists, with its pins.
    QString index;

    /// Whether the user added it, not only a package that requires it.
    bool direct() const
    {
        return !range.isEmpty();
    }
    bool operator==(const LockEntry&) const = default;
};

/// `packages.lock.json`: the installed packages, and the state before the
/// last change, for a rollback. Only the installer writes it.
struct PHOSPHORPACKAGES_EXPORT Lock
{
    static constexpr int FormatVersion = 1;

    QMap<QString, LockEntry> packages;
    /// The packages before the last change, else empty.
    QMap<QString, LockEntry> previous;
    bool hasPrevious = false;

    /// Reads @p path. A file that does not exist is an empty lock. Returns
    /// the reason that it refuses the file, else an empty string, and then
    /// @p result is empty.
    static QString read(const QString& path, Lock& result);
    /// Writes @p path at once, through a temporary file and a rename.
    QString write(const QString& path) const;
};

} // namespace PhosphorPackages

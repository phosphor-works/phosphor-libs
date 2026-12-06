// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QByteArray>
#include <QList>
#include <QString>

namespace PhosphorPackages {

/// One file of a package tree.
struct TreeFile
{
    QString path; ///< relative to the package directory, with `/`
    qint64 size = 0;
    QByteArray sha256; ///< the 32 bytes of the SHA-256 of its contents
};

/// The SHA-256 tree hash of a package directory: the hash that the lock file
/// pins, and that the app checks again at each load.
///
/// The hash is `sha256-` and the hex SHA-256 of one line for each regular
/// file, in the byte order of the UTF-8 paths: the hex SHA-256 of the file,
/// a space, its size in decimal, a space, its path, and a line feed. File
/// modes and times are not in it. A directory holds only directories and
/// regular files: a symbolic link or any other file fails the hash.
struct PHOSPHORPACKAGES_EXPORT Tree
{
    QString hash;
    QList<TreeFile> files; ///< sorted by path

    /// Hashes @p directory within @p limits. Returns the reason that it
    /// fails, else an empty string.
    static QString compute(const QString& directory, const Limits& limits, Tree& out);
    /// The hash of @p files, which must be sorted by path.
    static QString hashOf(const QList<TreeFile>& files);
    /// The file at @p path, else nullptr.
    const TreeFile* find(const QString& path) const;
};

/// Whether @p hash has the form of a tree hash: `sha256-` and 64 hex digits.
PHOSPHORPACKAGES_EXPORT bool isTreeHash(const QString& hash);

} // namespace PhosphorPackages

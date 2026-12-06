// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/phosphorpackages_export.h>

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace PhosphorPackages {

/// The limits of one package and of one install. A package that passes one
/// does not install.
struct Limits
{
    int maxFiles = 1024; ///< the files that a package keeps
    qint64 maxFileBytes = 4 * 1024 * 1024; ///< one file of a package
    qint64 maxTotalBytes = 32 * 1024 * 1024; ///< all the files of a package
    qint64 maxDownloadBytes = 32 * 1024 * 1024; ///< one archive, compressed
    int maxEntries = 8192; ///< the entries of an archive or a Git tree, also those that it skips
    int maxPackages = 64; ///< the packages of one resolution, the libraries included
    int timeoutSeconds = 300; ///< one run of git, or one download
};

/// One package index of the app.
struct IndexSource
{
    /// The name that the user and the lock file give the index: 1 to 32 of
    /// `a-z`, `0-9` and `-`, not starting with `-` (isIndexName()). Each
    /// index of a profile has its own name.
    QString name;
    /// The https or file URL of its index.json. Only an index from a file
    /// can name local sources.
    QString url;
    /// The file where the installer keeps the last good read of this index,
    /// for offline use. Empty: no copy. Each index needs its own file, and
    /// Installer::open() refuses two indexes with one file. The copy records
    /// its URL: after a change of the URL, the old copy is not used.
    QString cache;
};

/// What the app tells the installer: its name, the script API that its
/// packages declare, the permissions that a manifest can name, the files
/// that a package can hold, and its directories. The library names no app:
/// each app passes its own profile.
struct PHOSPHORPACKAGES_EXPORT AppProfile
{
    /// The name of the app, for messages and the User-Agent of downloads.
    QString appName;
    /// The api_version that each manifest must declare.
    int apiVersion = 1;
    /// The permissions that a manifest can declare. A manifest that names
    /// another one does not install.
    QStringList permissionNames;
    /// The suffixes of the code files that a package can hold, with the dot
    /// (".luau"). Code of any other kind does not install: a native library,
    /// WASM, a script for another interpreter, an executable file. A data file
    /// of any type installs (an image, a font, JSON), and the app lets a
    /// package read it only through its own API.
    QStringList codeSuffixes;
    /// The store: one read-only directory for each version of each package,
    /// `<storeDir>/<id>/<tree hash>`. Only the installer writes it.
    QString storeDir;
    /// The directory of the packages that the app loads. The installer puts
    /// a symbolic link `<linkDir>/<id>` to the store there for each package
    /// that is not a library. It never replaces a file of its own.
    QString linkDir;
    /// The lock file, `packages.lock.json`.
    QString lockFile;
    /// The git program.
    QString gitProgram = QStringLiteral("git");
    /// The package indexes, in the user's order. Empty: no index, and a
    /// dependency or an add needs a source. A package ID that only one
    /// index lists installs by its ID. When several indexes list it, the
    /// user names one with `NAME/ID`.
    QList<IndexSource> indexes;
    Limits limits;

    /// Why a package cannot hold the file @p relativePath with @p content,
    /// else an empty string. @p executable is whether the source marks it
    /// executable. checkFile refuses an executable file, a native or WASM
    /// binary by its signature, a script with `#!`, and a file with the
    /// suffix of a kind of code that is not in codeSuffixes.
    QString checkFile(const QString& relativePath, const QByteArray& content, bool executable) const;
};

/// Whether @p id is a package ID: 1 to 64 letters, digits, `_` and `-`, not
/// starting with `-`.
PHOSPHORPACKAGES_EXPORT bool isPackageId(const QString& id);

/// Whether @p name is a package index name: 1 to 32 of `a-z`, `0-9` and `-`,
/// not starting with `-`.
PHOSPHORPACKAGES_EXPORT bool isIndexName(const QString& name);

} // namespace PhosphorPackages

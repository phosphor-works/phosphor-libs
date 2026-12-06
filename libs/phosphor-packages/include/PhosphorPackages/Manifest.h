// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/Version.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>

namespace PhosphorPackages {

/// One entry of the `dependencies` of a manifest.
struct Dependency
{
    QString id;
    /// Where a remote dependency comes from (`gh:owner/repo`, a Git URL or an
    /// archive URL). Empty for a vendored dependency, and for the short form
    /// `"id": "^0.3"`, which only a package index can resolve.
    QString source;
    /// The versions that the package accepts. A vendored dependency accepts
    /// exactly one.
    VersionRange range;
    /// A vendored dependency: its directory, relative to the package. The
    /// package ships it, and the installer fetches nothing for it.
    QString path;

    bool vendored() const
    {
        return !path.isEmpty();
    }
};

/// The fields of `package.json` that the installer reads. The app reads the
/// rest itself (modules, commands, assets and the others).
struct PHOSPHORPACKAGES_EXPORT Manifest
{
    enum class Kind {
        Package, ///< the app loads it, when the user turns it on
        Library, ///< it loads only as a dependency of another package
    };

    QString id;
    Version version;
    Kind kind = Kind::Package;
    /// The permissions that it declares, each with the reason of its author.
    /// A library declares none: it runs with the permissions of the package
    /// that requires it.
    QMap<QString, QString> permissions;
    QList<Dependency> dependencies;

    /// Reads @p json for @p profile. Returns the reason that it refuses the
    /// manifest, else an empty string.
    static QString parse(const QByteArray& json, const AppProfile& profile, Manifest& out);
    /// Reads `package.json` in @p directory.
    static QString read(const QString& directory, const AppProfile& profile, Manifest& out);

    static QString kindName(Kind kind);
};

} // namespace PhosphorPackages

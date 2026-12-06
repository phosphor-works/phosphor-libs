// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/Manifest.h>
#include <PhosphorPackages/Source.h>
#include <PhosphorPackages/Version.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace PhosphorPackages {

/// One version of a source, and what its fetch found.
struct Candidate
{
    Version version;
    QString commit; ///< for a Git source
    QString archiveSha256; ///< for an archive source, after the fetch
    QString tree; ///< the tree hash, after the fetch
    QString directory; ///< where its files are, after the fetch
};

/// Where the resolver finds versions and manifests. The installer's catalog
/// fetches. A test gives one of its own.
class PHOSPHORPACKAGES_EXPORT Catalog
{
public:
    virtual ~Catalog();
    /// The versions that @p source has.
    virtual QString versions(const Source& source, QList<Candidate>& out) = 0;
    /// The manifest of @p candidate of @p source. It may fill the fields of
    /// @p candidate that a fetch finds.
    virtual QString manifest(const Source& source, Candidate& candidate, Manifest& out) = 0;
    /// The source of @p id for a requirement that names none (the short form
    /// `"id": "^0.3"`), from a package index. @p dependent is the chosen
    /// source of the package that requires it, and @p dependentId its ID,
    /// or nullptr and empty for the user's own requirement. The message of
    /// a refusal names the dependent. The default has no index.
    virtual QString indexSource(const QString& id, const Source* dependent, const QString& dependentId, QString& spec);
};

/// What a package needs: an ID from a source, in a range of versions.
struct Requirement
{
    QString id;
    QString source; ///< a spec (Source); empty for the short form
    VersionRange range;
    QString requiredBy; ///< the ID of the package that requires it; empty for the user
};

/// The version that the resolver chose for an ID.
struct Resolved
{
    QString id;
    Source source;
    Candidate candidate;
    Manifest manifest;
    /// The packages that require it, by ID, sorted.
    QStringList requiredBy;
    /// The range of the user's own requirement; empty when only packages
    /// require it.
    QString range;
};

/// Chooses one version of each ID that @p roots need, with their
/// dependencies. Each ID has one source: two sources for one ID fail. A
/// version is in every range that asks for its ID. The resolver keeps a
/// version of @p seed (the installed packages) while it is in every range,
/// so an install does not move other packages. Else it takes the highest
/// version in the ranges, and it does not try lower versions of the other
/// IDs when that fails. A dependency must be a library. A dependency from a
/// local file (a file: or git+file: source) is refused, unless the package
/// that requires it comes from a local file too. Vendored dependencies are
/// not resolved: the package ships them. Returns the reason that it found no
/// choice, else an empty string.
PHOSPHORPACKAGES_EXPORT QString resolve(const QList<Requirement>& roots, Catalog& catalog,
                                        const QMap<QString, Resolved>& seed, int maxPackages,
                                        QMap<QString, Resolved>& out);

} // namespace PhosphorPackages

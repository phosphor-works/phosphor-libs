// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/Manifest.h>
#include <PhosphorPackages/Source.h>
#include <PhosphorPackages/Version.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace PhosphorPackages {

/// One version of an index entry: what its source must give.
struct IndexVersion
{
    QString commit; ///< for a Git source
    QString archiveSha256; ///< for an archive source
    QString tree; ///< the tree hash of its files
    QStringList permissions; ///< the permissions that its manifest declares, sorted
};

/// One package of an index. The index holds no package files: each entry
/// points to a source and pins its versions.
struct IndexEntry
{
    QString id;
    QString source;
    Manifest::Kind kind = Manifest::Kind::Package;
    QString name;
    QString description;
    QMap<Version, IndexVersion> versions;
};

/// A package index, the `index.json` of a reviewed Git repository:
///
/// ```json
/// {"indexVersion": 1, "packages": {"fmt": {"source": "gh:alice/fmt", "kind": "library",
///   "name": "Fmt", "description": "Formats text.",
///   "versions": {"0.3.1": {"commit": "<40 hex>", "tree": "sha256-<64 hex>", "permissions": []}}}}}
/// ```
struct PHOSPHORPACKAGES_EXPORT PackageIndex
{
    static constexpr int FormatVersion = 1;

    QMap<QString, IndexEntry> packages;
    /// The ID of each entry, by sourceKey() of its source. Two entries
    /// with one source are refused.
    QHash<QString, QString> idBySource;

    /// Reads @p json for @p profile. Returns the reason that it refuses the
    /// index, else an empty string. An entry with a local source (file:,
    /// git+file:) is refused unless @p local: an index on this computer.
    static QString parse(const QByteArray& json, const AppProfile& profile, PackageIndex& out, bool local = false);
    /// Reads the index @p index of @p profile from its URL. When the URL
    /// cannot be reached (no connection, no host, a time-out, or no file),
    /// it reads the copy of the last good read (IndexSource::cache), and
    /// sets @p offline. The copy holds the URL that it came from, and a copy
    /// from another URL counts as no copy. An index that was read but is not valid is an error,
    /// and the copy stays as it is. A good read replaces the copy. A copy
    /// that cannot be written gives a warning, not an error. An index from a
    /// file URL can name local sources.
    static QString load(const AppProfile& profile, const IndexSource& index, PackageIndex& out, bool& offline);
    /// The key of @p source in idBySource: the same for two sources that
    /// fetch the same thing.
    static QString sourceKey(const Source& source);
    /// The entry whose source fetches the same as @p source, else nullptr.
    const IndexEntry* entryFor(const Source& source) const;
    /// The entries whose ID, name or description contains each word of
    /// @p query, without case, sorted by ID.
    QList<IndexEntry> search(const QString& query) const;
};

} // namespace PhosphorPackages

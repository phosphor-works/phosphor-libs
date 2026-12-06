// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/LockFile.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QString>
#include <QStringList>

namespace PhosphorPackages {

/// The store of installed packages, `<storeDir>/<id>/<hex of the tree hash>`,
/// and the links in the link directory. A directory of the store never
/// changes after the store adopts it: its files and directories are read-only,
/// and a new version is a new directory. So a load that resolved a link reads
/// one version, also while an update runs.
class PHOSPHORPACKAGES_EXPORT Store
{
public:
    explicit Store(AppProfile profile);

    /// The directory of the version of @p id with @p tree.
    QString directory(const QString& id, const QString& tree) const;
    /// A new empty staging directory in the store, on the same file system,
    /// for a fetch. Empty when it cannot be made.
    QString makeStaging() const;
    /// Moves the files of @p staging to the directory of @p id and @p tree,
    /// after it checks that they hash to @p tree. A directory that is already
    /// there and holds the same tree stays, and @p staging is removed.
    QString adopt(const QString& staging, const QString& id, const QString& tree) const;
    /// Checks the directory of @p entry against its tree hash.
    QString verify(const LockEntry& entry) const;
    /// Points `<linkDir>/<id>` at the store for each package of @p lock that
    /// is not a library, and removes the links into the store of the other
    /// IDs. It never replaces a file or a directory that is not a link into
    /// the store. Returns the problems, one for each ID.
    QStringList link(const Lock& lock) const;
    /// Removes the directories of the store that neither the packages nor the
    /// previous packages of @p lock name, and the staging directories.
    void prune(const Lock& lock) const;
    /// The ID that the link `<linkDir>/<id>` belongs to when it points into
    /// the store, else an empty string.
    QString linkedId(const QString& linkPath) const;

    const AppProfile& profile() const
    {
        return m_profile;
    }

private:
    AppProfile m_profile;
};

/// Removes @p directory and everything in it, also read-only files.
PHOSPHORPACKAGES_EXPORT bool removeTree(const QString& directory);

} // namespace PhosphorPackages

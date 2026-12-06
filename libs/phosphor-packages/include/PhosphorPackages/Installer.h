// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/LockFile.h>
#include <PhosphorPackages/Manifest.h>
#include <PhosphorPackages/PackageIndex.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace PhosphorPackages {

/// What a plan does to one ID.
struct Change
{
    QString id;
    std::optional<LockEntry> before; ///< empty: it installs
    std::optional<LockEntry> after; ///< empty: it goes
    /// The manifest of after. The app compares its permissions with what the
    /// user approved before it applies the plan.
    Manifest manifest;
};

/// The lock that an operation would write, and what changes.
struct Plan
{
    Lock next;
    QList<Change> changes;
    /// The names of the package indexes whose copy the plan read, because
    /// the index could not be reached. The app can warn that they may be old.
    QStringList offlineIndexes;
};

/// One package index of the profile, as Installer::loadIndexes() read it.
struct LoadedIndex
{
    QString name;
    /// Empty when the index cannot be read.
    PackageIndex index;
    /// Whether it is the copy of the last good read, because the index
    /// could not be reached.
    bool offline = false;
    /// Why the index cannot be read, else empty.
    QString error;
};

/// The installer of an app: add, update, remove, roll back, sync and verify,
/// over the lock file, the store and the links of AppProfile. It blocks while
/// it fetches: run it from a command, or from a worker thread. One installer
/// at a time: it locks the store while it lives.
///
/// An operation is a plan, then apply(). Between the two, the app asks the
/// user about the permissions of each change.
class PHOSPHORPACKAGES_EXPORT Installer
{
public:
    using LoadedIndex = PhosphorPackages::LoadedIndex;

    explicit Installer(AppProfile profile);
    ~Installer();
    Installer(const Installer&) = delete;
    Installer& operator=(const Installer&) = delete;

    /// Takes the lock of the store. Every other call needs it. Returns the
    /// reason that it cannot, else an empty string. It refuses a profile
    /// with an index name that is not valid or that two indexes share, and
    /// an index URL that is not https or file.
    QString open();
    /// The lock file as it is.
    const Lock& lock() const;

    /// Installs the package at @p spec, at the highest version in @p range,
    /// with the libraries that it requires. @p spec is one of these:
    ///
    /// | Spec | Package |
    /// | --- | --- |
    /// | a source (Source) | from that source, held to no index |
    /// | `ID` | the entry of the one package index that lists the ID |
    /// | `NAME/ID` | the entry of the package index NAME |
    ///
    /// An `ID` that several indexes list is refused, and the message names
    /// them. A package from an index is held to that index: only the
    /// versions that it lists install, with files that match its pins, and
    /// the lock file records the index. A source that is given explicitly is
    /// not held to an index, unless an index gives the same source in this
    /// plan for a dependency in the short form. A dependency in the short
    /// form of a package from index X resolves only through X. Of another
    /// package, it resolves through the one index that lists it. When
    /// several indexes list it, the index of its lock entry is kept, else
    /// the plan is refused. One plan holds a source to one index: two
    /// packages that need one source from two indexes are refused. An
    /// installed package with the same ID and source moves to the new range.
    /// One with the same ID from another source or from another index is
    /// refused, unless @p replace: the app then asks about every permission
    /// again, because its approvals are by ID.
    QString planAdd(const QString& spec, const QString& range, bool replace, Plan& out);
    /// Moves @p ids (each package that the user added, when empty), and the
    /// libraries that only they require, to the highest versions in their
    /// ranges. A library that another package requires too keeps its version
    /// while it is in every range. A package from an index stays on that
    /// index. When the index is no longer in the profile, a new version of
    /// the package is refused. An update of every package (empty @p ids)
    /// keeps such packages as they are, and moves the others.
    QString planUpdate(const QStringList& ids, Plan& out);
    /// Removes the package @p id that the user added, and each library that
    /// nothing requires any more.
    QString planRemove(const QString& id, Plan& out);
    /// Goes back to the packages before the last change. It restores the
    /// earlier lock entries, with their pins and the names of their indexes,
    /// and checks them against no package index: the lock file is the
    /// user's own record.
    QString planRollback(Plan& out);
    /// Puts the files of each package of @p plan in the store, writes the
    /// lock file, links the packages and removes what no lock entry needs.
    QString apply(const Plan& plan);

    /// Puts each package of the lock file in the store, and fetches only
    /// those that are not there, at the commit or archive hash that the lock
    /// pins. With a full store it uses no network. @p fetched names those
    /// that it fetched. Like a rollback, it does not check the pins against
    /// the package index.
    QString sync(QStringList& fetched);
    /// Checks each package of the lock file against its tree hash, and each
    /// link. Returns the problems.
    QStringList verify() const;
    /// Reads every package index of the profile again, in the order of the
    /// profile: from its URL, else from the copy of the last good read
    /// (LoadedIndex::offline). An index that cannot be read has an error and
    /// no entries, and the others still load. Each plan reads the indexes
    /// again on its first use of each one.
    QList<LoadedIndex> loadIndexes();

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace PhosphorPackages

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
    /// Whether the plan read the copy of the package index, because the
    /// index could not be reached. The app can warn that it may be old.
    bool indexOffline = false;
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
    explicit Installer(AppProfile profile);
    ~Installer();
    Installer(const Installer&) = delete;
    Installer& operator=(const Installer&) = delete;

    /// Takes the lock of the store. Every other call needs it. Returns the
    /// reason that it cannot, else an empty string.
    QString open();
    /// The lock file as it is.
    const Lock& lock() const;

    /// Installs the package at @p spec, at the highest version in @p range,
    /// with the libraries that it requires. @p spec is a source, or the ID
    /// of an entry of the package index: then only the versions that the
    /// index lists install, and their files must match its pins. A source
    /// that is given explicitly is not held to the index, unless the index
    /// gives the same source in this plan for a dependency in the short
    /// form. An installed package with the same ID and source moves to the
    /// new range. One with the same ID from another source is refused,
    /// unless @p replace: the app then asks about every permission again,
    /// because its approvals are by ID.
    QString planAdd(const QString& spec, const QString& range, bool replace, Plan& out);
    /// Moves @p ids (each package that the user added, when empty), and the
    /// libraries that only they require, to the highest versions in their
    /// ranges. A library that another package requires too keeps its version
    /// while it is in every range.
    QString planUpdate(const QStringList& ids, Plan& out);
    /// Removes the package @p id that the user added, and each library that
    /// nothing requires any more.
    QString planRemove(const QString& id, Plan& out);
    /// Goes back to the packages before the last change. It restores the
    /// pins of the lock file with no check against the package index: the
    /// lock file is the user's own record.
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
    /// The package index of the profile, read on its first use after each
    /// plan starts: from its URL, else from the copy of the last read
    /// (@p offline).
    QString loadIndex(PackageIndex& out, bool& offline);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace PhosphorPackages

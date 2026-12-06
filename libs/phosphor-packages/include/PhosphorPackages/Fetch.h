// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/AppProfile.h>
#include <PhosphorPackages/Source.h>
#include <PhosphorPackages/Version.h>
#include <PhosphorPackages/phosphorpackages_export.h>

#include <QByteArray>
#include <QList>
#include <QString>

namespace PhosphorPackages {

/// Writes the files of a fetched package into a staging directory, and
/// checks each one on the way: the path stays in the directory, the file is
/// one that a package can hold (AppProfile::checkFile), and the package stays
/// within its limits. A path with a part that starts with a dot (`.github`)
/// is left out. A path that leaves the directory fails the whole fetch.
class PHOSPHORPACKAGES_EXPORT Staging
{
public:
    Staging(QString directory, const AppProfile& profile);

    /// Writes @p content to @p path. @p executable is whether the source
    /// marks the file executable. Returns the reason that the package is
    /// refused, else an empty string.
    QString add(const QString& path, const QByteArray& content, bool executable);
    /// Checks @p path and the size of a file before its content is read.
    /// Returns the reason that the package is refused, else an empty string.
    /// @p skip is set when the file is left out.
    QString check(const QString& path, qint64 size, bool& skip);
    /// check(), and counts the file against the limits as add() does, for
    /// a pass that sees the sizes before it reads any content.
    QString reserve(const QString& path, qint64 size, bool& skip);
    /// Counts an entry of the source that is not a file (a directory, a link),
    /// against Limits::maxEntries.
    QString countEntry();

    int skipped() const
    {
        return m_skipped;
    }

private:
    QString m_directory;
    const AppProfile& m_profile;
    int m_files = 0;
    int m_entries = 0;
    int m_skipped = 0;
    qint64 m_total = 0;
};

/// A version that a Git source has, from its tag.
struct RemoteVersion
{
    Version version;
    QString commit;
};

/// Fetches Git sources with the git program. It never checks out a work tree:
/// it reads the tree of the commit and writes each blob through Staging, so
/// no link, submodule, filter or hook of the repository acts.
class PHOSPHORPACKAGES_EXPORT GitFetcher
{
public:
    explicit GitFetcher(const AppProfile& profile);

    /// The versions of @p source: its tags `vX.Y.Z`, each with its commit.
    QString versions(const Source& source, QList<RemoteVersion>& out) const;
    /// Writes the files of @p version of @p source into @p staging. When
    /// @p expectedCommit is set, the tag must still point to it, and when the
    /// tag is gone the commit itself is fetched. @p commit is the commit that
    /// was fetched.
    QString fetch(const Source& source, const Version& version, const QString& expectedCommit, const QString& staging,
                  QString& commit) const;

private:
    QString run(const QStringList& arguments, QByteArray& output, const QByteArray& input = {}) const;
    const AppProfile& m_profile;
};

/// Fetches archive sources: downloads them, or reads a `file:` URL, and
/// unpacks them with libarchive. A tar or zip archive is unpacked; a member
/// that is a link or a device is left out, and a path that leaves the
/// directory fails the fetch. When every file of the archive is in one top
/// directory (as in the archives of a Git host), that directory is the
/// package.
class PHOSPHORPACKAGES_EXPORT ArchiveFetcher
{
public:
    explicit ArchiveFetcher(const AppProfile& profile);

    /// Writes the files of the archive of @p source into @p staging. When
    /// @p expectedSha256 is set, the archive must have that hex SHA-256.
    /// @p sha256 is the hex SHA-256 of the archive.
    QString fetch(const Source& source, const QString& expectedSha256, const QString& staging, QString& sha256) const;
    /// Unpacks @p archive into @p staging.
    QString unpack(const QByteArray& archive, const QString& staging) const;

    /// Reads @p url (https or file) into @p out, within the download limits.
    /// When it fails, @p unreachable says whether the URL could not be
    /// reached: no connection, no host, a time-out, or no file.
    QString download(const QString& url, QByteArray& out, bool* unreachable = nullptr) const;

private:
    const AppProfile& m_profile;
};

} // namespace PhosphorPackages

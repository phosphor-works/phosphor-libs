// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Local Git repositories and archives for the tests: no network.

#pragma once

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTest>

#include <archive.h>
#include <archive_entry.h>

#include <sys/stat.h>

namespace TestRepos {

inline void put(const QString& path, const QByteArray& content, bool executable = false)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
    file.close();
    ::chmod(QFile::encodeName(path).constData(), executable ? 0755 : 0644);
}

/// Runs git in @p dir with a fixed identity, and returns its output.
inline QByteArray git(const QString& dir, const QStringList& arguments)
{
    QProcess process;
    process.setWorkingDirectory(dir);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString& key : env.keys()) {
        if (key.startsWith(QLatin1String("GIT_")))
            env.remove(key);
    }
    env.insert(QStringLiteral("GIT_CONFIG_NOSYSTEM"), QStringLiteral("1"));
    env.insert(QStringLiteral("GIT_CONFIG_GLOBAL"), QStringLiteral("/dev/null"));
    process.setProcessEnvironment(env);
    process.start(QStringLiteral("git"),
                  QStringList{QStringLiteral("-c"), QStringLiteral("user.name=Test"), QStringLiteral("-c"),
                              QStringLiteral("user.email=test@example.org"), QStringLiteral("-c"),
                              QStringLiteral("init.defaultBranch=main"), QStringLiteral("-c"),
                              QStringLiteral("commit.gpgsign=false"), QStringLiteral("-c"),
                              QStringLiteral("tag.gpgsign=false")}
                      + arguments);
    if (!process.waitForFinished(60000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QByteArray why =
            "git " + arguments.join(QLatin1Char(' ')).toUtf8() + " failed: " + process.readAllStandardError();
        QTest::qFail(why.constData(), __FILE__, __LINE__);
        return {};
    }
    return process.readAllStandardOutput();
}

/// A Git repository at @p dir, with no commit yet.
inline void initRepo(const QString& dir)
{
    QDir().mkpath(dir);
    git(dir, {QStringLiteral("init"), QStringLiteral("-q")});
    // A test fetches a commit whose tag is gone.
    git(dir, {QStringLiteral("config"), QStringLiteral("uploadpack.allowAnySHA1InWant"), QStringLiteral("true")});
}

/// Commits every file of @p dir and tags it @p tag (annotated when
/// @p annotated). Returns the commit.
inline QString commitAndTag(const QString& dir, const QString& tag, bool annotated = false)
{
    git(dir, {QStringLiteral("add"), QStringLiteral("-A")});
    git(dir,
        {QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("--allow-empty"), QStringLiteral("-m"), tag});
    if (annotated)
        git(dir, {QStringLiteral("tag"), QStringLiteral("-a"), QStringLiteral("-m"), tag, tag});
    else
        git(dir, {QStringLiteral("tag"), tag});
    const QString commit =
        QString::fromLatin1(git(dir, {QStringLiteral("rev-parse"), QStringLiteral("HEAD")}).trimmed());
    if (commit.size() != 40)
        QTest::qFail("the test repository has no commit", __FILE__, __LINE__);
    return commit;
}

/// A package.json.
inline QByteArray manifest(const QString& id, const QString& version, const QByteArray& extra = {})
{
    return "{\"id\": \"" + id.toUtf8() + "\", \"version\": \"" + version.toUtf8() + "\", \"api_version\": 1"
        + (extra.isEmpty() ? QByteArray() : ", " + extra) + "}\n";
}

/// One member of an archive that a test writes.
struct Member
{
    QByteArray path;
    QByteArray content;
    int type = AE_IFREG;
    int mode = 0644;
    QByteArray link; ///< a symbolic link's target, or a hard link's member
    bool hardlink = false;
};

inline Member file(const QByteArray& path, const QByteArray& content, int mode = 0644)
{
    return {path, content, AE_IFREG, mode, {}, false};
}
inline Member directory(const QByteArray& path)
{
    return {path, {}, AE_IFDIR, 0755, {}, false};
}
inline Member symbolicLink(const QByteArray& path, const QByteArray& target)
{
    return {path, {}, AE_IFLNK, 0777, target, false};
}
inline Member hardLink(const QByteArray& path, const QByteArray& target)
{
    return {path, {}, AE_IFREG, 0644, target, true};
}
inline Member fifo(const QByteArray& path)
{
    return {path, {}, AE_IFIFO, 0644, {}, false};
}

/// An archive of @p members: a tar.gz, else a zip. A failed write fails the
/// test, and the archive is empty then.
inline QByteArray makeArchive(const QList<Member>& members, bool zip = false)
{
    ::archive* writer = archive_write_new();
    if (zip) {
        archive_write_set_format_zip(writer);
    } else {
        archive_write_set_format_pax_restricted(writer);
        archive_write_add_filter_gzip(writer);
    }
    QByteArray buffer(8 * 1024 * 1024, '\0');
    size_t used = 0;
    bool ok = archive_write_open_memory(writer, buffer.data(), size_t(buffer.size()), &used) == ARCHIVE_OK;
    for (const Member& m : members) {
        archive_entry* entry = archive_entry_new();
        archive_entry_set_pathname(entry, m.path.constData());
        if (m.hardlink) {
            archive_entry_set_hardlink(entry, m.link.constData());
            archive_entry_set_size(entry, 0);
        } else {
            archive_entry_set_filetype(entry, unsigned(m.type));
            archive_entry_set_perm(entry, m.mode);
            archive_entry_set_size(entry, m.type == AE_IFREG ? m.content.size() : 0);
            if (m.type == AE_IFLNK)
                archive_entry_set_symlink(entry, m.link.constData());
        }
        ok = ok && archive_write_header(writer, entry) == ARCHIVE_OK;
        if (ok && m.type == AE_IFREG && !m.hardlink)
            ok = archive_write_data(writer, m.content.constData(), size_t(m.content.size())) == m.content.size();
        archive_entry_free(entry);
    }
    ok = archive_write_close(writer) == ARCHIVE_OK && ok;
    archive_write_free(writer);
    if (!ok) {
        QTest::qFail("libarchive could not write the test archive", __FILE__, __LINE__);
        return {};
    }
    buffer.truncate(qsizetype(used));
    return buffer;
}

} // namespace TestRepos

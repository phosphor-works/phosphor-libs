// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Store.h>
#include <PhosphorPackages/TreeHash.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>

#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace PhosphorPackages {

namespace {
const QString StagingName = QStringLiteral(".staging");

void setTreeMode(const QString& directory, bool writable)
{
    QDirIterator it(directory, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    const auto apply = [writable](const QString& path) {
        struct stat info{};
        if (::lstat(QFile::encodeName(path).constData(), &info) != 0 || S_ISLNK(info.st_mode))
            return;
        const mode_t mode = S_ISDIR(info.st_mode) ? (writable ? 0755 : 0555) : (writable ? 0644 : 0444);
        ::chmod(QFile::encodeName(path).constData(), mode);
    };
    // Writable from the top down, so the iterator can enter each directory.
    if (writable)
        apply(directory);
    while (it.hasNext())
        apply(it.next());
}

/// Where the link at @p linkPath points, else an empty string.
QString linkTarget(const QString& linkPath)
{
    char buffer[4096];
    const ssize_t n = ::readlink(QFile::encodeName(linkPath).constData(), buffer, sizeof buffer - 1);
    if (n <= 0)
        return {};
    return QFile::decodeName(QByteArray(buffer, n));
}

bool isLink(const QString& path)
{
    struct stat info{};
    return ::lstat(QFile::encodeName(path).constData(), &info) == 0 && S_ISLNK(info.st_mode);
}

bool exists(const QString& path)
{
    struct stat info{};
    return ::lstat(QFile::encodeName(path).constData(), &info) == 0;
}
} // namespace

bool removeTree(const QString& directory)
{
    if (!QFileInfo(directory).isDir() || isLink(directory))
        return QFile::remove(directory);
    setTreeMode(directory, true);
    return QDir(directory).removeRecursively();
}

Store::Store(AppProfile profile)
    : m_profile(std::move(profile))
{
    // One spelling of each directory, so that paths compare as strings.
    m_profile.storeDir = QDir::cleanPath(QDir(m_profile.storeDir).absolutePath());
    m_profile.linkDir = QDir::cleanPath(QDir(m_profile.linkDir).absolutePath());
}

QString Store::directory(const QString& id, const QString& tree) const
{
    return m_profile.storeDir + QLatin1Char('/') + id + QLatin1Char('/') + tree.mid(int(qstrlen("sha256-")));
}

QString Store::makeStaging() const
{
    const QString parent = m_profile.storeDir + QLatin1Char('/') + StagingName;
    if (!QDir().mkpath(parent))
        return {};
    QTemporaryDir staging(parent + QStringLiteral("/fetch-XXXXXX"));
    if (!staging.isValid())
        return {};
    staging.setAutoRemove(false);
    return staging.path();
}

QString Store::adopt(const QString& staging, const QString& id, const QString& tree) const
{
    if (!isPackageId(id) || !isTreeHash(tree))
        return QStringLiteral("the store takes no package %1 with the tree %2").arg(id.left(64), tree.left(80));
    Tree computed;
    if (const QString why = Tree::compute(staging, m_profile.limits, computed); !why.isEmpty()) {
        removeTree(staging);
        return why;
    }
    if (computed.hash != tree) {
        removeTree(staging);
        return QStringLiteral("the files of %1 hash to %2, not to %3").arg(id, computed.hash, tree);
    }
    const QString target = directory(id, tree);
    if (exists(target)) {
        Tree there;
        if (Tree::compute(target, m_profile.limits, there).isEmpty() && there.hash == tree) {
            removeTree(staging);
            return {};
        }
        // A directory that someone changed: the fetch replaces it.
        removeTree(target);
    }
    if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
        removeTree(staging);
        return QStringLiteral("cannot make %1").arg(QFileInfo(target).absolutePath());
    }
    // Read-only below the top first. The rename of a directory to another
    // parent writes its "..", so the top stays writable until it has moved.
    setTreeMode(staging, false);
    ::chmod(QFile::encodeName(staging).constData(), 0755);
    if (::rename(QFile::encodeName(staging).constData(), QFile::encodeName(target).constData()) != 0) {
        removeTree(staging);
        return QStringLiteral("cannot move the package into %1").arg(target);
    }
    ::chmod(QFile::encodeName(target).constData(), 0555);
    return {};
}

QString Store::verify(const LockEntry& entry) const
{
    const QString where = directory(entry.id, entry.tree);
    if (!exists(where))
        return QStringLiteral("%1 %2 is not in the store").arg(entry.id, entry.version.toString());
    Tree computed;
    if (const QString why = Tree::compute(where, m_profile.limits, computed); !why.isEmpty())
        return QStringLiteral("%1 %2: %3").arg(entry.id, entry.version.toString(), why);
    if (computed.hash != entry.tree)
        return QStringLiteral("the files of %1 %2 changed: they hash to %3, and the lock file pins %4")
            .arg(entry.id, entry.version.toString(), computed.hash, entry.tree);
    return {};
}

QString Store::linkedId(const QString& linkPath) const
{
    if (!isLink(linkPath))
        return {};
    const QString target = linkTarget(linkPath);
    const QString prefix = m_profile.storeDir + QLatin1Char('/');
    if (!target.startsWith(prefix))
        return {};
    const QString id = target.mid(prefix.size()).section(QLatin1Char('/'), 0, 0);
    return isPackageId(id) ? id : QString();
}

QStringList Store::link(const Lock& lock) const
{
    QStringList problems;
    if (!QDir().mkpath(m_profile.linkDir))
        return {QStringLiteral("cannot make %1").arg(m_profile.linkDir)};
    for (const LockEntry& entry : lock.packages) {
        if (entry.kind == Manifest::Kind::Library)
            continue;
        const QString linkPath = m_profile.linkDir + QLatin1Char('/') + entry.id;
        const QString target = directory(entry.id, entry.tree);
        if (exists(linkPath) && linkedId(linkPath) != entry.id) {
            problems << QStringLiteral(
                            "%1 is in the way of the installed package %2. Move it away, and run the sync "
                            "again")
                            .arg(linkPath, entry.id);
            continue;
        }
        if (linkTarget(linkPath) == target)
            continue;
        // A new link beside the old one, then a rename over it: a load sees
        // the old version or the new one, never no package.
        const QString temporary = m_profile.linkDir + QStringLiteral("/.") + entry.id + QStringLiteral(".link");
        QFile::remove(temporary);
        if (::symlink(QFile::encodeName(target).constData(), QFile::encodeName(temporary).constData()) != 0
            || ::rename(QFile::encodeName(temporary).constData(), QFile::encodeName(linkPath).constData()) != 0) {
            QFile::remove(temporary);
            problems << QStringLiteral("cannot link %1 to %2").arg(linkPath, target);
        }
    }
    const QStringList names =
        QDir(m_profile.linkDir).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QString& name : names) {
        const QString linkPath = m_profile.linkDir + QLatin1Char('/') + name;
        // A new link that a stopped run left before its rename.
        if (name.startsWith(QLatin1Char('.')) && name.endsWith(QLatin1String(".link"))
            && !linkedId(linkPath).isEmpty()) {
            QFile::remove(linkPath);
            continue;
        }
        const QString id = linkedId(linkPath);
        if (id.isEmpty() || id != name)
            continue;
        const auto it = lock.packages.constFind(id);
        if (it == lock.packages.cend() || it->kind == Manifest::Kind::Library)
            QFile::remove(linkPath);
    }
    return problems;
}

void Store::prune(const Lock& lock) const
{
    removeTree(m_profile.storeDir + QLatin1Char('/') + StagingName);
    QSet<QString> keep;
    for (const auto* entries : {&lock.packages, &lock.previous}) {
        for (const LockEntry& entry : *entries)
            keep.insert(directory(entry.id, entry.tree));
    }
    const QDir store(m_profile.storeDir);
    for (const QString& id : store.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString idDir = store.filePath(id);
        for (const QString& version : QDir(idDir).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot)) {
            const QString where = idDir + QLatin1Char('/') + version;
            if (!keep.contains(where))
                removeTree(where);
        }
        QDir().rmdir(idDir);
    }
}

} // namespace PhosphorPackages

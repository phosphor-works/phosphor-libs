// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/TreeHash.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QRegularExpression>

#include <algorithm>

#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace PhosphorPackages {

namespace {
constexpr int MaxDepth = 16;

struct Walker
{
    const Limits& limits;
    QList<TreeFile> files;
    qint64 total = 0;
    QString error;

    /// Hashes the open directory @p fd, whose path in the tree is @p prefix.
    /// Every open is relative to its directory and follows no link, so a link
    /// that appears while it runs is never followed.
    void walk(int fd, const QString& prefix, int depth)
    {
        if (depth > MaxDepth) {
            ::close(fd);
            error = QStringLiteral("the tree is deeper than %1 directories").arg(MaxDepth);
            return;
        }
        DIR* dir = ::fdopendir(fd);
        if (!dir) {
            ::close(fd);
            error = QStringLiteral("cannot read the directory %1").arg(prefix.isEmpty() ? QStringLiteral(".") : prefix);
            return;
        }
        QList<QByteArray> names;
        while (const dirent* entry = ::readdir(dir)) {
            const QByteArray name(entry->d_name);
            if (name != "." && name != "..")
                names.append(name);
        }
        std::sort(names.begin(), names.end());
        for (const QByteArray& name : std::as_const(names)) {
            if (!error.isEmpty())
                break;
            const QString path = prefix + QString::fromUtf8(name);
            if (std::any_of(name.cbegin(), name.cend(), [](char c) {
                    return static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '\\';
                })) {
                error = QStringLiteral("the file name %1 holds a control character or a backslash").arg(path);
                break;
            }
            const int child = ::openat(::dirfd(dir), name.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
            if (child < 0) {
                error = errno == ELOOP ? QStringLiteral("%1 is a symbolic link").arg(path)
                                       : QStringLiteral("cannot open %1").arg(path);
                break;
            }
            struct stat info{};
            if (::fstat(child, &info) != 0) {
                ::close(child);
                error = QStringLiteral("cannot read %1").arg(path);
                break;
            }
            if (S_ISDIR(info.st_mode)) {
                walk(child, path + QLatin1Char('/'), depth + 1); // takes child
            } else if (S_ISREG(info.st_mode)) {
                file(child, path, info.st_size);
                ::close(child);
            } else {
                ::close(child);
                error = QStringLiteral("%1 is not a regular file or a directory").arg(path);
            }
        }
        ::closedir(dir);
    }

    void file(int fd, const QString& path, qint64 size)
    {
        if (files.size() >= limits.maxFiles) {
            error = QStringLiteral("the tree has more than %1 files").arg(limits.maxFiles);
            return;
        }
        if (size > limits.maxFileBytes || total + size > limits.maxTotalBytes) {
            error = QStringLiteral("%1 passes the size limits of a package").arg(path);
            return;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        char buffer[65536];
        qint64 read = 0;
        for (;;) {
            const ssize_t n = ::read(fd, buffer, sizeof buffer);
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0) {
                error = QStringLiteral("cannot read %1").arg(path);
                return;
            }
            if (n == 0)
                break;
            read += n;
            if (read > size) {
                error = QStringLiteral("%1 changed while it was hashed").arg(path);
                return;
            }
            hash.addData(QByteArrayView(buffer, n));
        }
        if (read != size) {
            error = QStringLiteral("%1 changed while it was hashed").arg(path);
            return;
        }
        total += size;
        files.append({path, size, hash.result()});
    }
};
} // namespace

QString Tree::compute(const QString& directory, const Limits& limits, Tree& out)
{
    out = {};
    const int fd = ::open(QFile::encodeName(directory).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return QStringLiteral("cannot open the package directory %1").arg(directory);
    Walker walker{limits, {}, 0, {}};
    walker.walk(fd, QString(), 0);
    if (!walker.error.isEmpty())
        return walker.error;
    // Paths with '/' sort like their UTF-8 bytes once each name was sorted,
    // except where one name is a prefix of another: sort them again.
    std::sort(walker.files.begin(), walker.files.end(), [](const TreeFile& a, const TreeFile& b) {
        return a.path.toUtf8() < b.path.toUtf8();
    });
    out.files = walker.files;
    out.hash = hashOf(out.files);
    return {};
}

QString Tree::hashOf(const QList<TreeFile>& files)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const TreeFile& file : files) {
        hash.addData(file.sha256.toHex());
        const QByteArray size = ' ' + QByteArray::number(file.size) + ' ';
        hash.addData(size);
        hash.addData(file.path.toUtf8());
        hash.addData("\n");
    }
    return QStringLiteral("sha256-") + QString::fromLatin1(hash.result().toHex());
}

const TreeFile* Tree::find(const QString& path) const
{
    const auto it =
        std::lower_bound(files.cbegin(), files.cend(), path.toUtf8(), [](const TreeFile& f, const QByteArray& p) {
            return f.path.toUtf8() < p;
        });
    return it != files.cend() && it->path == path ? &*it : nullptr;
}

bool isTreeHash(const QString& hash)
{
    static const QRegularExpression re(QStringLiteral("\\Asha256-[0-9a-f]{64}\\z"));
    return re.match(hash).hasMatch();
}

} // namespace PhosphorPackages

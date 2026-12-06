// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Fetch.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace PhosphorPackages {

namespace {
constexpr int MaxPathDepth = 16;
constexpr int MaxNameBytes = 255;
} // namespace

Staging::Staging(QString directory, const AppProfile& profile)
    : m_directory(std::move(directory))
    , m_profile(profile)
{
}

QString Staging::countEntry()
{
    if (++m_entries > m_profile.limits.maxEntries)
        return QStringLiteral("the source has more than %1 entries").arg(m_profile.limits.maxEntries);
    return {};
}

QString Staging::check(const QString& path, qint64 size, bool& skip)
{
    skip = false;
    if (const QString why = countEntry(); !why.isEmpty())
        return why;
    const auto refuse = [&](const QString& why) {
        return QStringLiteral("the path \"%1\" %2").arg(path.left(128), why);
    };
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')))
        return refuse(QStringLiteral("is not relative to the package"));
    if (std::any_of(path.cbegin(), path.cend(), [](QChar c) {
            return c.unicode() < 0x20 || c.unicode() == 0x7f || c == QLatin1Char('\\');
        }))
        return refuse(QStringLiteral("holds a control character or a backslash"));
    const QStringList parts = path.split(QLatin1Char('/'));
    if (parts.size() > MaxPathDepth)
        return refuse(QStringLiteral("is deeper than %1 directories").arg(MaxPathDepth));
    for (const QString& part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String(".."))
            return refuse(QStringLiteral("leaves the package or has an empty part"));
        if (part.toUtf8().size() > MaxNameBytes)
            return refuse(QStringLiteral("has a name longer than %1 bytes").arg(MaxNameBytes));
    }
    // Repository files (.github, .gitignore) are not part of the package.
    if (std::any_of(parts.cbegin(), parts.cend(), [](const QString& part) {
            return part.startsWith(QLatin1Char('.'));
        })) {
        skip = true;
        ++m_skipped;
        return {};
    }
    if (m_files >= m_profile.limits.maxFiles)
        return QStringLiteral("the package has more than %1 files").arg(m_profile.limits.maxFiles);
    if (size < 0 || size > m_profile.limits.maxFileBytes)
        return refuse(QStringLiteral("is larger than %1 bytes").arg(m_profile.limits.maxFileBytes));
    if (m_total + size > m_profile.limits.maxTotalBytes)
        return QStringLiteral("the package is larger than %1 bytes").arg(m_profile.limits.maxTotalBytes);
    return {};
}

QString Staging::reserve(const QString& path, qint64 size, bool& skip)
{
    if (const QString why = check(path, size, skip); !why.isEmpty() || skip)
        return why;
    ++m_files;
    m_total += size;
    return {};
}

QString Staging::add(const QString& path, const QByteArray& content, bool executable)
{
    bool skip = false;
    if (const QString why = check(path, content.size(), skip); !why.isEmpty() || skip)
        return why;
    if (const QString why = m_profile.checkFile(path, content, executable); !why.isEmpty())
        return why;
    const QString target = m_directory + QLatin1Char('/') + path;
    const QString parent = QFileInfo(target).absolutePath();
    // The checks above keep the path inside, and the staging directory holds
    // no link, so mkpath and open stay in it too.
    if (!QDir().mkpath(parent))
        return QStringLiteral("cannot make the directory of %1. A file of the package has the same name").arg(path);
    const int fd =
        ::open(QFile::encodeName(target).constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0)
        return errno == EEXIST ? QStringLiteral("the source holds %1 twice").arg(path)
                               : QStringLiteral("cannot write %1").arg(path);
    qsizetype written = 0;
    while (written < content.size()) {
        const ssize_t n = ::write(fd, content.constData() + written, size_t(content.size() - written));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            ::close(fd);
            return QStringLiteral("cannot write %1").arg(path);
        }
        written += n;
    }
    ::close(fd);
    ++m_files;
    m_total += content.size();
    return {};
}

} // namespace PhosphorPackages

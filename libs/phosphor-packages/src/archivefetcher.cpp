// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Fetch.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <archive.h>
#include <archive_entry.h>

#include <memory>
#include <utility>

namespace PhosphorPackages {

namespace {
struct Member
{
    QString path;
    QByteArray content;
    bool executable;
};

struct ArchiveDeleter
{
    void operator()(archive* a) const
    {
        archive_read_free(a);
    }
};
} // namespace

ArchiveFetcher::ArchiveFetcher(const AppProfile& profile)
    : m_profile(profile)
{
}

QString ArchiveFetcher::download(const QString& url, QByteArray& out, bool* unreachable) const
{
    out.clear();
    if (unreachable)
        *unreachable = false;
    const qint64 limit = m_profile.limits.maxDownloadBytes;
    const QUrl parsed(url);
    if (parsed.isLocalFile()) {
        QFile file(parsed.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) {
            if (unreachable)
                *unreachable = !file.exists();
            return QStringLiteral("cannot read %1").arg(parsed.toLocalFile());
        }
        out = file.read(limit + 1);
        if (out.size() > limit)
            return QStringLiteral("the download is larger than %1 bytes").arg(limit);
        return {};
    }
    if (!QCoreApplication::instance())
        return QStringLiteral("a download needs a QCoreApplication");
    QNetworkAccessManager manager;
    QNetworkRequest request(parsed);
    // Redirects only to HTTPS: never from TLS to plain HTTP.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(m_profile.limits.timeoutSeconds * 1000);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QString(m_profile.appName + QStringLiteral(" package installer")));
    // The manager owns the reply, and both end with this call.
    QNetworkReply* reply = manager.get(request);
    QEventLoop loop;
    QString error;
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        out += reply->readAll();
        if (out.size() > limit) {
            error = QStringLiteral("the download is larger than %1 bytes").arg(limit);
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    // The transfer timeout counts only a pause: this one counts the whole download.
    QTimer::singleShot(m_profile.limits.timeoutSeconds * 1000, reply, [&] {
        error = QStringLiteral("the download took longer than %1 seconds").arg(m_profile.limits.timeoutSeconds);
        if (unreachable)
            *unreachable = true;
        reply->abort();
    });
    if (!reply->isFinished())
        loop.exec();
    if (!error.isEmpty())
        return error;
    out += reply->readAll();
    if (out.size() > limit)
        return QStringLiteral("the download is larger than %1 bytes").arg(limit);
    if (reply->error() != QNetworkReply::NoError) {
        if (unreachable) {
            switch (reply->error()) {
            case QNetworkReply::ConnectionRefusedError:
            case QNetworkReply::RemoteHostClosedError:
            case QNetworkReply::HostNotFoundError:
            case QNetworkReply::TimeoutError:
            case QNetworkReply::TemporaryNetworkFailureError:
            case QNetworkReply::NetworkSessionFailedError:
            case QNetworkReply::UnknownNetworkError:
            case QNetworkReply::ProxyConnectionRefusedError:
            case QNetworkReply::ProxyConnectionClosedError:
            case QNetworkReply::ProxyNotFoundError:
            case QNetworkReply::ProxyTimeoutError:
                *unreachable = true;
                break;
            default:
                break;
            }
        }
        return QStringLiteral("cannot download %1: %2").arg(url, reply->errorString());
    }
    if (reply->url().scheme() != QLatin1String("https"))
        return QStringLiteral("the download of %1 left HTTPS").arg(url);
    return {};
}

QString ArchiveFetcher::fetch(const Source& source, const QString& expectedSha256, const QString& staging,
                              QString& sha256) const
{
    sha256.clear();
    if (source.kind != Source::Kind::Archive)
        return QStringLiteral("%1 is not an archive").arg(source.spec);
    QByteArray archive;
    if (const QString why = download(source.url, archive); !why.isEmpty())
        return why;
    sha256 = QString::fromLatin1(QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex());
    if (!expectedSha256.isEmpty() && sha256 != expectedSha256)
        return QStringLiteral("the archive %1 has the SHA-256 %2 now, and the lock file pins %3")
            .arg(source.spec, sha256, expectedSha256);
    return unpack(archive, staging);
}

QString ArchiveFetcher::unpack(const QByteArray& data, const QString& staging) const
{
    std::unique_ptr<archive, ArchiveDeleter> reader(archive_read_new());
    if (!reader)
        return QStringLiteral("cannot start libarchive");
    // Only filters that libarchive runs itself: never one through an outside
    // program.
    // Only the filters that libarchive runs itself. Without its library,
    // libarchive would run an outside program, and say so with ARCHIVE_WARN.
    for (const auto& [name, filter] :
         {std::pair{"gzip", &archive_read_support_filter_gzip}, std::pair{"xz", &archive_read_support_filter_xz},
          std::pair{"zstd", &archive_read_support_filter_zstd},
          std::pair{"bzip2", &archive_read_support_filter_bzip2}}) {
        if (filter(reader.get()) != ARCHIVE_OK)
            return QStringLiteral("this libarchive has no built-in %1 support").arg(QLatin1String(name));
    }
    archive_read_support_format_tar(reader.get());
    archive_read_support_format_zip(reader.get());
    if (archive_read_open_memory(reader.get(), data.constData(), size_t(data.size())) != ARCHIVE_OK)
        return QStringLiteral("the file is not an archive that the installer reads: %1")
            .arg(QString::fromUtf8(archive_error_string(reader.get())));

    Staging counter(staging, m_profile);
    QList<Member> members;
    qint64 total = 0;
    for (;;) {
        archive_entry* entry = nullptr;
        const int status = archive_read_next_header(reader.get(), &entry);
        if (status == ARCHIVE_EOF)
            break;
        if (status < ARCHIVE_WARN)
            return QStringLiteral("cannot read the archive: %1")
                .arg(QString::fromUtf8(archive_error_string(reader.get())));
        if (const QString why = counter.countEntry(); !why.isEmpty())
            return why;
        // The data of a skipped member still decompresses: the bytes that
        // the archive gave so far stay within the limits too.
        if (archive_filter_bytes(reader.get(), 0)
            > m_profile.limits.maxTotalBytes + qint64(m_profile.limits.maxEntries) * 1024)
            return QStringLiteral("the archive unpacks to more than %1 bytes").arg(m_profile.limits.maxTotalBytes);
        const char* utf8 = archive_entry_pathname_utf8(entry);
        QString path = utf8 ? QString::fromUtf8(utf8) : QString::fromLocal8Bit(archive_entry_pathname(entry));
        // The paths of `tar -C dir .` start with "./".
        while (path.startsWith(QLatin1String("./")))
            path = path.mid(2);
        if (path.startsWith(QLatin1Char('/')) || path.split(QLatin1Char('/')).contains(QLatin1String("..")))
            return QStringLiteral("the archive member \"%1\" leaves the package").arg(path.left(128));
        // Links and devices are never written. Directories come from the
        // paths of the files.
        if (archive_entry_filetype(entry) != AE_IFREG || archive_entry_hardlink(entry))
            continue;
        const qint64 limit = m_profile.limits.maxFileBytes;
        QByteArray content;
        char buffer[65536];
        for (;;) {
            const la_ssize_t n = archive_read_data(reader.get(), buffer, sizeof buffer);
            if (n < 0)
                return QStringLiteral("cannot read %1 in the archive: %2")
                    .arg(path.left(128), QString::fromUtf8(archive_error_string(reader.get())));
            if (n == 0)
                break;
            content.append(buffer, n);
            if (content.size() > limit)
                return QStringLiteral("%1 in the archive is larger than %2 bytes").arg(path.left(128)).arg(limit);
            if (total + content.size() > m_profile.limits.maxTotalBytes)
                return QStringLiteral("the archive unpacks to more than %1 bytes").arg(m_profile.limits.maxTotalBytes);
        }
        total += content.size();
        members.append({path, content, (archive_entry_perm(entry) & 0111) != 0});
    }
    // One top directory that holds every file is the package directory.
    QString top;
    bool strip = !members.isEmpty();
    for (const Member& member : std::as_const(members)) {
        const qsizetype slash = member.path.indexOf(QLatin1Char('/'));
        const QString first = slash < 0 ? QString() : member.path.left(slash);
        if (first.isEmpty() || (!top.isEmpty() && first != top)) {
            strip = false;
            break;
        }
        top = first;
    }
    Staging writer(staging, m_profile);
    int written = 0;
    for (const Member& member : std::as_const(members)) {
        const QString path = strip ? member.path.mid(top.size() + 1) : member.path;
        if (const QString why = writer.add(path, member.content, member.executable); !why.isEmpty())
            return why;
        ++written;
    }
    if (written - writer.skipped() <= 0)
        return QStringLiteral("the archive has no files");
    return {};
}

} // namespace PhosphorPackages

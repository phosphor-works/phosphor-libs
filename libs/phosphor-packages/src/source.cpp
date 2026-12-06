// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Source.h>

#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

namespace PhosphorPackages {

namespace {
bool archiveName(const QString& path)
{
    static const QStringList suffixes{QStringLiteral(".tar"),    QStringLiteral(".tar.gz"),  QStringLiteral(".tgz"),
                                      QStringLiteral(".tar.xz"), QStringLiteral(".tar.zst"), QStringLiteral(".tar.bz2"),
                                      QStringLiteral(".zip")};
    return std::any_of(suffixes.cbegin(), suffixes.cend(), [&](const QString& s) {
        return path.endsWith(s);
    });
}

/// A URL that git and the download take as it is: https with a host, or a
/// file URL with an absolute path, and no character that a shell or git
/// would read in another way.
bool usable(const QUrl& url)
{
    if (!url.isValid() || !url.userInfo().isEmpty() || url.hasFragment())
        return false;
    if (url.scheme() == QLatin1String("https"))
        return !url.host().isEmpty();
    if (url.scheme() == QLatin1String("file"))
        return url.host().isEmpty() && url.path().startsWith(QLatin1Char('/'));
    return false;
}
} // namespace

std::optional<Source> Source::parse(const QString& spec, QString* error)
{
    const auto fail = [&](const QString& why) -> std::optional<Source> {
        if (error)
            *error = QStringLiteral("the source \"%1\" %2").arg(spec.left(128), why);
        return std::nullopt;
    };
    if (spec.isEmpty() || spec.size() > 512 || std::any_of(spec.cbegin(), spec.cend(), [](QChar c) {
            return c.unicode() <= 0x20 || c.unicode() == 0x7f;
        }))
        return fail(QStringLiteral("must be 1 to 512 characters with no spaces or control characters"));
    Source source;
    source.spec = spec;
    if (spec.startsWith(QLatin1String("gh:"))) {
        static const QRegularExpression re(
            QStringLiteral("\\Agh:([A-Za-z0-9](?:[A-Za-z0-9-]{0,38}))/([A-Za-z0-9_.-]{1,100})\\z"));
        const auto match = re.match(spec);
        const QString repo = match.captured(2);
        if (!match.hasMatch() || repo == QLatin1String(".") || repo == QLatin1String("..")
            || repo.endsWith(QLatin1String(".git")))
            return fail(QStringLiteral("must be gh:OWNER/REPOSITORY"));
        source.kind = Kind::Git;
        // GitHub names are not case-sensitive: one spelling for each.
        source.url = QStringLiteral("https://github.com/%1/%2.git").arg(match.captured(1).toLower(), repo.toLower());
        return source;
    }
    if (spec.startsWith(QLatin1String("git+"))) {
        const QUrl url(spec.mid(4), QUrl::StrictMode);
        if (!usable(url))
            return fail(QStringLiteral("must be git+https://HOST/PATH or git+file:///PATH"));
        source.kind = Kind::Git;
        source.url = url.toString(QUrl::FullyEncoded);
        return source;
    }
    const QUrl url(spec, QUrl::StrictMode);
    if (url.scheme() == QLatin1String("http"))
        return fail(QStringLiteral("uses plain HTTP. Use HTTPS"));
    if (!usable(url) || url.hasQuery() || !archiveName(url.path()))
        return fail(
            QStringLiteral("is not gh:OWNER/REPOSITORY, a git+ URL, or an https or file URL of a .tar, "
                           ".tar.gz, .tgz, .tar.xz, .tar.zst, .tar.bz2 or .zip archive"));
    source.kind = Kind::Archive;
    source.url = url.toString(QUrl::FullyEncoded);
    return source;
}

} // namespace PhosphorPackages

// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Version.h>

#include <QRegularExpression>

#include <algorithm>

namespace PhosphorPackages {

namespace {
constexpr int MaxPart = 999999;

/// A version with 1 to 3 parts, and how many it had.
std::optional<std::pair<Version, int>> partial(const QString& text)
{
    static const QRegularExpression re(
        QStringLiteral("\\A(0|[1-9][0-9]{0,5})(?:\\.(0|[1-9][0-9]{0,5}))?(?:\\.(0|[1-9][0-9]{0,5}))?\\z"));
    const auto match = re.match(text);
    if (!match.hasMatch())
        return std::nullopt;
    Version v;
    v.major = match.captured(1).toInt();
    int parts = 1;
    if (match.hasCaptured(2)) {
        v.minor = match.captured(2).toInt();
        ++parts;
    }
    if (match.hasCaptured(3)) {
        v.patch = match.captured(3).toInt();
        ++parts;
    }
    return std::pair{v, parts};
}

/// The first version above every version that starts with the @p parts
/// first parts of @p v. Nothing when that is past the largest version.
std::optional<Version> next(const Version& v, int parts)
{
    Version n;
    if (parts == 1) {
        if (v.major >= MaxPart)
            return std::nullopt;
        n.major = v.major + 1;
    } else if (parts == 2) {
        if (v.minor >= MaxPart)
            return next(v, 1);
        n = {v.major, v.minor + 1, 0};
    } else {
        if (v.patch >= MaxPart)
            return next(v, 2);
        n = {v.major, v.minor, v.patch + 1};
    }
    return n;
}
} // namespace

std::optional<Version> Version::parse(const QString& text)
{
    const auto p = partial(text);
    if (!p || p->second != 3)
        return std::nullopt;
    return p->first;
}

std::optional<Version> Version::fromTag(const QString& tag)
{
    if (!tag.startsWith(QLatin1Char('v')))
        return std::nullopt;
    return parse(tag.mid(1));
}

QString Version::toString() const
{
    return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
}

QString Version::tag() const
{
    return QLatin1Char('v') + toString();
}

VersionRange::VersionRange()
    : m_text(QStringLiteral("*"))
{
}

VersionRange VersionRange::exactly(const Version& version)
{
    VersionRange range;
    range.m_lower = Bound{version, true};
    range.m_upper = Bound{version, true};
    range.m_text = version.toString();
    return range;
}

std::optional<VersionRange> VersionRange::parse(const QString& text, QString* error)
{
    const auto fail = [&](const QString& why) -> std::optional<VersionRange> {
        if (error)
            *error = QStringLiteral("the version range \"%1\" %2").arg(text.left(64), why);
        return std::nullopt;
    };
    const QString trimmed = text.simplified();
    if (trimmed.isEmpty() || trimmed.size() > 128)
        return fail(QStringLiteral("must have 1 to 128 characters"));
    VersionRange range;
    range.m_text = trimmed;
    const auto lower = [&](const Version& v, bool inclusive) {
        if (!range.m_lower || v > range.m_lower->version || (v == range.m_lower->version && !inclusive))
            range.m_lower = Bound{v, inclusive};
    };
    const auto upper = [&](const std::optional<Version>& v, bool inclusive) {
        if (!v)
            return;
        if (!range.m_upper || *v < range.m_upper->version || (*v == range.m_upper->version && !inclusive))
            range.m_upper = Bound{*v, inclusive};
    };
    const QStringList comparators = trimmed.split(QLatin1Char(' '));
    if (comparators.size() > 4)
        return fail(QStringLiteral("has more than 4 comparators"));
    for (const QString& comparator : comparators) {
        if (comparator == QLatin1String("*")) {
            if (comparators.size() != 1)
                return fail(QStringLiteral("joins * with another comparator"));
            continue;
        }
        QString op;
        for (const char* candidate : {">=", "<=", ">", "<", "=", "^", "~"}) {
            if (comparator.startsWith(QLatin1String(candidate))) {
                op = QLatin1String(candidate);
                break;
            }
        }
        const auto p = partial(comparator.mid(op.size()));
        if (!p)
            return fail(QStringLiteral("has the comparator \"%1\", which is not a version with an optional "
                                       ">=, >, <=, <, =, ^ or ~")
                            .arg(comparator.left(32)));
        const auto [v, parts] = *p;
        if (op == QLatin1String(">=")) {
            lower(v, true);
        } else if (op == QLatin1String(">")) {
            if (parts == 3)
                lower(v, false);
            else if (const auto n = next(v, parts))
                lower(*n, true);
            else
                return fail(QStringLiteral("contains no version"));
        } else if (op == QLatin1String("<")) {
            upper(v, false);
        } else if (op == QLatin1String("<=")) {
            if (parts == 3)
                upper(v, true);
            else
                upper(next(v, parts), false);
        } else if (op == QLatin1String("^")) {
            lower(v, true);
            // The first part that is not zero is the one that may not change.
            int fixed = 1;
            if (v.major == 0 && parts >= 2)
                fixed = (v.minor == 0 && parts == 3) ? 3 : 2;
            upper(next(v, fixed), false);
        } else if (op == QLatin1String("~")) {
            lower(v, true);
            upper(next(v, parts == 1 ? 1 : 2), false);
        } else if (parts == 3) {
            lower(v, true);
            upper(v, true);
        } else {
            lower(v, true);
            upper(next(v, parts), false);
        }
    }
    return range;
}

bool VersionRange::contains(const Version& version) const
{
    if (m_lower && (version < m_lower->version || (version == m_lower->version && !m_lower->inclusive)))
        return false;
    if (m_upper && (version > m_upper->version || (version == m_upper->version && !m_upper->inclusive)))
        return false;
    return true;
}

QString VersionRange::toString() const
{
    return m_text;
}

std::optional<Version> VersionRange::highest(const QList<Version>& versions) const
{
    std::optional<Version> best;
    for (const Version& v : versions) {
        if (contains(v) && (!best || v > *best))
            best = v;
    }
    return best;
}

} // namespace PhosphorPackages

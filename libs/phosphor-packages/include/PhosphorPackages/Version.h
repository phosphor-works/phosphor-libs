// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/phosphorpackages_export.h>

#include <QList>
#include <QString>

#include <compare>
#include <optional>

namespace PhosphorPackages {

/// A package version, `MAJOR.MINOR.PATCH` after Semantic Versioning: three
/// numbers of 1 to 6 digits with no leading zero, and no pre-release or build
/// part. The Git tag of a version is `v` and the version.
struct PHOSPHORPACKAGES_EXPORT Version
{
    int major = 0;
    int minor = 0;
    int patch = 0;

    static std::optional<Version> parse(const QString& text);
    /// The version of a tag `vX.Y.Z`, else nothing.
    static std::optional<Version> fromTag(const QString& tag);
    QString toString() const;
    QString tag() const;

    auto operator<=>(const Version&) const = default;
};

/// A range of versions: comparators that all must hold, separated by spaces.
///
/// | Form | Means |
/// | --- | --- |
/// | `*` | any version |
/// | `1.2.3`, `=1.2.3` | that version only |
/// | `1.2`, `1` | `>=1.2.0 <1.3.0`, `>=1.0.0 <2.0.0` |
/// | `^1.2.3`, `^0.3`, `^0.0.3` | `>=1.2.3 <2.0.0`, `>=0.3.0 <0.4.0`, `>=0.0.3 <0.0.4` |
/// | `~1.2.3`, `~1` | `>=1.2.3 <1.3.0`, `>=1.0.0 <2.0.0` |
/// | `>=1.2.3`, `>1.2.3`, `<2.0.0`, `<=2.0.0` | a bound |
class PHOSPHORPACKAGES_EXPORT VersionRange
{
public:
    /// Any version.
    VersionRange();
    /// The range of @p text, else nothing, and the reason in @p error.
    static std::optional<VersionRange> parse(const QString& text, QString* error = nullptr);
    /// Exactly @p version.
    static VersionRange exactly(const Version& version);

    bool contains(const Version& version) const;
    /// The text that it was parsed from.
    QString toString() const;
    /// The highest of @p versions that it contains, else nothing.
    std::optional<Version> highest(const QList<Version>& versions) const;

    bool operator==(const VersionRange& other) const
    {
        return m_text == other.m_text;
    }

private:
    struct Bound
    {
        Version version;
        bool inclusive = true;
    };
    std::optional<Bound> m_lower;
    std::optional<Bound> m_upper;
    QString m_text;
};

} // namespace PhosphorPackages

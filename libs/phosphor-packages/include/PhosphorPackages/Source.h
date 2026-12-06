// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorPackages/phosphorpackages_export.h>

#include <QString>

#include <optional>

namespace PhosphorPackages {

/// Where a package comes from.
///
/// | Spec | Kind | Fetched from |
/// | --- | --- | --- |
/// | `gh:owner/repo` | Git | `https://github.com/owner/repo.git` |
/// | `git+https://host/path`, `git+file:///path` | Git | the URL after `git+` |
/// | `https://host/name.tar.gz`, `file:///path/name.zip` | Archive | the URL |
///
/// An archive URL ends in `.tar`, `.tar.gz`, `.tgz`, `.tar.xz`, `.tar.zst`,
/// `.tar.bz2` or `.zip`. A Git source has its versions in tags `vX.Y.Z`. An
/// archive holds one version, the one that its manifest declares. Plain HTTP
/// is refused. The owner and repository of `gh:` are not case-sensitive.
struct PHOSPHORPACKAGES_EXPORT Source
{
    enum class Kind {
        Git,
        Archive,
    };
    Kind kind = Kind::Git;
    QString spec; ///< as given
    QString url; ///< what git or the download gets

    static std::optional<Source> parse(const QString& spec, QString* error = nullptr);
    /// Whether it is on this computer: a file: or git+file: URL.
    bool local() const
    {
        return url.startsWith(QLatin1String("file:"));
    }
    /// Whether two sources fetch the same thing.
    bool sameAs(const Source& other) const
    {
        return kind == other.kind && url == other.url;
    }
};

} // namespace PhosphorPackages

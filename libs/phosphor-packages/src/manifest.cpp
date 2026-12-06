// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Manifest.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace PhosphorPackages {

namespace {
constexpr int MaxDependencies = 32;
constexpr qint64 MaxManifestBytes = 64 * 1024;
constexpr int MaxReason = 512;
constexpr int MaxSource = 512;
} // namespace

QString Manifest::kindName(Kind kind)
{
    return kind == Kind::Library ? QStringLiteral("library") : QStringLiteral("package");
}

QString Manifest::parse(const QByteArray& json, const AppProfile& profile, Manifest& out)
{
    out = {};
    if (json.size() > MaxManifestBytes)
        return QStringLiteral("package.json is larger than 64 KiB");
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return QStringLiteral("package.json is not a JSON object");
    const QJsonObject manifest = document.object();

    out.id = manifest.value(QLatin1String("id")).toString();
    if (!isPackageId(out.id))
        return QStringLiteral("id must be 1 to 64 letters, digits, _ and -, and must not start with -");
    const auto version = Version::parse(manifest.value(QLatin1String("version")).toString());
    if (!version)
        return QStringLiteral("version must be X.Y.Z: three numbers of 1 to 6 digits, with no leading zero");
    out.version = *version;
    if (manifest.value(QLatin1String("api_version")) != QJsonValue(profile.apiVersion))
        return QStringLiteral("api_version must be %1").arg(profile.apiVersion);

    const QJsonValue kind = manifest.value(QLatin1String("kind"));
    if (kind.isUndefined() || kind == QJsonValue(QLatin1String("package")))
        out.kind = Kind::Package;
    else if (kind == QJsonValue(QLatin1String("library")))
        out.kind = Kind::Library;
    else
        return QStringLiteral("kind must be \"package\" or \"library\"");

    const QJsonValue permissions = manifest.value(QLatin1String("permissions"));
    if (!permissions.isUndefined()) {
        if (!permissions.isObject())
            return QStringLiteral("permissions must map each permission to the reason that the package needs it");
        const QJsonObject declared = permissions.toObject();
        if (out.kind == Kind::Library && !declared.isEmpty())
            return QStringLiteral(
                "a library declares no permissions: it runs with the permissions of the package that requires it");
        for (auto it = declared.begin(); it != declared.end(); ++it) {
            if (!profile.permissionNames.contains(it.key()))
                return QStringLiteral("permission %1 is unknown. The permissions are %2")
                    .arg(it.key().left(64), profile.permissionNames.join(QStringLiteral(", ")));
            const QString reason = it.value().toString();
            if (!it.value().isString() || reason.trimmed().isEmpty() || reason.size() > MaxReason)
                return QStringLiteral("the reason of permission %1 must be text of 1 to %2 characters")
                    .arg(it.key())
                    .arg(MaxReason);
            out.permissions.insert(it.key(), reason);
        }
    }

    const QJsonValue dependencies = manifest.value(QLatin1String("dependencies"));
    if (!dependencies.isUndefined() && !dependencies.isObject())
        return QStringLiteral(
            "dependencies must map package IDs to a version range, or to a source or a path "
            "and a version");
    const QJsonObject deps = dependencies.toObject();
    if (deps.size() > MaxDependencies)
        return QStringLiteral("a package has at most %1 dependencies").arg(MaxDependencies);
    for (auto it = deps.begin(); it != deps.end(); ++it) {
        Dependency dep;
        dep.id = it.key();
        if (!isPackageId(dep.id))
            return QStringLiteral("dependency %1 must be a package ID").arg(dep.id.left(64));
        if (dep.id == out.id)
            return QStringLiteral("a package cannot depend on itself");
        QString why;
        if (it.value().isString()) {
            // The short form, which a package index resolves.
            const auto range = VersionRange::parse(it.value().toString(), &why);
            if (!range)
                return QStringLiteral("dependency %1: %2").arg(dep.id, why);
            dep.range = *range;
        } else if (it.value().isObject()) {
            const QJsonObject fields = it.value().toObject();
            const QJsonValue path = fields.value(QLatin1String("path"));
            const QJsonValue source = fields.value(QLatin1String("source"));
            const QString versionText = fields.value(QLatin1String("version")).toString();
            if (path.isUndefined() == source.isUndefined())
                return QStringLiteral("dependency %1 needs either a source or a path").arg(dep.id);
            if (!path.isUndefined()) {
                const auto exact = Version::parse(versionText);
                const QString clean = QDir::cleanPath(path.toString());
                // A relative path that stays in the package.
                if (!path.isString() || path.toString().isEmpty() || !exact || QDir::isAbsolutePath(clean)
                    || clean == QLatin1String(".") || clean == QLatin1String("..")
                    || clean.startsWith(QLatin1String("../")) || clean.contains(QLatin1Char('\\')))
                    return QStringLiteral("dependency %1 needs a path in the package and an exact version").arg(dep.id);
                dep.path = clean;
                dep.range = VersionRange::exactly(*exact);
            } else {
                if (!source.isString() || source.toString().isEmpty() || source.toString().size() > MaxSource)
                    return QStringLiteral("dependency %1 needs a source of 1 to %2 characters")
                        .arg(dep.id)
                        .arg(MaxSource);
                const auto range = VersionRange::parse(versionText.isEmpty() ? QStringLiteral("*") : versionText, &why);
                if (!range)
                    return QStringLiteral("dependency %1: %2").arg(dep.id, why);
                dep.source = source.toString();
                dep.range = *range;
            }
        } else {
            return QStringLiteral("dependency %1 must be a version range or an object").arg(dep.id);
        }
        out.dependencies.append(dep);
    }
    return {};
}

QString Manifest::read(const QString& directory, const AppProfile& profile, Manifest& out)
{
    QFile file(QDir(directory).filePath(QStringLiteral("package.json")));
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("the package has no readable package.json");
    return parse(file.read(MaxManifestBytes + 1), profile, out);
}

} // namespace PhosphorPackages

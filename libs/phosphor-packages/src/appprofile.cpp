// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/AppProfile.h>

#include <QRegularExpression>

namespace PhosphorPackages {

namespace {
/// Suffixes of code that runs outside the app's own interpreter and shader
/// compiler: native libraries and programs, WASM, and scripts of other
/// interpreters.
const QStringList& foreignCodeSuffixes()
{
    static const QStringList suffixes{
        QStringLiteral(".so"),
        QStringLiteral(".dll"),
        QStringLiteral(".dylib"),
        QStringLiteral(".exe"),
        QStringLiteral(".wasm"),
        QStringLiteral(".o"),
        QStringLiteral(".a"),
        QStringLiteral(".bin"),
        QStringLiteral(".elf"),
        QStringLiteral(".lua"),
        QStringLiteral(".py"),
        QStringLiteral(".sh"),
        QStringLiteral(".bash"),
        QStringLiteral(".zsh"),
        QStringLiteral(".fish"),
        QStringLiteral(".pl"),
        QStringLiteral(".rb"),
        QStringLiteral(".js"),
        QStringLiteral(".mjs"),
        QStringLiteral(".cjs"),
        QStringLiteral(".ts"),
        QStringLiteral(".php"),
        QStringLiteral(".jar"),
        QStringLiteral(".class"),
        QStringLiteral(".spv"),
        // The code kinds of the apps themselves: a package holds only those
        // that its app names in codeSuffixes.
        QStringLiteral(".luau"),
        QStringLiteral(".qml"),
        QStringLiteral(".glsl"),
        QStringLiteral(".frag"),
        QStringLiteral(".vert"),
        QStringLiteral(".comp"),
        QStringLiteral(".geom"),
        QStringLiteral(".tesc"),
        QStringLiteral(".tese"),
        QStringLiteral(".hlsl"),
        QStringLiteral(".wgsl"),
    };
    return suffixes;
}
} // namespace

namespace {
/// Whether @p content is a PE program: "MZ", and at the offset that its
/// header gives, "PE\0\0". A text file that starts with "MZ" is not one.
bool portableExecutable(const QByteArray& content)
{
    if (!content.startsWith("MZ") || content.size() < 0x40)
        return false;
    const auto byte = [&](qsizetype i) {
        return quint32(quint8(content.at(i)));
    };
    const quint32 offset = byte(0x3c) | byte(0x3d) << 8 | byte(0x3e) << 16 | byte(0x3f) << 24;
    return offset <= quint32(content.size() - 4) && content.mid(offset, 4) == QByteArray("PE\0\0", 4);
}
} // namespace

QString AppProfile::checkFile(const QString& relativePath, const QByteArray& content, bool executable) const
{
    if (executable)
        return QStringLiteral("%1 is executable, and a package holds no programs").arg(relativePath);
    // The signatures of ELF, Mach-O (both orders, and the universal form), PE
    // and WASM binaries.
    static const QList<QByteArray> signatures{
        QByteArrayLiteral("\x7f"
                          "ELF"),
        QByteArrayLiteral("\xfe\xed\xfa\xce"),
        QByteArrayLiteral("\xfe\xed\xfa\xcf"),
        QByteArrayLiteral("\xce\xfa\xed\xfe"),
        QByteArrayLiteral("\xcf\xfa\xed\xfe"),
        QByteArrayLiteral("\xca\xfe\xba\xbe"),
        QByteArray("\0asm", 4),
    };
    for (const QByteArray& signature : signatures) {
        if (content.startsWith(signature) || portableExecutable(content))
            return QStringLiteral("%1 is a native or WASM binary, and a package holds no compiled code")
                .arg(relativePath);
    }
    if (content.startsWith("#!"))
        return QStringLiteral("%1 is a script with #!, and a package holds no programs").arg(relativePath);
    const QString lower = relativePath.toLower();
    for (const QString& suffix : foreignCodeSuffixes()) {
        if (lower.endsWith(suffix) && !codeSuffixes.contains(suffix))
            return QStringLiteral("%1 is code of a kind that a package cannot hold. Its code is %2 files only")
                .arg(relativePath, codeSuffixes.join(QStringLiteral(", ")));
    }
    return {};
}

bool isPackageId(const QString& id)
{
    static const QRegularExpression re(QStringLiteral("\\A[A-Za-z0-9_][A-Za-z0-9_-]{0,63}\\z"));
    return re.match(id).hasMatch();
}

bool isIndexName(const QString& name)
{
    static const QRegularExpression re(QStringLiteral("\\A[a-z0-9][a-z0-9-]{0,31}\\z"));
    return re.match(name).hasMatch();
}

} // namespace PhosphorPackages

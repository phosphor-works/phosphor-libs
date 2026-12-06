// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Manifest.h>

#include <QTest>

using namespace PhosphorPackages;

namespace {
AppProfile profile()
{
    AppProfile p;
    p.appName = QStringLiteral("example");
    p.apiVersion = 2;
    p.permissionNames = {QStringLiteral("files.read"), QStringLiteral("process")};
    p.codeSuffixes = {QStringLiteral(".luau"), QStringLiteral(".glsl")};
    return p;
}
} // namespace

class TestManifest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void readsTheFieldsOfTheInstaller()
    {
        Manifest m;
        const QString error = Manifest::parse(R"({
            "id": "tool", "version": "1.2.3", "api_version": 2, "entry": "main",
            "permissions": {"files.read": "It reads the project file."},
            "dependencies": {
                "fmt": {"source": "gh:alice/fmt", "version": "^0.3"},
                "vendored": {"path": "deps/vendored", "version": "1.0.0"},
                "short": "^2"
            }})",
                                              profile(), m);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(m.id, QStringLiteral("tool"));
        QCOMPARE(m.version, (Version{1, 2, 3}));
        QCOMPARE(m.kind, Manifest::Kind::Package);
        QCOMPARE(m.permissions.value(QStringLiteral("files.read")), QStringLiteral("It reads the project file."));
        QCOMPARE(m.dependencies.size(), 3);
        for (const Dependency& dep : m.dependencies) {
            if (dep.id == QLatin1String("fmt")) {
                QCOMPARE(dep.source, QStringLiteral("gh:alice/fmt"));
                QVERIFY(dep.range.contains({0, 3, 7}));
                QVERIFY(!dep.vendored());
            } else if (dep.id == QLatin1String("vendored")) {
                QVERIFY(dep.vendored());
                QCOMPARE(dep.path, QStringLiteral("deps/vendored"));
                QVERIFY(dep.range.contains({1, 0, 0}));
                QVERIFY(!dep.range.contains({1, 0, 1}));
            } else {
                QCOMPARE(dep.id, QStringLiteral("short"));
                QVERIFY(dep.source.isEmpty());
                QVERIFY(!dep.vendored());
            }
        }
    }

    void readsALibrary()
    {
        Manifest m;
        QVERIFY(
            Manifest::parse(R"({"id": "fmt", "version": "0.3.1", "api_version": 2, "kind": "library"})", profile(), m)
                .isEmpty());
        QCOMPARE(m.kind, Manifest::Kind::Library);
    }

    void refuses_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("why");
        QTest::newRow("not json") << QByteArray("{") << "not a JSON object";
        QTest::newRow("id") << QByteArray(R"({"id": "-x", "version": "1.0.0", "api_version": 2})") << "id must";
        QTest::newRow("version") << QByteArray(R"({"id": "x", "version": "1.0", "api_version": 2})") << "version must";
        QTest::newRow("api") << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 1})")
                             << "api_version must be 2";
        QTest::newRow("kind") << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2, "kind": "app"})")
                              << "kind must";
        QTest::newRow("unknown permission")
            << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2, "permissions": {"root": "y"}})")
            << "permission root is unknown";
        QTest::newRow("no reason") << QByteArray(
            R"({"id": "x", "version": "1.0.0", "api_version": 2, "permissions": {"process": " "}})")
                                   << "reason of permission process";
        QTest::newRow("library with permissions")
            << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2, "kind": "library",
                              "permissions": {"process": "Runs git."}})")
            << "a library declares no permissions";
        QTest::newRow("source and path") << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2,
                              "dependencies": {"y": {"source": "gh:a/y", "path": "y", "version": "1.0.0"}}})")
                                         << "either a source or a path";
        QTest::newRow("vendored range") << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2,
                              "dependencies": {"y": {"path": "y", "version": "^1.0.0"}}})")
                                        << "exact version";
        QTest::newRow("bad range") << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2,
                              "dependencies": {"y": {"source": "gh:a/y", "version": "latest"}}})")
                                   << "version range";
        for (const char* path : {"../outside", "/abs", ".", "a/../../b", "a\\\\b"})
            QTest::newRow(path) << QByteArray(R"({"id": "x", "version": "1.0.0", "api_version": 2,
                              "dependencies": {"y": {"path": ")"
                                              + QByteArray(path) + R"(", "version": "1.0.0"}}})")
                                << "needs a path in the package";
        QTest::newRow("itself") << QByteArray(
            R"({"id": "x", "version": "1.0.0", "api_version": 2, "dependencies": {"x": "1"}})")
                                << "itself";
    }
    void refuses()
    {
        QFETCH(QByteArray, json);
        QFETCH(QString, why);
        Manifest m;
        const QString error = Manifest::parse(json, profile(), m);
        QVERIFY2(error.contains(why), qPrintable(error));
    }

    // Code is the app's code suffixes only. A data file of any type installs.
    void checksTheFilesOfAPackage()
    {
        const AppProfile p = profile();
        QVERIFY(p.checkFile(QStringLiteral("init.luau"), "return {}", false).isEmpty());
        QVERIFY(p.checkFile(QStringLiteral("shaders/a/effect.glsl"), "void main", false).isEmpty());
        QVERIFY(p.checkFile(QStringLiteral("images/logo.png"), "\x89PNG", false).isEmpty());
        QVERIFY(p.checkFile(QStringLiteral("fonts/a.ttf"), QByteArray("\0\1\0\0", 4), false).isEmpty());
        QVERIFY(p.checkFile(QStringLiteral("colors.json"), "{}", false).isEmpty());
        QVERIFY(p.checkFile(QStringLiteral("init.luau"), "return {}", true).contains(QLatin1String("executable")));
        QVERIFY(p.checkFile(QStringLiteral("lib.so"), "x", false).contains(QLatin1String("code of a kind")));
        QVERIFY(p.checkFile(QStringLiteral("a.wasm"), "x", false).contains(QLatin1String("code of a kind")));
        QVERIFY(p.checkFile(QStringLiteral("run.py"), "print()", false).contains(QLatin1String("code of a kind")));
        QVERIFY(p.checkFile(QStringLiteral("data.dat"),
                            "\x7f"
                            "ELF\2\1",
                            false)
                    .contains(QLatin1String("binary")));
        QVERIFY(p.checkFile(QStringLiteral("data.dat"), QByteArray("\0asm\1\0\0\0", 8), false)
                    .contains(QLatin1String("binary")));
        QVERIFY(p.checkFile(QStringLiteral("README"), "#!/bin/sh\n", false).contains(QLatin1String("#!")));
        // A code kind of another app is refused too.
        QVERIFY(p.checkFile(QStringLiteral("view.qml"), "Item {}", false).contains(QLatin1String("code of a kind")));
        // "MZ" alone is text. A PE program has "PE\0\0" at the offset of its header.
        QByteArray text = "MZ is the start of this note." + QByteArray(80, ' ');
        QVERIFY(p.checkFile(QStringLiteral("notes.txt"), text, false).isEmpty());
        QByteArray program = "MZ" + QByteArray(0x3a, '\0') + QByteArray("\x40\0\0\0", 4) + QByteArray("PE\0\0", 4);
        QVERIFY(p.checkFile(QStringLiteral("data.dat"), program, false).contains(QLatin1String("binary")));
    }
};

QTEST_GUILESS_MAIN(TestManifest)
#include "test_manifest.moc"

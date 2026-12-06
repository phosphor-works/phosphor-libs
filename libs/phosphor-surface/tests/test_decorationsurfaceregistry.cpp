// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSurface/DecorationProfileTree.h>
#include <PhosphorSurface/DecorationSurfaceRegistry.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QtTest/QtTest>

using namespace PhosphorSurfaceShaders;

namespace {

QJsonObject treeWithOverridesAt(const QStringList& paths)
{
    QJsonArray overrides;
    for (const QString& path : paths) {
        QJsonObject profile;
        profile.insert(QLatin1String("chain"), QJsonArray{path});
        overrides.append(QJsonObject{{QLatin1String("path"), path}, {QLatin1String("profile"), profile}});
    }
    return QJsonObject{{QLatin1String("overrides"), overrides}};
}

} // namespace

class TestDecorationSurfaceRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void cleanup()
    {
        resetDecorationSurfaces();
    }

    /// The guard: the library holds the mechanism and the two shared rows,
    /// and no surface of an app. A host that registers nothing can decorate
    /// the shell root and the pointer only.
    void library_holds_only_the_shared_rows()
    {
        const QList<DecorationSurface> expected{
            {QStringLiteral("shell"), true, false},
            {QStringLiteral("pointer"), true, false},
        };
        QCOMPARE(builtInDecorationSurfaces(), expected);
        QCOMPARE(registeredDecorationSurfaces(), expected);
        QCOMPARE(decorationSupportedSurfacePaths(), (QStringList{QStringLiteral("shell"), QStringLiteral("pointer")}));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("window")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("osd")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("shell.panel")));

        // So a tree parsed with no registration keeps only those two paths.
        const DecorationProfileTree tree = DecorationProfileTree::fromJson(
            treeWithOverridesAt({QStringLiteral("window.tiled"), QStringLiteral("shell"), QStringLiteral("osd"),
                                 QStringLiteral("pointer")}));
        QCOMPARE(tree.overriddenPaths(), (QStringList{QStringLiteral("shell"), QStringLiteral("pointer")}));
    }

    void registration_supports_the_row_and_its_ancestors()
    {
        registerDecorationSurfaces({{QStringLiteral("window.tiled")}, {QStringLiteral("popup.menu.item")}});
        QVERIFY(decorationSurfaceSupported(QStringLiteral("window.tiled")));
        QVERIFY(decorationSurfaceSupported(QStringLiteral("window")));
        QVERIFY(decorationSurfaceSupported(QStringLiteral("popup.menu")));
        QVERIFY(decorationSurfaceSupported(QStringLiteral("popup")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("window.snapped")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("window.tiled.extra")));
        QVERIFY(!decorationSurfaceSupported(QString()));
        const QStringList supported = decorationSupportedSurfacePaths();
        for (const char* path :
             {"shell", "pointer", "window.tiled", "window", "popup.menu.item", "popup.menu", "popup"})
            QVERIFY2(supported.contains(QString::fromLatin1(path)), path);
        QCOMPARE(supported.size(), 7);
        // A row that inherits the baseline does not isolate.
        QVERIFY(!decorationPathIsBaselineIsolated(QStringLiteral("window.tiled")));
    }

    /// Two hosts in one process (an app and a library that it embeds) can
    /// register the same row. It stays one row in its first place, and the
    /// flags of both registrations apply.
    void a_second_registration_merges_into_the_first_row()
    {
        registerDecorationSurfaces({{QStringLiteral("osd")}});
        registerDecorationSurfaces({{QStringLiteral("osd")}, {QStringLiteral("shell"), false, true}});
        const QList<DecorationSurface> expected{
            {QStringLiteral("shell"), true, true},
            {QStringLiteral("pointer"), true, false},
            {QStringLiteral("osd"), false, false},
        };
        QCOMPARE(registeredDecorationSurfaces(), expected);
        // The flag of the built-in row survives a registration that clears it.
        QVERIFY(decorationPathIsBaselineIsolated(QStringLiteral("shell")));
    }

    void a_row_that_is_not_a_dot_path_is_ignored()
    {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("not a dot path")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("not a dot path")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("not a dot path")));
        registerDecorationSurfaces({{QString()}, {QStringLiteral("window..tiled")}, {QStringLiteral(".osd")}});
        QCOMPARE(registeredDecorationSurfaces(), builtInDecorationSurfaces());
    }

    void an_isolated_row_isolates_its_subtree_on_whole_segments()
    {
        registerDecorationSurfaces({{QStringLiteral("lock"), true, false}, {QStringLiteral("lock.card")}});
        QVERIFY(decorationPathIsBaselineIsolated(QStringLiteral("lock")));
        QVERIFY(decorationPathIsBaselineIsolated(QStringLiteral("lock.card")));
        QVERIFY(decorationPathIsBaselineIsolated(QStringLiteral("lock.card.deeper")));
        QVERIFY(!decorationPathIsBaselineIsolated(QStringLiteral("locksmith")));

        DecorationProfileTree tree;
        DecorationProfile baseline;
        baseline.chain = QStringList{QStringLiteral("border")};
        tree.setBaseline(baseline);
        QCOMPARE(tree.resolve(QStringLiteral("lock.card")).chain.value_or(QStringList{}), QStringList{});
    }

    /// A store that keeps the tree for another process opens that process's
    /// family: every path below the row is kept, without a row of its own.
    void an_open_subtree_keeps_every_path_below_it()
    {
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("shell.dock")));
        registerDecorationSurfaces({{QStringLiteral("shell"), false, true}});
        QVERIFY(decorationSurfaceSupported(QStringLiteral("shell.dock")));
        QVERIFY(decorationSurfaceSupported(QStringLiteral("shell.dock.menu")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("shellfish")));
        // The list names rows and ancestors only.
        QVERIFY(!decorationSupportedSurfacePaths().contains(QStringLiteral("shell.dock")));

        const DecorationProfileTree tree = DecorationProfileTree::fromJson(
            treeWithOverridesAt({QStringLiteral("shell.dock"), QStringLiteral("shellfish")}));
        QCOMPARE(tree.overriddenPaths(), QStringList{QStringLiteral("shell.dock")});
    }

    void reset_restores_the_built_in_rows()
    {
        registerDecorationSurfaces({{QStringLiteral("osd")}, {QStringLiteral("pointer"), false, true}});
        resetDecorationSurfaces();
        QCOMPARE(registeredDecorationSurfaces(), builtInDecorationSurfaces());
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("osd")));
        QVERIFY(!decorationSurfaceSupported(QStringLiteral("pointer.trail")));
    }
};

QTEST_GUILESS_MAIN(TestDecorationSurfaceRegistry)
#include "test_decorationsurfaceregistry.moc"

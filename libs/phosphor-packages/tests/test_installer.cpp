// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "TestRepos.h"

#include <PhosphorPackages/Installer.h>
#include <PhosphorPackages/Resolver.h>
#include <PhosphorPackages/Store.h>

#include <QTemporaryDir>
#include <QUrl>

using namespace PhosphorPackages;
using namespace TestRepos;

namespace {
/// A catalog of manifests that a test writes, by source and version.
class FakeCatalog : public Catalog
{
public:
    QMap<QString, QMap<QString, QByteArray>> sources; ///< url -> version -> package.json
    int listed = 0;
    AppProfile profile;

    QString versions(const Source& source, QList<Candidate>& out) override
    {
        ++listed;
        out.clear();
        if (!sources.contains(source.url))
            return QStringLiteral("no such source");
        for (const QString& v : sources.value(source.url).keys())
            out.append({*Version::parse(v), QString(40, QLatin1Char('c')), {}, {}, {}});
        return {};
    }
    QString manifest(const Source& source, Candidate& candidate, Manifest& out) override
    {
        candidate.tree = QStringLiteral("sha256-") + QString(64, QLatin1Char('0'));
        return Manifest::parse(sources.value(source.url).value(candidate.version.toString()), profile, out);
    }
};
} // namespace

class TestInstaller : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_root;
    AppProfile m_profile;

    QString path(const QString& name) const
    {
        return m_root.filePath(name);
    }
    QString spec(const QString& repo) const
    {
        return QStringLiteral("git+") + QUrl::fromLocalFile(path(repo)).toString();
    }
    /// The library fmt with the versions @p versions.
    void makeLibrary(const QStringList& versions)
    {
        const QString repo = path(QStringLiteral("fmt"));
        initRepo(repo);
        for (const QString& v : versions) {
            put(repo + QStringLiteral("/package.json"),
                manifest(QStringLiteral("fmt"), v,
                         R"("kind": "library", "entry": "init", "modules": {"init": "init.luau"})"));
            put(repo + QStringLiteral("/init.luau"), "return { version = \"" + v.toUtf8() + "\" }");
            commitAndTag(repo, QLatin1Char('v') + v);
        }
    }
    /// A version of the package tool that requires fmt in @p range.
    void tagTool(const QString& version, const QString& range, const QByteArray& permissions = "{}")
    {
        const QString repo = path(QStringLiteral("tool"));
        if (!QFileInfo::exists(repo + QStringLiteral("/.git")))
            initRepo(repo);
        put(repo + QStringLiteral("/package.json"),
            manifest(QStringLiteral("tool"), version,
                     "\"permissions\": " + permissions + ", \"dependencies\": {\"fmt\": {\"source\": \""
                         + spec(QStringLiteral("fmt")).toUtf8() + "\", \"version\": \"" + range.toUtf8() + "\"}}"));
        put(repo + QStringLiteral("/init.luau"), "return require(\"@fmt\")");
        commitAndTag(repo, QLatin1Char('v') + version);
    }
    QString applyPlan(QString (Installer::*make)(Plan&), Plan& plan)
    {
        Installer installer(m_profile);
        if (const QString why = installer.open(); !why.isEmpty())
            return why;
        if (const QString why = (installer.*make)(plan); !why.isEmpty())
            return why;
        return installer.apply(plan);
    }
    Lock lock() const
    {
        Lock l;
        Lock::read(m_profile.lockFile, l);
        return l;
    }
    QString linked(const QString& id) const
    {
        return QFileInfo(m_profile.linkDir + QLatin1Char('/') + id).symLinkTarget();
    }

private Q_SLOTS:
    void initTestCase()
    {
        qputenv("HOME", QFile::encodeName(path(QStringLiteral("home"))));
    }
    void cleanup()
    {
        // The store is read-only: the temporary directory cannot remove it.
        removeTree(m_profile.storeDir);
    }
    void init()
    {
        removeTree(m_root.filePath(QStringLiteral("store")));
        QDir(m_root.path()).removeRecursively();
        QDir().mkpath(m_root.path());
        m_profile = {};
        m_profile.appName = QStringLiteral("example");
        m_profile.permissionNames = {QStringLiteral("files.read"), QStringLiteral("process")};
        m_profile.codeSuffixes = {QStringLiteral(".luau")};
        m_profile.storeDir = path(QStringLiteral("store"));
        m_profile.linkDir = path(QStringLiteral("packages"));
        m_profile.lockFile = path(QStringLiteral("config/packages.lock.json"));
    }

    // workspace#148: a package installs with its library, updates, rolls
    // back and syncs offline from the lock file.
    void installsUpdatesRollsBackAndSyncs()
    {
        makeLibrary({QStringLiteral("0.3.0"), QStringLiteral("0.3.1"), QStringLiteral("0.4.0")});
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.3"));

        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        // One installer at a time.
        QVERIFY(Installer(m_profile).open().contains(QLatin1String("another installer")));
        Plan plan;
        QString why = installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.changes.size(), 2);
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 1}));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).requiredBy, QStringList{QStringLiteral("tool")});
        QVERIFY(plan.next.packages.value(QStringLiteral("tool")).direct());
        QVERIFY(installer.apply(plan).isEmpty());
        QVERIFY(installer.verify().isEmpty());
        Lock first = lock();
        const LockEntry tool = first.packages.value(QStringLiteral("tool"));
        const LockEntry fmt = first.packages.value(QStringLiteral("fmt"));
        QCOMPARE(tool.range, QStringLiteral("*"));
        QCOMPARE(fmt.kind, Manifest::Kind::Library);
        Store store(m_profile);
        QCOMPARE(linked(QStringLiteral("tool")), store.directory(QStringLiteral("tool"), tool.tree));
        QVERIFY(linked(QStringLiteral("fmt")).isEmpty());
        QVERIFY(QFileInfo(store.directory(QStringLiteral("fmt"), fmt.tree) + QStringLiteral("/init.luau")).isFile());

        // An update to a version that requires a newer library, with a new
        // permission for the app to ask about.
        tagTool(QStringLiteral("1.1.0"), QStringLiteral("^0.4"), R"({"process": "It runs git."})");
        why = installer.planUpdate({}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).version, (Version{1, 1, 0}));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 4, 0}));
        bool asked = false;
        for (const Change& change : std::as_const(plan.changes)) {
            if (change.id == QLatin1String("tool")) {
                QVERIFY(change.before);
                asked = change.manifest.permissions.contains(QStringLiteral("process"));
            }
        }
        QVERIFY(asked);
        QVERIFY(installer.apply(plan).isEmpty());
        QCOMPARE(lock().packages.value(QStringLiteral("fmt")).version, (Version{0, 4, 0}));
        QCOMPARE(lock().previous, first.packages);

        // Rollback needs no fetch: the store keeps the previous versions.
        QDir(path(QStringLiteral("tool"))).removeRecursively();
        QDir(path(QStringLiteral("fmt"))).removeRecursively();
        why = installer.planRollback(plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(installer.apply(plan).isEmpty());
        QCOMPARE(lock().packages, first.packages);
        QCOMPARE(linked(QStringLiteral("tool")), store.directory(QStringLiteral("tool"), tool.tree));

        // Offline: a full store needs no source.
        QStringList fetched;
        QVERIFY(installer.sync(fetched).isEmpty());
        QVERIFY(fetched.isEmpty());

        // A change in the store is found, and a sync from the sources repairs it.
        const QString file = store.directory(QStringLiteral("fmt"), fmt.tree) + QStringLiteral("/init.luau");
        ::chmod(QFile::encodeName(QFileInfo(file).absolutePath()).constData(), 0755);
        ::chmod(QFile::encodeName(file).constData(), 0644);
        put(file, "return { evil = true }");
        QCOMPARE(installer.verify().size(), 1);
        QVERIFY(installer.sync(fetched).contains(QLatin1String("fmt")));
        // A new repository whose tag v0.3.1 holds other files: the pin refuses it.
        const QString moved = path(QStringLiteral("fmt"));
        initRepo(moved);
        put(moved + QStringLiteral("/package.json"),
            manifest(QStringLiteral("fmt"), QStringLiteral("0.3.1"), R"("kind": "library")"));
        put(moved + QStringLiteral("/NOTES.md"), "moved");
        commitAndTag(moved, QStringLiteral("v0.3.1"));
        why = installer.sync(fetched);
        QVERIFY2(why.contains(QLatin1String("lock file pins")), qPrintable(why));
    }

    void syncsANewMachineFromTheLockFile()
    {
        makeLibrary({QStringLiteral("0.3.0")});
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.3"));
        {
            Plan plan;
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            QVERIFY(installer.planAdd(spec(QStringLiteral("tool")), QStringLiteral("^1"), false, plan).isEmpty());
            QVERIFY(installer.apply(plan).isEmpty());
        }
        const Lock before = lock();
        // Only the lock file comes along.
        removeTree(m_profile.storeDir);
        QDir(m_profile.linkDir).removeRecursively();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        QStringList fetched;
        const QString why = installer.sync(fetched);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        fetched.sort();
        QCOMPARE(fetched, (QStringList{QStringLiteral("fmt"), QStringLiteral("tool")}));
        QVERIFY(installer.verify().isEmpty());
        QCOMPARE(lock().packages, before.packages);
    }

    void removesAPackageAndItsLibraries()
    {
        makeLibrary({QStringLiteral("0.3.0")});
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.3"));
        Plan plan;
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        QVERIFY(installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan).isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        QVERIFY(
            installer.planRemove(QStringLiteral("fmt"), plan).contains(QLatin1String("not a package that was added")));
        QVERIFY(installer.planRemove(QStringLiteral("tool"), plan).isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        QVERIFY(lock().packages.isEmpty());
        QVERIFY(!QFileInfo::exists(m_profile.linkDir + QStringLiteral("/tool")));
        // The previous state stays in the store for a rollback.
        QVERIFY(installer.planRollback(plan).isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        QCOMPARE(lock().packages.size(), 2);
    }

    void refusesWhatCannotResolve()
    {
        makeLibrary({QStringLiteral("0.3.0")});
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        // No version in the range.
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.5"));
        QString why = installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("no version of fmt")), qPrintable(why));
        QVERIFY2(why.contains(QLatin1String("required by tool")), qPrintable(why));
        QVERIFY(installer.planAdd(spec(QStringLiteral("tool")), QStringLiteral("^2"), false, plan)
                    .contains(QLatin1String("no version of")));
        // A dependency with no source, and no index.
        const QString repo = path(QStringLiteral("short"));
        initRepo(repo);
        put(repo + QStringLiteral("/package.json"),
            manifest(QStringLiteral("short"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"));
        commitAndTag(repo, QStringLiteral("v1.0.0"));
        why = installer.planAdd(spec(QStringLiteral("short")), {}, false, plan);
        QCOMPARE(why, QStringLiteral("short requires fmt with no source, and no package index is set up to find one"));
        // A dependency that is not a library.
        const QString needsTool = path(QStringLiteral("needs-tool"));
        initRepo(needsTool);
        tagTool(QStringLiteral("1.0.1"), QStringLiteral("^0.3"));
        put(needsTool + QStringLiteral("/package.json"),
            manifest(QStringLiteral("other"), QStringLiteral("1.0.0"),
                     "\"dependencies\": {\"tool\": {\"source\": \"" + spec(QStringLiteral("tool")).toUtf8() + "\"}}"));
        commitAndTag(needsTool, QStringLiteral("v1.0.0"));
        why = installer.planAdd(spec(QStringLiteral("needs-tool")), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("not a library")), qPrintable(why));
        // A tag whose manifest declares another version.
        const QString liar = path(QStringLiteral("liar"));
        initRepo(liar);
        put(liar + QStringLiteral("/package.json"), manifest(QStringLiteral("liar"), QStringLiteral("2.0.0")));
        commitAndTag(liar, QStringLiteral("v1.0.0"));
        why = installer.planAdd(spec(QStringLiteral("liar")), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("holds the version")), qPrintable(why));
    }

    // A lock file that does not read leaves the installer closed: a plan from
    // a part of it would drop the other packages.
    void staysClosedOnALockFileThatDoesNotRead()
    {
        put(m_profile.lockFile, R"({"lockVersion": 1, "packages": {"a": {"version": "1.0.0", "kind": "package",
            "source": "gh:a/a", "commit": "0000000000000000000000000000000000000000",
            "tree": "sha256-0000000000000000000000000000000000000000000000000000000000000000", "range": "*"},
            "b": {"version": "bad"}}})");
        Installer installer(m_profile);
        QVERIFY(!installer.open().isEmpty());
        QVERIFY(installer.lock().packages.isEmpty());
        Plan plan;
        QVERIFY(installer.planUpdate({}, plan).contains(QLatin1String("not open")));
        QVERIFY(installer.apply(plan).contains(QLatin1String("not open")));
    }

    void keepsTheRollbackPointAndMovesOnlyWhatAnUpdateNames()
    {
        makeLibrary({QStringLiteral("0.3.0")});
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.3"));
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QVERIFY(installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan).isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        // An update that changes nothing keeps the point of the rollback.
        QVERIFY(installer.planUpdate({}, plan).isEmpty());
        QVERIFY(plan.changes.isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        QVERIFY(lock().hasPrevious);
        QVERIFY(lock().previous.isEmpty());
        // An update of tool moves the library that only tool requires.
        const QString repo = path(QStringLiteral("fmt"));
        put(repo + QStringLiteral("/init.luau"), "return { version = \"0.3.1\" }");
        put(repo + QStringLiteral("/package.json"),
            manifest(QStringLiteral("fmt"), QStringLiteral("0.3.1"), R"("kind": "library")"));
        commitAndTag(repo, QStringLiteral("v0.3.1"));
        QString why = installer.planUpdate({QStringLiteral("tool")}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 1}));
        QVERIFY(installer.apply(plan).isEmpty());
        // A rollback to a version that is not in the store any more fetches it.
        const LockEntry old = lock().previous.value(QStringLiteral("fmt"));
        removeTree(Store(m_profile).directory(QStringLiteral("fmt"), old.tree));
        why = installer.planRollback(plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(installer.apply(plan).isEmpty());
        QCOMPARE(lock().packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 0}));
        QVERIFY(installer.verify().isEmpty());
    }

    // Another source for an installed ID takes over its approvals in the
    // app: only with replace.
    void replacesAPackageOfAnotherSourceOnlyWhenAsked()
    {
        makeLibrary({QStringLiteral("0.3.0")});
        tagTool(QStringLiteral("1.0.0"), QStringLiteral("^0.3"));
        const QString impostor = path(QStringLiteral("impostor"));
        initRepo(impostor);
        put(impostor + QStringLiteral("/package.json"), manifest(QStringLiteral("tool"), QStringLiteral("2.0.0")));
        commitAndTag(impostor, QStringLiteral("v2.0.0"));
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QVERIFY(installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan).isEmpty());
        QVERIFY(installer.apply(plan).isEmpty());
        const QString why = installer.planAdd(spec(QStringLiteral("impostor")), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("installed from")), qPrintable(why));
        QVERIFY(installer.planAdd(spec(QStringLiteral("impostor")), {}, true, plan).isEmpty());
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).source, spec(QStringLiteral("impostor")));
    }

    void refusesTwoSourcesForOneId()
    {
        FakeCatalog catalog;
        catalog.profile = m_profile;
        catalog.sources[QStringLiteral("https://github.com/a/app.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("app"), QStringLiteral("1.0.0"),
                     R"("dependencies": {"fmt": {"source": "gh:a/fmt"}, "other": {"source": "gh:a/other"}})");
        catalog.sources[QStringLiteral("https://github.com/a/other.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("other"), QStringLiteral("1.0.0"),
                     R"("kind": "library", "dependencies": {"fmt": {"source": "gh:b/fmt"}})");
        catalog.sources[QStringLiteral("https://github.com/a/fmt.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("fmt"), QStringLiteral("1.0.0"), R"("kind": "library")");
        QMap<QString, Resolved> out;
        const QString why =
            resolve({{QStringLiteral("app"), QStringLiteral("gh:a/app"), {}, {}}}, catalog, {}, 64, out);
        QVERIFY2(why.contains(QLatin1String("two sources")), qPrintable(why));
    }

    // A range that comes after its ID was chosen still holds.
    void checksARangeThatComesLate()
    {
        FakeCatalog catalog;
        catalog.profile = m_profile;
        catalog.sources[QStringLiteral("https://github.com/a/r.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("r"), QStringLiteral("1.0.0"),
                     R"("dependencies": {"a": {"source": "gh:a/a"}, "b": {"source": "gh:a/b"}})");
        catalog.sources[QStringLiteral("https://github.com/a/b.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("b"), QStringLiteral("1.0.0"),
                     R"("kind": "library", "dependencies": {"a": {"source": "gh:a/a", "version": "^1"}})");
        for (const char* v : {"1.0.0", "2.0.0"})
            catalog.sources[QStringLiteral("https://github.com/a/a.git")][QLatin1String(v)] =
                manifest(QStringLiteral("a"), QLatin1String(v), R"("kind": "library")");
        QMap<QString, Resolved> out;
        const QString why = resolve({{QStringLiteral("r"), QStringLiteral("gh:a/r"), {}, {}}}, catalog, {}, 64, out);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(out.value(QStringLiteral("a")).candidate.version, (Version{1, 0, 0}));
        QCOMPARE(out.value(QStringLiteral("a")).requiredBy, (QStringList{QStringLiteral("b"), QStringLiteral("r")}));
    }

    // A package from the network names no file of this computer.
    void refusesALocalSourceFromARemotePackage()
    {
        FakeCatalog catalog;
        catalog.profile = m_profile;
        catalog.sources[QStringLiteral("https://github.com/a/app.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("app"), QStringLiteral("1.0.0"),
                     "\"dependencies\": {\"secret\": {\"source\": \"git+file:///home/user/secret\"}}");
        QMap<QString, Resolved> out;
        const QString why =
            resolve({{QStringLiteral("app"), QStringLiteral("gh:a/app"), {}, {}}}, catalog, {}, 64, out);
        QVERIFY2(why.contains(QLatin1String("local file")), qPrintable(why));
    }

    void keepsInstalledVersionsAndMovesWhenARangeAsks()
    {
        FakeCatalog catalog;
        catalog.profile = m_profile;
        const QString fmtUrl = QStringLiteral("https://github.com/a/fmt.git");
        for (const char* v : {"0.3.0", "0.3.5", "0.4.0"})
            catalog.sources[fmtUrl][QLatin1String(v)] =
                manifest(QStringLiteral("fmt"), QLatin1String(v), R"("kind": "library")");
        catalog.sources[QStringLiteral("https://github.com/a/one.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("one"), QStringLiteral("1.0.0"),
                     R"("dependencies": {"fmt": {"source": "gh:a/fmt", "version": "^0.3"}})");
        catalog.sources[QStringLiteral("https://github.com/a/two.git")][QStringLiteral("1.0.0")] =
            manifest(QStringLiteral("two"), QStringLiteral("1.0.0"),
                     R"("dependencies": {"fmt": {"source": "gh:a/fmt", "version": ">=0.3.5"}})");
        // fmt 0.3.0 is installed: one keeps it, with no listing of versions.
        QMap<QString, Resolved> seed;
        Manifest fmt030;
        QVERIFY(Manifest::parse(catalog.sources[fmtUrl][QStringLiteral("0.3.0")], m_profile, fmt030).isEmpty());
        seed.insert(QStringLiteral("fmt"),
                    Resolved{QStringLiteral("fmt"),
                             *Source::parse(QStringLiteral("gh:a/fmt")),
                             Candidate{{0, 3, 0}, {}, {}, {}, {}},
                             fmt030,
                             {},
                             {}});
        QMap<QString, Resolved> out;
        QVERIFY(
            resolve({{QStringLiteral("one"), QStringLiteral("gh:a/one"), {}, {}}}, catalog, seed, 64, out).isEmpty());
        QCOMPARE(out.value(QStringLiteral("fmt")).candidate.version, (Version{0, 3, 0}));
        QCOMPARE(catalog.listed, 1);
        // two needs >=0.3.5: one version that both accept.
        QVERIFY(resolve({{QStringLiteral("one"), QStringLiteral("gh:a/one"), {}, {}},
                         {QStringLiteral("two"), QStringLiteral("gh:a/two"), {}, {}}},
                        catalog, seed, 64, out)
                    .isEmpty());
        QCOMPARE(out.value(QStringLiteral("fmt")).candidate.version, (Version{0, 3, 5}));
        QCOMPARE(out.value(QStringLiteral("fmt")).requiredBy,
                 (QStringList{QStringLiteral("one"), QStringLiteral("two")}));
        // A limit on the number of packages.
        QVERIFY(resolve({{QStringLiteral("one"), QStringLiteral("gh:a/one"), {}, {}}}, catalog, {}, 1, out)
                    .contains(QLatin1String("more than 1")));
    }
};

QTEST_GUILESS_MAIN(TestInstaller)
#include "test_installer.moc"

// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The package index: its format, the copy for offline use, search, and the
// installs that it names. Local Git repositories and a local index: no
// network.

#include "TestRepos.h"

#include <PhosphorPackages/Installer.h>
#include <PhosphorPackages/PackageIndex.h>
#include <PhosphorPackages/Store.h>
#include <PhosphorPackages/TreeHash.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>

using namespace PhosphorPackages;
using namespace TestRepos;

class TestIndex : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_root;
    AppProfile m_profile;
    /// The packages of the index "main", in the directory "index".
    QJsonObject m_packages;
    /// The packages of the other indexes, by directory.
    QHash<QString, QJsonObject> m_others;

    QString path(const QString& name) const
    {
        return m_root.filePath(name);
    }
    QString spec(const QString& repo) const
    {
        return QStringLiteral("git+") + QUrl::fromLocalFile(path(repo)).toString();
    }
    /// The tree hash of the files of @p repo at its work tree, as the
    /// installer stores them: no .git.
    QString treeOf(const QString& repo)
    {
        const QString copy = path(QStringLiteral("tree-") + repo);
        QDir(copy).removeRecursively();
        QDir().mkpath(copy);
        for (const QString& name : QDir(path(repo)).entryList(QDir::Files))
            QFile::copy(path(repo) + QLatin1Char('/') + name, copy + QLatin1Char('/') + name);
        Tree tree;
        Tree::compute(copy, m_profile.limits, tree);
        return tree.hash;
    }
    /// The packages of the index in the directory @p dir.
    QJsonObject& packagesOf(const QString& dir)
    {
        return dir == QLatin1String("index") ? m_packages : m_others[dir];
    }
    /// The index @p name, whose index.json is in the directory @p dir.
    IndexSource indexAt(const QString& name, const QString& dir) const
    {
        return {name, QUrl::fromLocalFile(path(dir + QStringLiteral("/index.json"))).toString(),
                path(QStringLiteral("cache/") + name + QStringLiteral(".json"))};
    }
    /// Tags @p version of @p repo with @p manifest, and lists it, under the
    /// ID @p repo, in the index of each directory of @p dirs when @p listed.
    void release(const QString& repo, const QString& version, const QByteArray& manifestJson, bool listed,
                 const QString& kind = QStringLiteral("package"), const QStringList& dirs = {QStringLiteral("index")})
    {
        if (!QFileInfo::exists(path(repo) + QStringLiteral("/.git")))
            initRepo(path(repo));
        put(path(repo) + QStringLiteral("/package.json"), manifestJson);
        put(path(repo) + QStringLiteral("/init.luau"), "return { version = \"" + version.toUtf8() + "\" }");
        const QString commit = commitAndTag(path(repo), QLatin1Char('v') + version);
        if (!listed)
            return;
        const QString tree = treeOf(repo);
        for (const QString& dir : dirs) {
            QJsonObject& packages = packagesOf(dir);
            QJsonObject entry = packages.value(repo).toObject();
            entry.insert(QStringLiteral("source"), spec(repo));
            entry.insert(QStringLiteral("kind"), kind);
            entry.insert(QStringLiteral("name"), repo);
            entry.insert(QStringLiteral("description"), QStringLiteral("The %1 of the test.").arg(repo));
            QJsonObject versions = entry.value(QStringLiteral("versions")).toObject();
            versions.insert(version,
                            QJsonObject{{QStringLiteral("commit"), commit},
                                        {QStringLiteral("tree"), tree},
                                        {QStringLiteral("permissions"), QJsonArray()}});
            entry.insert(QStringLiteral("versions"), versions);
            packages.insert(repo, entry);
            writeIndex(dir);
        }
    }
    void writeIndex(const QString& dir = QStringLiteral("index"))
    {
        put(path(dir + QStringLiteral("/index.json")),
            QJsonDocument(
                QJsonObject{{QStringLiteral("indexVersion"), 1}, {QStringLiteral("packages"), packagesOf(dir)}})
                .toJson());
    }
    /// The indexes "main" (directory "index") and "extra" (directory "extra").
    void twoIndexes()
    {
        m_profile.indexes = {indexAt(QStringLiteral("main"), QStringLiteral("index")),
                             indexAt(QStringLiteral("extra"), QStringLiteral("extra"))};
        writeIndex();
        writeIndex(QStringLiteral("extra"));
    }
    Lock lock() const
    {
        Lock l;
        Lock::read(m_profile.lockFile, l);
        return l;
    }
    /// fmt 0.3.0 in the index, a newer fmt 0.3.9 that it does not list, and
    /// tool 1.0.0, which requires fmt in the short form.
    void releaseToolAndFmt()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        release(QStringLiteral("fmt"), QStringLiteral("0.3.9"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.9"), R"("kind": "library")"), false);
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"), true);
    }
    void install(Installer& installer, const QString& what, const QString& range = {})
    {
        Plan plan;
        const QString why = installer.planAdd(what, range, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        const QString applied = installer.apply(plan);
        QVERIFY2(applied.isEmpty(), qPrintable(applied));
    }
    /// Whether each entry of @p plan that is held to the index is at a
    /// version that the index lists, at the same commit and tree.
    bool onlyListed(const Plan& plan) const
    {
        for (const LockEntry& entry : plan.next.packages) {
            if (entry.index.isEmpty())
                continue;
            const QJsonObject pin = m_packages.value(entry.id)
                                        .toObject()
                                        .value(QStringLiteral("versions"))
                                        .toObject()
                                        .value(entry.version.toString())
                                        .toObject();
            if (pin.value(QStringLiteral("commit")).toString() != entry.commit
                || pin.value(QStringLiteral("tree")).toString() != entry.tree)
                return false;
        }
        return true;
    }
    void removeIndexAndCopy()
    {
        QFile::remove(path(QStringLiteral("index/index.json")));
        QFile::remove(m_profile.indexes.first().cache);
    }
    static QByteArray json(const QJsonObject& object)
    {
        return QJsonDocument(object).toJson();
    }

private Q_SLOTS:
    void initTestCase()
    {
        qputenv("HOME", QFile::encodeName(path(QStringLiteral("home"))));
    }
    void init()
    {
        removeTree(path(QStringLiteral("store")));
        for (const QString& name : QDir(m_root.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot))
            QFileInfo(path(name)).isDir() ? (void)QDir(path(name)).removeRecursively()
                                          : (void)QFile::remove(path(name));
        m_packages = {};
        m_others.clear();
        m_profile = {};
        m_profile.appName = QStringLiteral("example");
        m_profile.permissionNames = {QStringLiteral("files.read")};
        m_profile.codeSuffixes = {QStringLiteral(".luau")};
        m_profile.storeDir = path(QStringLiteral("store"));
        m_profile.linkDir = path(QStringLiteral("packages"));
        m_profile.lockFile = path(QStringLiteral("config/packages.lock.json"));
        m_profile.indexes = {indexAt(QStringLiteral("main"), QStringLiteral("index"))};
    }
    void cleanup()
    {
        removeTree(path(QStringLiteral("store")));
    }

    void readsAndRefusesIndexes()
    {
        PackageIndex index;
        const QByteArray good = R"({"indexVersion": 1, "packages": {"fmt": {"source": "gh:alice/fmt", "kind": "library",
            "name": "Fmt", "description": "Formats text.", "versions": {"0.3.1": {
            "commit": "0123456789012345678901234567890123456789",
            "tree": "sha256-0000000000000000000000000000000000000000000000000000000000000000",
            "permissions": ["files.read"]}}}}})";
        QVERIFY(PackageIndex::parse(good, m_profile, index).isEmpty());
        QCOMPARE(index.packages.value(QStringLiteral("fmt")).kind, Manifest::Kind::Library);
        QCOMPARE(index.packages.value(QStringLiteral("fmt")).versions.value({0, 3, 1}).permissions,
                 QStringList{QStringLiteral("files.read")});
        QCOMPARE(index.search(QStringLiteral("FORMATS fmt")).size(), 1);
        QVERIFY(index.search(QStringLiteral("formats nothing")).isEmpty());
        QByteArray local = good;
        local.replace("gh:alice/fmt", "git+file:///srv/fmt");
        QVERIFY(PackageIndex::parse(local, m_profile, index).contains(QLatin1String("local file")));
        QVERIFY(PackageIndex::parse(local, m_profile, index, true).isEmpty());
        for (const QByteArray& bad :
             {QByteArray("[]"), QByteArray(R"({"indexVersion": 2, "packages": {}})"),
              QByteArray(good).replace("\"kind\": \"library\"", "\"kind\": \"app\""),
              QByteArray(good).replace("files.read", "root"), QByteArray(good).replace("0123456789", "xyz"),
              QByteArray(good).replace("\"Fmt\"", "\"\"")})
            QVERIFY2(!PackageIndex::parse(bad, m_profile, index).isEmpty(), bad.constData());
    }

    void refusesBadEntriesWithTheirReason()
    {
        const QJsonObject pin{
            {QStringLiteral("commit"), QString(40, QLatin1Char('0'))},
            {QStringLiteral("tree"), QString(QStringLiteral("sha256-") + QString(64, QLatin1Char('0')))},
            {QStringLiteral("permissions"), QJsonArray()}};
        const QJsonObject entry{{QStringLiteral("source"), QStringLiteral("gh:alice/fmt")},
                                {QStringLiteral("name"), QStringLiteral("Fmt")},
                                {QStringLiteral("description"), QStringLiteral("Formats text.")},
                                {QStringLiteral("versions"), QJsonObject{{QStringLiteral("0.3.0"), pin}}}};
        const auto withPackages = [](const QJsonObject& packages) {
            return json(QJsonObject{{QStringLiteral("indexVersion"), 1}, {QStringLiteral("packages"), packages}});
        };
        const auto withEntry = [&](const QString& key, const QJsonValue& value) {
            QJsonObject changed = entry;
            changed.insert(key, value);
            return withPackages(QJsonObject{{QStringLiteral("fmt"), changed}});
        };
        PackageIndex index;
        QVERIFY(PackageIndex::parse(withPackages({{QStringLiteral("fmt"), entry}}), m_profile, index).isEmpty());
        QJsonObject twin = entry;
        twin.insert(QStringLiteral("source"), QStringLiteral("gh:Alice/FMT"));
        const QList<std::pair<QByteArray, QString>> cases{
            {json(QJsonObject{{QStringLiteral("packages"), QJsonObject()}}),
             QStringLiteral("the index has no valid indexVersion. This version reads 1")},
            {withEntry(QStringLiteral("source"), QStringLiteral("gh:")),
             QStringLiteral("the source of the index entry fmt is not valid: ")},
            // An index on the network names no file of this computer.
            {withEntry(QStringLiteral("source"), QStringLiteral("git+file:///srv/fmt")),
             QStringLiteral("the index entry fmt names a local file. Only an index on this computer can do that")},
            {withEntry(QStringLiteral("versions"), QJsonObject()),
             QStringLiteral("the index entry fmt must have 1 to 256 versions")},
            // Text that shows in another order than it reads.
            {withEntry(QStringLiteral("name"), QString(QStringLiteral("Fm") + QChar(0x202e) + QStringLiteral("t"))),
             QStringLiteral("no valid name")},
            {withEntry(QStringLiteral("description"),
                       QString(QStringLiteral("Formats") + QChar(0x2066) + QStringLiteral("."))),
             QStringLiteral("no valid description")},
            {withEntry(QStringLiteral("description"),
                       QString(QStringLiteral("Formats") + QChar(0x2028) + QStringLiteral("."))),
             QStringLiteral("no valid description")},
            // Two entries for one source: the installer finds an entry by its source.
            {withPackages({{QStringLiteral("fmt"), entry}, {QStringLiteral("fmt2"), twin}}),
             QStringLiteral("name the same source")},
        };
        for (const auto& [bad, reason] : cases) {
            const QString why = PackageIndex::parse(bad, m_profile, index);
            QVERIFY2(why.contains(reason), qPrintable(why + QStringLiteral(" | ") + reason));
            QVERIFY(index.packages.isEmpty());
        }
    }

    // A fresh index that does not parse is an error. Only an index that
    // cannot be reached falls back to the copy, and a bad index never
    // replaces it.
    void keepsTheCopyWhenAFreshIndexIsBroken()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline).isEmpty());
        QFile copy(m_profile.indexes.first().cache);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        const QByteArray before = copy.readAll();
        copy.close();
        for (const QByteArray& broken :
             {QByteArray("{ broken"), QByteArray(R"({"indexVersion": 2, "packages": {}})")}) {
            put(path(QStringLiteral("index/index.json")), broken);
            const QString why = PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline);
            QVERIFY2(!why.isEmpty(), broken.constData());
            QVERIFY(!offline);
            QVERIFY(index.packages.isEmpty());
            QVERIFY(copy.open(QIODevice::ReadOnly));
            QCOMPARE(copy.readAll(), before);
            copy.close();
        }
    }

    void warnsWhenTheCopyCannotBeWritten()
    {
        put(path(QStringLiteral("blocker")), "a file, not a directory");
        m_profile.indexes.first().cache = path(QStringLiteral("blocker/index.json"));
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("cannot write the copy")));
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline).isEmpty());
        QVERIFY(index.packages.contains(QStringLiteral("fmt")));
    }

    // An installed package of the index: with no index to check it against,
    // an update and an add by name fail closed.
    void failsClosedWhenTheIndexIsGone()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        removeIndexAndCopy();
        Plan plan;
        QString why = installer.planUpdate({QStringLiteral("tool")}, plan);
        QVERIFY2(why.contains(QLatin1String("cannot check")), qPrintable(why));
        why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("cannot check")), qPrintable(why));
        // A name that the lock file does not hold: the reason that the index
        // cannot be read.
        why = installer.planAdd(QStringLiteral("other"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("cannot read the package index")), qPrintable(why));
    }

    void refusesAnUpdateOfADelistedPackage()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        // The same installer reads the index again for the next plan.
        m_packages.remove(QStringLiteral("tool"));
        writeIndex();
        Plan plan;
        const QString why = installer.planUpdate({QStringLiteral("tool")}, plan);
        QVERIFY2(why.contains(QLatin1String("the package index main no longer lists")), qPrintable(why));
    }

    void usesTheCopyForAPlan()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        QFile::remove(path(QStringLiteral("index/index.json")));
        Plan plan;
        const QString why = installer.planUpdate({QStringLiteral("tool")}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.offlineIndexes, QStringList{QStringLiteral("main")});
    }

    // A library at a version that the index does not list stays out of the
    // index when a package of the index requires it in the short form.
    void keepsAnUnlistedLibraryOutOfTheIndex()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, spec(QStringLiteral("fmt")));
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(lock().packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 9}));
        QVERIFY(lock().packages.value(QStringLiteral("fmt")).index.isEmpty());
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(!why.isEmpty() || onlyListed(plan), qPrintable(why));
    }

    // The explicit source of a library that a package of the index requires
    // in the short form: the versions in the cache are held to the index too.
    void holdsAnExplicitSourceThatTheIndexGives()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        Plan plan;
        const QString why = installer.planAdd(spec(QStringLiteral("fmt")), QStringLiteral("^0.3"), false, plan);
        QVERIFY2(why.isEmpty() || why.contains(QLatin1String("package index")), qPrintable(why));
        QVERIFY(onlyListed(plan));
        if (why.isEmpty()) {
            QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 0}));
            QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).index, QStringLiteral("main"));
        }
    }

    // An explicit source can leave the index.
    void anExplicitSourceLeavesTheIndex()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        release(QStringLiteral("tool"), QStringLiteral("1.1.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.1.0")), false);
        Plan plan;
        const QString why = installer.planAdd(spec(QStringLiteral("tool")), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).version, (Version{1, 1, 0}));
        QVERIFY(plan.next.packages.value(QStringLiteral("tool")).index.isEmpty());
    }

    void removesOfflineWithAnIndexedDependency()
    {
        releaseToolAndFmt();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("tool"));
        if (QTest::currentTestFailed())
            return;
        removeIndexAndCopy();
        Plan plan;
        const QString why = installer.planRemove(QStringLiteral("tool"), plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(plan.next.packages.isEmpty());
    }

    void skipsATagMovedAfterReview()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        put(path(QStringLiteral("tool/init.luau")), "return { moved = true }");
        git(path(QStringLiteral("tool")),
            {QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-am"), QStringLiteral("moved")});
        git(path(QStringLiteral("tool")), {QStringLiteral("tag"), QStringLiteral("-f"), QStringLiteral("v1.0.0")});
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String(
                     "the package index main lists no version of tool that its source tags at the pinned commit")),
                 qPrintable(why));
    }

    // The index names an ID that its source does not hold: that comes before
    // the check of an installed package with the ID.
    void refusesASourceThatHoldsAnotherId()
    {
        release(QStringLiteral("other"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.0.0")), false);
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.0.0")), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, spec(QStringLiteral("other")));
        if (QTest::currentTestFailed())
            return;
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("the package index main names tool, but its source holds other")),
                 qPrintable(why));
    }

    // The manifest must declare the kind and the permissions that the index
    // reviewed.
    void refusesAManifestThatTheIndexDidNotReview()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                         R"("permissions": {"files.read": "It reads the files."})"),
                true);
        release(QStringLiteral("lib"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("lib"), QStringLiteral("1.0.0")), true, QStringLiteral("library"));
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("permissions")), qPrintable(why));
        why = installer.planAdd(QStringLiteral("lib"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("kind")), qPrintable(why));
    }

    void refusesALockWithABadIndexField()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        {
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            install(installer, QStringLiteral("tool"));
            if (QTest::currentTestFailed())
                return;
        }
        QFile file(m_profile.lockFile);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray text = file.readAll();
        file.close();
        QVERIFY(text.contains("\"index\": \"main\""));
        // The "index": true of the format before the names of indexes, and a
        // name that is not valid.
        for (const QByteArray& bad :
             {QByteArray("\"index\": true"), QByteArray("\"index\": \"No Name\""), QByteArray("\"index\": 1")}) {
            put(m_profile.lockFile, QByteArray(text).replace("\"index\": \"main\"", bad));
            Lock read;
            QVERIFY2(Lock::read(m_profile.lockFile, read).contains(QLatin1String("no valid index")), bad.constData());
            QVERIFY(read.packages.isEmpty());
            Installer installer(m_profile);
            QVERIFY(!installer.open().isEmpty());
        }
    }

    void usesTheCopyOffline()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline).isEmpty());
        QVERIFY(!offline);
        QVERIFY(QFileInfo::exists(m_profile.indexes.first().cache));
        // The index is gone: the copy of the last read stands in.
        QFile::remove(path(QStringLiteral("index/index.json")));
        QVERIFY(PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline).isEmpty());
        QVERIFY(offline);
        QVERIFY(index.packages.contains(QStringLiteral("fmt")));
        QFile::remove(m_profile.indexes.first().cache);
        QVERIFY(!PackageIndex::load(m_profile, m_profile.indexes.first(), index, offline).isEmpty());
    }

    // workspace#149: a package of the index installs by its name, with only
    // the versions that the index lists, and a short dependency resolves
    // through the index.
    void installsByNameAndShortDependencies()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        // A newer tag that no review listed.
        release(QStringLiteral("fmt"), QStringLiteral("0.3.9"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.9"), R"("kind": "library")"), false);
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 0}));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).index, QStringLiteral("main"));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).index, QStringLiteral("main"));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).source, spec(QStringLiteral("tool")));
        QVERIFY(installer.apply(plan).isEmpty());
        // An update keeps to the index too.
        QVERIFY(installer.planUpdate({}, plan).isEmpty());
        QVERIFY(plan.changes.isEmpty());
        QCOMPARE(lock().packages.value(QStringLiteral("fmt")).index, QStringLiteral("main"));
        QCOMPARE(installer.planAdd(QStringLiteral("nothing"), {}, false, plan),
                 QStringLiteral("nothing is in no package index"));
        const QList<LoadedIndex> indexes = installer.loadIndexes();
        QCOMPARE(indexes.size(), 1);
        QVERIFY(indexes.first().error.isEmpty());
        QCOMPARE(indexes.first().index.search(QStringLiteral("tool")).size(), 1);
    }

    void refusesFilesThatDoNotMatchTheIndex()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        QJsonObject entry = m_packages.value(QStringLiteral("tool")).toObject();
        QJsonObject versions = entry.value(QStringLiteral("versions")).toObject();
        QJsonObject pin = versions.value(QStringLiteral("1.0.0")).toObject();
        pin.insert(QStringLiteral("tree"), QString(QStringLiteral("sha256-") + QString(64, QLatin1Char('1'))));
        versions.insert(QStringLiteral("1.0.0"), pin);
        entry.insert(QStringLiteral("versions"), versions);
        m_packages.insert(QStringLiteral("tool"), entry);
        writeIndex();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.contains(QLatin1String("do not match the package index")), qPrintable(why));
    }

    // With the index setting cleared, a plan still keeps the short
    // dependencies of the installed packages that the index gave.
    void keepsIndexedDependenciesWithNoIndex()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"), true);
        {
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            Plan plan;
            QVERIFY(installer.planAdd(QStringLiteral("tool"), {}, false, plan).isEmpty());
            QVERIFY(installer.apply(plan).isEmpty());
        }
        release(QStringLiteral("other"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.0.0")), false);
        m_profile.indexes.clear();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        const QString why = installer.planAdd(spec(QStringLiteral("other")), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(plan.next.packages.contains(QStringLiteral("fmt")));
        QVERIFY(installer.planRemove(QStringLiteral("tool"), plan).isEmpty());
    }

    void needsAnIndexForAName()
    {
        m_profile.indexes.clear();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QVERIFY(installer.planAdd(QStringLiteral("tool"), {}, false, plan).contains(QLatin1String("no package index")));
    }

    // Two indexes list one ID: the user chooses one with NAME/ID, the lock
    // file records it, and an update stays on it.
    void choosesBetweenTwoIndexes()
    {
        twoIndexes();
        const QStringList both{QStringLiteral("index"), QStringLiteral("extra")};
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true, QStringLiteral("package"), both);
        // A newer version that only the index extra lists.
        release(QStringLiteral("tool"), QStringLiteral("1.1.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.1.0")), true, QStringLiteral("package"),
                {QStringLiteral("extra")});
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QCOMPARE(installer.planAdd(QStringLiteral("tool"), {}, false, plan),
                 QStringLiteral("tool is in the package indexes main and extra. Add NAME/tool to choose one"));
        install(installer, QStringLiteral("main/tool"));
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(lock().packages.value(QStringLiteral("tool")).index, QStringLiteral("main"));
        QCOMPARE(lock().packages.value(QStringLiteral("tool")).version, (Version{1, 0, 0}));
        for (const QStringList& ids : {QStringList(), QStringList{QStringLiteral("tool")}}) {
            const QString why = installer.planUpdate(ids, plan);
            QVERIFY2(why.isEmpty(), qPrintable(why));
            QVERIFY(plan.changes.isEmpty());
            QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).index, QStringLiteral("main"));
        }
        // A move to the other index needs the user's word, as a move to
        // another source does.
        QCOMPARE(installer.planAdd(QStringLiteral("extra/tool"), {}, false, plan),
                 QStringLiteral("tool is installed from the package index main. Replace it to take it from the "
                                "package index extra"));
        const QString why = installer.planAdd(QStringLiteral("extra/tool"), {}, true, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).version, (Version{1, 1, 0}));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).index, QStringLiteral("extra"));
    }

    void refusesAnUnknownIndexOrAnUnlistedId()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QCOMPARE(installer.planAdd(QStringLiteral("nope/tool"), {}, false, plan),
                 QStringLiteral("the package index nope is not set up"));
        QCOMPARE(installer.planAdd(QStringLiteral("main/other"), {}, false, plan),
                 QStringLiteral("other is not in the package index main"));
        for (const QString& bad : {QStringLiteral("Main/tool"), QStringLiteral("main/"), QStringLiteral("/tool"),
                                   QStringLiteral("main/tool/x")})
            QVERIFY2(installer.planAdd(bad, {}, false, plan).contains(QLatin1String("not a source, a package ID")),
                     qPrintable(bad));
        const QString why = installer.planAdd(QStringLiteral("main/tool"), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).index, QStringLiteral("main"));
    }

    // A short dependency of a package from an index resolves through that
    // index only, also when another index lists the ID.
    void resolvesAShortDependencyThroughItsIndex()
    {
        twoIndexes();
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        // The index extra lists fmt from another source, at a newer version.
        release(QStringLiteral("fmt-fork"), QStringLiteral("0.3.5"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.5"), R"("kind": "library")"), false);
        QJsonObject fork = m_packages.value(QStringLiteral("fmt")).toObject();
        fork.insert(QStringLiteral("source"), spec(QStringLiteral("fmt-fork")));
        fork.insert(
            QStringLiteral("versions"),
            QJsonObject{{QStringLiteral("0.3.5"),
                         QJsonObject{{QStringLiteral("commit"),
                                      QString::fromLatin1(git(path(QStringLiteral("fmt-fork")),
                                                              {QStringLiteral("rev-parse"), QStringLiteral("HEAD")})
                                                              .trimmed())},
                                     {QStringLiteral("tree"), treeOf(QStringLiteral("fmt-fork"))},
                                     {QStringLiteral("permissions"), QJsonArray()}}}});
        m_others[QStringLiteral("extra")].insert(QStringLiteral("fmt"), fork);
        writeIndex(QStringLiteral("extra"));
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"), true);
        // A package of extra whose dependency only main lists.
        release(QStringLiteral("app"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("app"), QStringLiteral("1.0.0"), R"("dependencies": {"lib": "^1"})"), true,
                QStringLiteral("package"), {QStringLiteral("extra")});
        release(QStringLiteral("lib"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("lib"), QStringLiteral("1.0.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        const LockEntry fmt = plan.next.packages.value(QStringLiteral("fmt"));
        QCOMPARE(fmt.source, spec(QStringLiteral("fmt")));
        QCOMPARE(fmt.version, (Version{0, 3, 0}));
        QCOMPARE(fmt.index, QStringLiteral("main"));
        why = installer.planAdd(QStringLiteral("app"), {}, false, plan);
        QCOMPARE(why, QStringLiteral("app requires lib, which the package index extra does not list"));
    }

    // A short dependency of a package that no index gave resolves through
    // the one index that lists it. Two indexes that list it are refused.
    void resolvesAShortDependencyOfAnExplicitSource()
    {
        twoIndexes();
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"), {QStringLiteral("index"), QStringLiteral("extra")});
        release(QStringLiteral("plain"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("plain"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"),
                false);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QString why = installer.planAdd(spec(QStringLiteral("plain")), {}, false, plan);
        QCOMPARE(why,
                 QStringLiteral("plain requires fmt, which is in the package indexes main and extra. Add "
                                "NAME/fmt to choose one"));
        m_others[QStringLiteral("extra")].remove(QStringLiteral("fmt"));
        writeIndex(QStringLiteral("extra"));
        why = installer.planAdd(spec(QStringLiteral("plain")), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).index, QStringLiteral("main"));
        QVERIFY(plan.next.packages.value(QStringLiteral("plain")).index.isEmpty());
        // No index lists it.
        m_packages.remove(QStringLiteral("fmt"));
        writeIndex();
        why = installer.planAdd(spec(QStringLiteral("plain")), {}, false, plan);
        QCOMPARE(why, QStringLiteral("plain requires fmt, which is in no package index"));
    }

    // An index that the profile no longer has: a new version of its
    // package fails closed, and a remove still works.
    void failsClosedWhenTheIndexLeavesTheProfile()
    {
        twoIndexes();
        releaseToolAndFmt();
        {
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            install(installer, QStringLiteral("tool"));
            if (QTest::currentTestFailed())
                return;
        }
        m_profile.indexes.removeFirst();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QCOMPARE(installer.planUpdate({QStringLiteral("tool")}, plan),
                 QStringLiteral("tool: tool comes from the package index main, which is not set up. Add the index "
                                "again, or remove tool"));
        const QString why = installer.planRemove(QStringLiteral("tool"), plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(plan.next.packages.isEmpty());
    }

    // Each index has its own copy, and a plan names only the indexes whose
    // copy it read.
    void keepsACopyOfEachIndex()
    {
        twoIndexes();
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true, QStringLiteral("package"),
                {QStringLiteral("extra")});
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        QList<LoadedIndex> indexes = installer.loadIndexes();
        QCOMPARE(indexes.size(), 2);
        for (const LoadedIndex& index : std::as_const(indexes)) {
            QVERIFY2(index.error.isEmpty(), qPrintable(index.error));
            QVERIFY(!index.offline);
        }
        QVERIFY(QFileInfo::exists(m_profile.indexes.at(0).cache));
        QVERIFY(QFileInfo::exists(m_profile.indexes.at(1).cache));
        QFile::remove(path(QStringLiteral("extra/index.json")));
        indexes = installer.loadIndexes();
        QCOMPARE(indexes.at(0).name, QStringLiteral("main"));
        QVERIFY(!indexes.at(0).offline);
        QCOMPARE(indexes.at(1).name, QStringLiteral("extra"));
        QVERIFY(indexes.at(1).offline);
        QVERIFY(indexes.at(1).index.packages.contains(QStringLiteral("tool")));
        QVERIFY(!indexes.at(1).index.packages.contains(QStringLiteral("fmt")));
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("fmt"), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.offlineIndexes, QStringList{QStringLiteral("extra")});
        QVERIFY(installer.planAdd(QStringLiteral("main/fmt"), {}, false, plan).isEmpty());
        QVERIFY(plan.offlineIndexes.isEmpty());
    }

    // An index that cannot be read has its error, and the others load.
    void loadsTheOtherIndexesPastABrokenOne()
    {
        m_profile.indexes = {indexAt(QStringLiteral("broken"), QStringLiteral("broken")),
                             indexAt(QStringLiteral("main"), QStringLiteral("index")),
                             indexAt(QStringLiteral("gone"), QStringLiteral("gone"))};
        put(path(QStringLiteral("broken/index.json")), "{ broken");
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        const QList<LoadedIndex> indexes = installer.loadIndexes();
        QCOMPARE(indexes.size(), 3);
        QCOMPARE(indexes.at(0).name, QStringLiteral("broken"));
        QVERIFY(indexes.at(0).error.startsWith(QLatin1String("cannot read the package index broken")));
        QVERIFY(indexes.at(0).index.packages.isEmpty());
        QVERIFY(indexes.at(1).error.isEmpty());
        QVERIFY(indexes.at(1).index.packages.contains(QStringLiteral("tool")));
        QVERIFY(indexes.at(2).error.startsWith(QLatin1String("cannot read the package index gone")));
        // NAME/ID needs only its own index.
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("main/tool"), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
    }

    void refusesBadIndexSettings()
    {
        QCOMPARE(isIndexName(QStringLiteral("main-2")), true);
        QCOMPARE(isIndexName(QString(32, QLatin1Char('a'))), true);
        const IndexSource good = indexAt(QStringLiteral("main"), QStringLiteral("index"));
        const auto withName = [&](const QString& name) {
            IndexSource index = good;
            index.name = name;
            return index;
        };
        const auto withUrl = [&](const QString& url) {
            IndexSource index = good;
            index.url = url;
            return index;
        };
        const QList<std::pair<QList<IndexSource>, QString>> cases{
            {{withName(QString())}, QStringLiteral("is not a valid package index name")},
            {{withName(QStringLiteral("-main"))}, QStringLiteral("is not a valid package index name")},
            {{withName(QStringLiteral("Main"))}, QStringLiteral("is not a valid package index name")},
            {{withName(QStringLiteral("a/b"))}, QStringLiteral("is not a valid package index name")},
            {{withName(QString(33, QLatin1Char('a')))}, QStringLiteral("is not a valid package index name")},
            {{good, good}, QStringLiteral("two package indexes have the name main")},
            {{withUrl(QStringLiteral("http://example.org/index.json"))},
             QStringLiteral("the URL of the package index main is not an https or file URL")},
            {{withUrl(QString())}, QStringLiteral("is not an https or file URL")},
        };
        for (const auto& [indexes, reason] : cases) {
            m_profile.indexes = indexes;
            Installer installer(m_profile);
            const QString why = installer.open();
            QVERIFY2(why.contains(reason), qPrintable(why + QStringLiteral(" | ") + reason));
            Plan plan;
            QCOMPARE(installer.planUpdate({}, plan), QStringLiteral("the installer is not open"));
        }
        m_profile.indexes = {good, indexAt(QStringLiteral("extra"), QStringLiteral("extra"))};
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
    }

    // Two dependents from two indexes need one library source: the plan
    // refuses, whatever the order of their IDs.
    void holdsASourceToOneIndexInAPlan()
    {
        const QList<std::pair<QString, QString>> orders{{QStringLiteral("aaa"), QStringLiteral("zzz")},
                                                        {QStringLiteral("zzz"), QStringLiteral("aaa")}};
        for (const auto& [fromMain, fromExtra] : orders) {
            init();
            twoIndexes();
            // main lists lib 1.0.0, and extra lists the same source at 1.0.0
            // and 1.0.1.
            release(QStringLiteral("lib"), QStringLiteral("1.0.0"),
                    manifest(QStringLiteral("lib"), QStringLiteral("1.0.0"), R"("kind": "library")"), true,
                    QStringLiteral("library"), {QStringLiteral("index"), QStringLiteral("extra")});
            release(QStringLiteral("lib"), QStringLiteral("1.0.1"),
                    manifest(QStringLiteral("lib"), QStringLiteral("1.0.1"), R"("kind": "library")"), true,
                    QStringLiteral("library"), {QStringLiteral("extra")});
            release(fromMain, QStringLiteral("1.0.0"),
                    manifest(fromMain, QStringLiteral("1.0.0"), R"("dependencies": {"lib": "^1"})"), true);
            release(fromExtra, QStringLiteral("1.0.0"),
                    manifest(fromExtra, QStringLiteral("1.0.0"), R"("dependencies": {"lib": "^1"})"), true,
                    QStringLiteral("package"), {QStringLiteral("extra")});
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            install(installer, QStringLiteral("main/") + fromMain);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(lock().packages.value(QStringLiteral("lib")).index, QStringLiteral("main"));
            Plan plan;
            const QString why = installer.planAdd(QStringLiteral("extra/") + fromExtra, {}, false, plan);
            QVERIFY2(why.contains(QLatin1String("One plan takes a source from one index only")), qPrintable(why));
            for (const QString& name : {fromMain, fromExtra, QStringLiteral("main"), QStringLiteral("extra")})
                QVERIFY2(why.contains(name), qPrintable(why));
            cleanup();
        }
    }

    // A library that a package of main requires cannot move to another
    // index under it.
    void refusesAnotherIndexForADependency()
    {
        twoIndexes();
        release(QStringLiteral("lib"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("lib"), QStringLiteral("1.0.0"), R"("kind": "library")"), true,
                QStringLiteral("library"), {QStringLiteral("index"), QStringLiteral("extra")});
        release(QStringLiteral("lib"), QStringLiteral("1.0.1"),
                manifest(QStringLiteral("lib"), QStringLiteral("1.0.1"), R"("kind": "library")"), true,
                QStringLiteral("library"), {QStringLiteral("extra")});
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0"), R"("dependencies": {"lib": "^1"})"), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        install(installer, QStringLiteral("main/tool"));
        if (QTest::currentTestFailed())
            return;
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("extra/lib"), {}, true, plan);
        QCOMPARE(why,
                 QStringLiteral("the user needs lib from the package index extra, and tool needs it from the "
                                "package index main. One plan takes a source from one index only"));
    }

    // When several indexes list a short dependency of a package from no
    // index, the plan keeps the index of the lock file.
    void settlesTwoIndexesFromTheLockOnly()
    {
        twoIndexes();
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"), {QStringLiteral("index"), QStringLiteral("extra")});
        release(QStringLiteral("plain"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("plain"), QStringLiteral("1.0.0"), R"("dependencies": {"fmt": "^0.3"})"),
                false);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        // Only main lists fmt when plain installs.
        m_others[QStringLiteral("extra")].remove(QStringLiteral("fmt"));
        writeIndex(QStringLiteral("extra"));
        install(installer, spec(QStringLiteral("plain")));
        if (QTest::currentTestFailed())
            return;
        release(QStringLiteral("fmt"), QStringLiteral("0.3.1"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.1"), R"("kind": "library")"), true,
                QStringLiteral("library"), {QStringLiteral("extra")});
        Plan plan;
        QString why = installer.planUpdate({}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).index, QStringLiteral("main"));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")).version, (Version{0, 3, 0}));
        // A hold of this plan does not settle it: the user's extra/fmt and
        // the lock file's main are two indexes for one source.
        why = installer.planAdd(QStringLiteral("extra/fmt"), {}, true, plan);
        QVERIFY2(why.contains(QLatin1String("One plan takes a source from one index only")), qPrintable(why));
    }

    // Each index needs its own copy file, and a copy of another URL does
    // not stand in for the index.
    void keepsTheCopyOfOneUrl()
    {
        twoIndexes();
        IndexSource twin = m_profile.indexes.at(1);
        twin.cache = path(QStringLiteral("cache/../cache/main.json"));
        m_profile.indexes[1] = twin;
        {
            Installer installer(m_profile);
            QCOMPARE(installer.open(),
                     QStringLiteral("the package indexes main and extra have one copy file, %1. Each index needs "
                                    "its own")
                         .arg(path(QStringLiteral("cache/main.json"))));
        }
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        IndexSource main = m_profile.indexes.at(0);
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, main, index, offline).isEmpty());
        QVERIFY(QFileInfo::exists(main.cache));
        // The same copy file, for a URL that cannot be reached.
        main.url = QUrl::fromLocalFile(path(QStringLiteral("moved/index.json"))).toString();
        const QString why = PackageIndex::load(m_profile, main, index, offline);
        QVERIFY2(why.startsWith(QLatin1String("cannot read the package index main")), qPrintable(why));
        QVERIFY(!offline);
        QVERIFY(index.packages.isEmpty());
    }

    // An update of every package keeps the packages whose index left the
    // profile, and moves the others.
    void updatesPastAnIndexThatLeftTheProfile()
    {
        twoIndexes();
        releaseToolAndFmt();
        release(QStringLiteral("other"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.0.0")), true, QStringLiteral("package"),
                {QStringLiteral("extra")});
        {
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            install(installer, QStringLiteral("tool"));
            install(installer, QStringLiteral("other"));
            if (QTest::currentTestFailed())
                return;
        }
        release(QStringLiteral("other"), QStringLiteral("1.1.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.1.0")), true, QStringLiteral("package"),
                {QStringLiteral("extra")});
        m_profile.indexes.removeFirst();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        const QString why = installer.planUpdate({}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("other")).version, (Version{1, 1, 0}));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")), lock().packages.value(QStringLiteral("tool")));
        QCOMPARE(plan.next.packages.value(QStringLiteral("fmt")), lock().packages.value(QStringLiteral("fmt")));
    }

    // A bare ID needs every index: one that cannot be read fails it closed.
    void needsEveryIndexForABareId()
    {
        m_profile.indexes << indexAt(QStringLiteral("broken"), QStringLiteral("broken"));
        put(path(QStringLiteral("broken/index.json")), "{ broken");
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        const QString why = installer.planAdd(QStringLiteral("tool"), {}, false, plan);
        QVERIFY2(why.startsWith(QLatin1String("cannot read the package index broken")), qPrintable(why));
    }

    // No index is set up, and the lock file has a package of an index that
    // does not change: the plan needs no index.
    void keepsAnUnchangedPackageWithNoIndex()
    {
        release(QStringLiteral("tool"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")), true);
        release(QStringLiteral("other"), QStringLiteral("1.0.0"),
                manifest(QStringLiteral("other"), QStringLiteral("1.0.0")), false);
        {
            Installer installer(m_profile);
            QVERIFY(installer.open().isEmpty());
            install(installer, QStringLiteral("tool"));
            if (QTest::currentTestFailed())
                return;
        }
        m_profile.indexes.clear();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QString why = installer.planAdd(spec(QStringLiteral("other")), {}, false, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).index, QStringLiteral("main"));
        why = installer.planUpdate({}, plan);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(plan.changes.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestIndex)
#include "test_index.moc"

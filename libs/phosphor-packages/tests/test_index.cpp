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
    QJsonObject m_packages;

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
    /// Tags @p version of @p repo with @p manifest, and lists it in the index
    /// when @p listed.
    void release(const QString& repo, const QString& version, const QByteArray& manifestJson, bool listed,
                 const QString& kind = QStringLiteral("package"))
    {
        if (!QFileInfo::exists(path(repo) + QStringLiteral("/.git")))
            initRepo(path(repo));
        put(path(repo) + QStringLiteral("/package.json"), manifestJson);
        put(path(repo) + QStringLiteral("/init.luau"), "return { version = \"" + version.toUtf8() + "\" }");
        const QString commit = commitAndTag(path(repo), QLatin1Char('v') + version);
        if (!listed)
            return;
        QJsonObject entry = m_packages.value(repo).toObject();
        entry.insert(QStringLiteral("source"), spec(repo));
        entry.insert(QStringLiteral("kind"), kind);
        entry.insert(QStringLiteral("name"), repo);
        entry.insert(QStringLiteral("description"), QStringLiteral("The %1 of the test.").arg(repo));
        QJsonObject versions = entry.value(QStringLiteral("versions")).toObject();
        versions.insert(version,
                        QJsonObject{{QStringLiteral("commit"), commit},
                                    {QStringLiteral("tree"), treeOf(repo)},
                                    {QStringLiteral("permissions"), QJsonArray()}});
        entry.insert(QStringLiteral("versions"), versions);
        m_packages.insert(repo, entry);
        writeIndex();
    }
    void writeIndex()
    {
        put(path(QStringLiteral("index/index.json")),
            QJsonDocument(QJsonObject{{QStringLiteral("indexVersion"), 1}, {QStringLiteral("packages"), m_packages}})
                .toJson());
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
            if (!entry.indexed)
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
        QFile::remove(m_profile.indexCache);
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
        m_profile = {};
        m_profile.appName = QStringLiteral("example");
        m_profile.permissionNames = {QStringLiteral("files.read")};
        m_profile.codeSuffixes = {QStringLiteral(".luau")};
        m_profile.storeDir = path(QStringLiteral("store"));
        m_profile.linkDir = path(QStringLiteral("packages"));
        m_profile.lockFile = path(QStringLiteral("config/packages.lock.json"));
        m_profile.indexUrl = QUrl::fromLocalFile(path(QStringLiteral("index/index.json"))).toString();
        m_profile.indexCache = path(QStringLiteral("cache/index.json"));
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
        QVERIFY(PackageIndex::load(m_profile, index, offline).isEmpty());
        QFile copy(m_profile.indexCache);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        const QByteArray before = copy.readAll();
        copy.close();
        for (const QByteArray& broken :
             {QByteArray("{ broken"), QByteArray(R"({"indexVersion": 2, "packages": {}})")}) {
            put(path(QStringLiteral("index/index.json")), broken);
            const QString why = PackageIndex::load(m_profile, index, offline);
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
        m_profile.indexCache = path(QStringLiteral("blocker/index.json"));
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("cannot write the copy")));
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, index, offline).isEmpty());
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
        QVERIFY2(why.contains(QLatin1String("the package index no longer lists")), qPrintable(why));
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
        QVERIFY(plan.indexOffline);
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
        QVERIFY(!lock().packages.value(QStringLiteral("fmt")).indexed);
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
            QVERIFY(plan.next.packages.value(QStringLiteral("fmt")).indexed);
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
        QVERIFY(!plan.next.packages.value(QStringLiteral("tool")).indexed);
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
                     "the package index lists no version of tool that its source tags at the pinned commit")),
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
        QVERIFY2(why.contains(QLatin1String("the package index names tool, but its source holds other")),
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
        QVERIFY(text.contains("\"index\": true"));
        text.replace("\"index\": true", "\"index\": \"yes\"");
        put(m_profile.lockFile, text);
        Lock read;
        QVERIFY(Lock::read(m_profile.lockFile, read).contains(QLatin1String("index")));
    }

    void usesTheCopyOffline()
    {
        release(QStringLiteral("fmt"), QStringLiteral("0.3.0"),
                manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"), R"("kind": "library")"), true,
                QStringLiteral("library"));
        PackageIndex index;
        bool offline = true;
        QVERIFY(PackageIndex::load(m_profile, index, offline).isEmpty());
        QVERIFY(!offline);
        QVERIFY(QFileInfo::exists(m_profile.indexCache));
        // The index is gone: the copy of the last read stands in.
        QFile::remove(path(QStringLiteral("index/index.json")));
        QVERIFY(PackageIndex::load(m_profile, index, offline).isEmpty());
        QVERIFY(offline);
        QVERIFY(index.packages.contains(QStringLiteral("fmt")));
        QFile::remove(m_profile.indexCache);
        QVERIFY(!PackageIndex::load(m_profile, index, offline).isEmpty());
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
        QVERIFY(plan.next.packages.value(QStringLiteral("fmt")).indexed);
        QVERIFY(plan.next.packages.value(QStringLiteral("tool")).indexed);
        QCOMPARE(plan.next.packages.value(QStringLiteral("tool")).source, spec(QStringLiteral("tool")));
        QVERIFY(installer.apply(plan).isEmpty());
        // An update keeps to the index too.
        QVERIFY(installer.planUpdate({}, plan).isEmpty());
        QVERIFY(plan.changes.isEmpty());
        QVERIFY(lock().packages.value(QStringLiteral("fmt")).indexed);
        QVERIFY(installer.planAdd(QStringLiteral("nothing"), {}, false, plan)
                    .contains(QLatin1String("not in the package index")));
        PackageIndex index;
        bool offline = true;
        QVERIFY(installer.loadIndex(index, offline).isEmpty());
        QCOMPARE(index.search(QStringLiteral("tool")).size(), 1);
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
        m_profile.indexUrl.clear();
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
        m_profile.indexUrl.clear();
        Installer installer(m_profile);
        QVERIFY(installer.open().isEmpty());
        Plan plan;
        QVERIFY(installer.planAdd(QStringLiteral("tool"), {}, false, plan).contains(QLatin1String("no package index")));
    }
};

QTEST_GUILESS_MAIN(TestIndex)
#include "test_index.moc"

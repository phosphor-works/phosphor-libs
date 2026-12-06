// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/LockFile.h>
#include <PhosphorPackages/Store.h>
#include <PhosphorPackages/TreeHash.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>
#include <unistd.h>

using namespace PhosphorPackages;

namespace {
void put(const QString& path, const QByteArray& content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

QString hex(const QByteArray& content)
{
    return QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
}
} // namespace

class TestStore : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_root;
    AppProfile m_profile;

    QString root(const QString& name) const
    {
        return m_root.filePath(name);
    }
    /// A staging directory with a package of @p id and @p body.
    QString stage(const QString& id, const QByteArray& body, QString& tree)
    {
        Store store(m_profile);
        const QString staging = store.makeStaging();
        put(staging + QStringLiteral("/package.json"), "{\"id\": \"" + id.toUtf8() + "\"}");
        put(staging + QStringLiteral("/init.luau"), body);
        Tree t;
        const QString why = Tree::compute(staging, m_profile.limits, t);
        tree = t.hash;
        return why.isEmpty() ? staging : QString();
    }
    LockEntry entry(const QString& id, const QString& tree, Manifest::Kind kind = Manifest::Kind::Package)
    {
        LockEntry e;
        e.id = id;
        e.version = {1, 0, 0};
        e.kind = kind;
        e.source = QStringLiteral("gh:example/") + id;
        e.commit = QString(40, QLatin1Char('a'));
        e.tree = tree;
        e.range = QStringLiteral("^1");
        return e;
    }

private Q_SLOTS:
    void init()
    {
        QDir(m_root.path()).removeRecursively();
        QDir().mkpath(m_root.path());
        m_profile = {};
        m_profile.appName = QStringLiteral("example");
        m_profile.storeDir = root(QStringLiteral("store"));
        m_profile.linkDir = root(QStringLiteral("packages"));
        m_profile.lockFile = root(QStringLiteral("packages.lock.json"));
    }
    void cleanup()
    {
        removeTree(root(QStringLiteral("store")));
    }

    // The format that the documentation gives: a line for each file, in the
    // byte order of the paths.
    void treeHashFollowsItsFormat()
    {
        const QString dir = root(QStringLiteral("tree"));
        put(dir + QStringLiteral("/b.luau"), "b");
        put(dir + QStringLiteral("/a/z.json"), "{}");
        put(dir + QStringLiteral("/a-b.txt"), "");
        Tree tree;
        QVERIFY(Tree::compute(dir, m_profile.limits, tree).isEmpty());
        // "a-b.txt" < "a/z.json": '-' (0x2d) sorts before '/' (0x2f).
        const QByteArray lines = (hex("") + QStringLiteral(" 0 a-b.txt\n") + hex("{}") + QStringLiteral(" 2 a/z.json\n")
                                  + hex("b") + QStringLiteral(" 1 b.luau\n"))
                                     .toUtf8();
        QCOMPARE(tree.hash, QStringLiteral("sha256-") + hex(lines));
        QCOMPARE(tree.files.size(), 3);
        QVERIFY(tree.find(QStringLiteral("a/z.json")));
        QVERIFY(!tree.find(QStringLiteral("a")));
        QVERIFY(isTreeHash(tree.hash));

        // Modes and times are not in the hash.
        ::chmod(QFile::encodeName(dir + QStringLiteral("/b.luau")).constData(), 0600);
        Tree again;
        QVERIFY(Tree::compute(dir, m_profile.limits, again).isEmpty());
        QCOMPARE(again.hash, tree.hash);
        put(dir + QStringLiteral("/b.luau"), "c");
        QVERIFY(Tree::compute(dir, m_profile.limits, again).isEmpty());
        QVERIFY(again.hash != tree.hash);
    }

    void treeHashRefusesLinksAndPassedLimits()
    {
        const QString dir = root(QStringLiteral("links"));
        put(dir + QStringLiteral("/a.luau"), "a");
        QVERIFY(QFile::link(QStringLiteral("/etc/passwd"), dir + QStringLiteral("/b.luau")));
        Tree tree;
        QVERIFY(Tree::compute(dir, m_profile.limits, tree).contains(QLatin1String("symbolic link")));
        QFile::remove(dir + QStringLiteral("/b.luau"));
        QVERIFY(QFile::link(root(QStringLiteral("elsewhere")), dir + QStringLiteral("/sub")));
        QVERIFY(Tree::compute(dir, m_profile.limits, tree).contains(QLatin1String("symbolic link")));
        QFile::remove(dir + QStringLiteral("/sub"));

        Limits tight;
        tight.maxFiles = 1;
        put(dir + QStringLiteral("/c.luau"), "c");
        QVERIFY(Tree::compute(dir, tight, tree).contains(QLatin1String("more than 1 files")));
        tight.maxFiles = 10;
        tight.maxTotalBytes = 1;
        QVERIFY(Tree::compute(dir, tight, tree).contains(QLatin1String("size limits")));
    }

    void lockRoundTrips()
    {
        Lock lock;
        LockEntry library = entry(QStringLiteral("fmt"), QStringLiteral("sha256-") + QString(64, QLatin1Char('1')),
                                  Manifest::Kind::Library);
        library.range.clear();
        library.requiredBy = {QStringLiteral("tool")};
        library.commit.clear();
        library.archiveSha256 = QString(64, QLatin1Char('f'));
        library.source = QStringLiteral("https://example.org/fmt.tar.gz");
        lock.packages.insert(library.id, library);
        const LockEntry tool = entry(QStringLiteral("tool"), QStringLiteral("sha256-") + QString(64, QLatin1Char('2')));
        lock.packages.insert(tool.id, tool);
        lock.hasPrevious = true;
        QVERIFY(lock.write(m_profile.lockFile).isEmpty());
        Lock read;
        QVERIFY(Lock::read(m_profile.lockFile, read).isEmpty());
        QCOMPARE(read.packages, lock.packages);
        QVERIFY(read.hasPrevious);
        QVERIFY(read.previous.isEmpty());
        QVERIFY(read.packages.value(QStringLiteral("tool")).direct());
        QVERIFY(!read.packages.value(QStringLiteral("fmt")).direct());

        Lock none;
        QVERIFY(Lock::read(root(QStringLiteral("missing.json")), none).isEmpty());
        QVERIFY(none.packages.isEmpty());

        for (const QByteArray& bad :
             {QByteArray("[]"), QByteArray(R"({"lockVersion": 2, "packages": {}})"),
              QByteArray(R"({"lockVersion": 1, "packages": {"x": {"version": "1.0.0", "kind": "package",
                 "source": "s", "tree": "sha256-00", "commit": "0000000000000000000000000000000000000000"}}})"),
              QByteArray(R"({"lockVersion": 1, "packages": {"x": {"version": "1.0.0", "kind": "package",
                 "source": "s", "tree": "sha256-0000000000000000000000000000000000000000000000000000000000000000"}}})")}) {
            put(m_profile.lockFile, bad);
            QVERIFY2(!Lock::read(m_profile.lockFile, none).isEmpty(), bad.constData());
        }
    }

    void storeAdoptsVerifiesAndPrunes()
    {
        Store store(m_profile);
        QString tree;
        const QString staging = stage(QStringLiteral("tool"), "return 1", tree);
        QVERIFY(!staging.isEmpty());
        QVERIFY(store.adopt(staging, QStringLiteral("tool"), tree).isEmpty());
        QVERIFY(!QFileInfo::exists(staging));
        const QString dir = store.directory(QStringLiteral("tool"), tree);
        QVERIFY(QFileInfo(dir + QStringLiteral("/init.luau")).isFile());
        // Read-only, so an edit by mistake fails.
        QVERIFY(!QFileInfo(dir + QStringLiteral("/init.luau")).isWritable() || ::geteuid() == 0);
        const LockEntry tool = entry(QStringLiteral("tool"), tree);
        QVERIFY(store.verify(tool).isEmpty());

        // A staging tree whose files do not hash to the tree is refused.
        QString other;
        const QString wrong = stage(QStringLiteral("tool"), "return 2", other);
        QVERIFY(store.adopt(wrong, QStringLiteral("tool"), tree).contains(QLatin1String("hash to")));
        QVERIFY(!QFileInfo::exists(wrong));

        // A change in the store is found.
        ::chmod(QFile::encodeName(dir).constData(), 0755);
        ::chmod(QFile::encodeName(dir + QStringLiteral("/init.luau")).constData(), 0644);
        put(dir + QStringLiteral("/init.luau"), "return 3");
        QVERIFY(store.verify(tool).contains(QLatin1String("changed")));
        // The same tree again repairs it.
        QVERIFY(store.adopt(stage(QStringLiteral("tool"), "return 1", other), QStringLiteral("tool"), tree).isEmpty());
        QVERIFY(store.verify(tool).isEmpty());

        // Prune keeps what the packages and the previous packages name.
        QString second;
        QVERIFY(
            store.adopt(stage(QStringLiteral("tool"), "return 2", second), QStringLiteral("tool"), second).isEmpty());
        QString third;
        QVERIFY(store.adopt(stage(QStringLiteral("tool"), "return 3", third), QStringLiteral("tool"), third).isEmpty());
        Lock lock;
        lock.packages.insert(QStringLiteral("tool"), entry(QStringLiteral("tool"), second));
        lock.previous.insert(QStringLiteral("tool"), tool);
        lock.hasPrevious = true;
        store.makeStaging();
        store.prune(lock);
        QVERIFY(QFileInfo::exists(store.directory(QStringLiteral("tool"), tree)));
        QVERIFY(QFileInfo::exists(store.directory(QStringLiteral("tool"), second)));
        QVERIFY(!QFileInfo::exists(store.directory(QStringLiteral("tool"), third)));
        QVERIFY(!QFileInfo::exists(m_profile.storeDir + QStringLiteral("/.staging")));
        store.prune({});
        QVERIFY(QDir(m_profile.storeDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    }

    void keepsLiveVersionsWithATrailingSlash()
    {
        m_profile.storeDir += QLatin1Char('/');
        Store store(m_profile);
        QString tree;
        QVERIFY(store.adopt(stage(QStringLiteral("tool"), "return 1", tree), QStringLiteral("tool"), tree).isEmpty());
        Lock lock;
        lock.packages.insert(QStringLiteral("tool"), entry(QStringLiteral("tool"), tree));
        store.prune(lock);
        QVERIFY(store.verify(lock.packages.value(QStringLiteral("tool"))).isEmpty());
    }

    void refusesADeepTree()
    {
        QString dir = root(QStringLiteral("deep"));
        for (int i = 0; i < 18; ++i)
            dir += QStringLiteral("/d");
        put(dir + QStringLiteral("/a.luau"), "a");
        Tree tree;
        QVERIFY(Tree::compute(root(QStringLiteral("deep")), m_profile.limits, tree).contains(QLatin1String("deeper")));
    }

    void linksOnlyItsOwnPackages()
    {
        Store store(m_profile);
        QString tree;
        QVERIFY(store.adopt(stage(QStringLiteral("tool"), "return 1", tree), QStringLiteral("tool"), tree).isEmpty());
        QString libTree;
        QVERIFY(
            store.adopt(stage(QStringLiteral("fmt"), "return {}", libTree), QStringLiteral("fmt"), libTree).isEmpty());
        Lock lock;
        lock.packages.insert(QStringLiteral("tool"), entry(QStringLiteral("tool"), tree));
        lock.packages.insert(QStringLiteral("fmt"), entry(QStringLiteral("fmt"), libTree, Manifest::Kind::Library));
        // A package that the user put there by hand is in the way, and stays.
        put(m_profile.linkDir + QStringLiteral("/mine/package.json"), "{}");
        lock.packages.insert(QStringLiteral("mine"), entry(QStringLiteral("mine"), tree));
        const QStringList problems = store.link(lock);
        QCOMPARE(problems.size(), 1);
        QVERIFY(problems.first().contains(QLatin1String("in the way")));
        QVERIFY(QFileInfo(m_profile.linkDir + QStringLiteral("/mine/package.json")).isFile());
        const QString toolLink = m_profile.linkDir + QStringLiteral("/tool");
        QCOMPARE(QFileInfo(toolLink).symLinkTarget(), store.directory(QStringLiteral("tool"), tree));
        QCOMPARE(store.linkedId(toolLink), QStringLiteral("tool"));
        // A library gets no link: it loads only through the package that requires it.
        QVERIFY(!QFileInfo::exists(m_profile.linkDir + QStringLiteral("/fmt")));

        // A link of a package that left the lock is removed. Other links stay.
        QVERIFY(QFile::link(root(QStringLiteral("checkout")), m_profile.linkDir + QStringLiteral("/linked")));
        // A new link that a stopped run left before its rename goes.
        QVERIFY(QFile::link(store.directory(QStringLiteral("tool"), tree),
                            m_profile.linkDir + QStringLiteral("/.tool.link")));
        lock.packages.remove(QStringLiteral("tool"));
        lock.packages.remove(QStringLiteral("mine"));
        QVERIFY(store.link(lock).isEmpty());
        QVERIFY(!QFileInfo(toolLink).isSymLink());
        QVERIFY(QFileInfo(m_profile.linkDir + QStringLiteral("/linked")).isSymLink());
        QVERIFY(!QFileInfo(m_profile.linkDir + QStringLiteral("/.tool.link")).isSymLink());
    }
};

QTEST_GUILESS_MAIN(TestStore)
#include "test_store.moc"

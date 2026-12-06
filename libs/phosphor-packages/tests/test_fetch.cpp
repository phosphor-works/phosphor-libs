// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "TestRepos.h"

#include <PhosphorPackages/Fetch.h>
#include <PhosphorPackages/Store.h>

#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QUrl>

using namespace PhosphorPackages;
using namespace TestRepos;

class TestFetch : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_root;
    AppProfile m_profile;
    int m_count = 0;

    QString path(const QString& name) const
    {
        return m_root.filePath(name);
    }
    QString staging()
    {
        const QString dir = path(QStringLiteral("staging/%1").arg(++m_count));
        QDir().mkpath(dir);
        return dir;
    }
    static QStringList files(const QString& dir)
    {
        QStringList out;
        QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext())
            out << QDir(dir).relativeFilePath(it.next());
        out.sort();
        return out;
    }
    Source gitSource(const QString& dir) const
    {
        return *Source::parse(QStringLiteral("git+") + QUrl::fromLocalFile(dir).toString());
    }
    QString writeArchive(const QString& name, const QByteArray& bytes)
    {
        put(path(name), bytes);
        return QUrl::fromLocalFile(path(name)).toString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        // git reads no configuration of the user: a HOME of the test.
        qputenv("HOME", QFile::encodeName(path(QStringLiteral("home"))));
        QVERIFY(!git(QDir::tempPath(), {QStringLiteral("--version")}).isEmpty());
        m_profile.appName = QStringLiteral("example");
        m_profile.codeSuffixes = {QStringLiteral(".luau"), QStringLiteral(".glsl")};
    }

    void parsesSources()
    {
        auto s = Source::parse(QStringLiteral("gh:alice/fmt"));
        QVERIFY(s);
        QCOMPARE(s->kind, Source::Kind::Git);
        QCOMPARE(s->url, QStringLiteral("https://github.com/alice/fmt.git"));
        s = Source::parse(QStringLiteral("git+file:///srv/repo"));
        QVERIFY(s);
        QCOMPARE(s->url, QStringLiteral("file:///srv/repo"));
        s = Source::parse(QStringLiteral("https://example.org/a/fmt-0.3.0.tar.gz"));
        QVERIFY(s);
        QCOMPARE(s->kind, Source::Kind::Archive);
        QVERIFY(Source::parse(QStringLiteral("file:///tmp/x.zip")));
        for (const char* bad :
             {"", "gh:alice", "gh:-a/b", "gh:a/..", "gh:a/b c", "http://example.org/a.tar.gz",
              "https://example.org/a.rar", "git+ext::sh -c x", "git+ssh://host/repo", "git+https://user:pw@host/repo",
              "ext::sh", "-upload-pack=x", "file://host/a.tar", "https://example.org/a.tar.gz?x=1"}) {
            QString error;
            QVERIFY2(!Source::parse(QLatin1String(bad), &error), bad);
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(Source::parse(QStringLiteral("gh:a/b"))
                    ->sameAs(*Source::parse(QStringLiteral("git+https://github.com/a/b.git"))));
        // GitHub names are not case-sensitive.
        QVERIFY(Source::parse(QStringLiteral("gh:Alice/Fmt"))->sameAs(*Source::parse(QStringLiteral("gh:alice/fmt"))));
        QVERIFY(Source::parse(QStringLiteral("git+file:///srv/repo"))->local());
        QVERIFY(!Source::parse(QStringLiteral("gh:alice/fmt"))->local());
    }

    void fetchesGitTagsWithoutAWorkTree()
    {
        const QString repo = path(QStringLiteral("repo"));
        initRepo(repo);
        put(repo + QStringLiteral("/package.json"), manifest(QStringLiteral("tool"), QStringLiteral("0.1.0")));
        put(repo + QStringLiteral("/init.luau"), "return {}");
        put(repo + QStringLiteral("/images/logo.png"), "\x89PNG");
        put(repo + QStringLiteral("/.github/workflows/ci.yml"), "on: push");
        QVERIFY(QFile::link(QStringLiteral("/etc/passwd"), repo + QStringLiteral("/secret")));
        const QString first = commitAndTag(repo, QStringLiteral("v0.1.0"));
        put(repo + QStringLiteral("/init.luau"), "return {1}");
        const QString second = commitAndTag(repo, QStringLiteral("v0.2.0"), true);
        commitAndTag(repo, QStringLiteral("not-a-version"));

        GitFetcher fetcher(m_profile);
        QList<RemoteVersion> versions;
        QVERIFY(fetcher.versions(gitSource(repo), versions).isEmpty());
        QCOMPARE(versions.size(), 2);
        QCOMPARE(versions[0].version, (Version{0, 1, 0}));
        QCOMPARE(versions[0].commit, first);
        // An annotated tag gives its commit, not the tag object.
        QCOMPARE(versions[1].commit, second);

        const QString dir = staging();
        QString commit;
        const QString why = fetcher.fetch(gitSource(repo), {0, 1, 0}, first, dir, commit);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(commit, first);
        // The link and the repository files are left out.
        QCOMPARE(files(dir),
                 (QStringList{QStringLiteral("images/logo.png"), QStringLiteral("init.luau"),
                              QStringLiteral("package.json")}));

        // A tag that moved is found.
        QVERIFY(
            fetcher.fetch(gitSource(repo), {0, 1, 0}, second, staging(), commit).contains(QLatin1String("points to")));
        // A tag that is gone: the pinned commit still installs.
        git(repo, {QStringLiteral("tag"), QStringLiteral("-d"), QStringLiteral("v0.1.0")});
        const QString again = staging();
        QVERIFY(fetcher.fetch(gitSource(repo), {0, 1, 0}, first, again, commit).isEmpty());
        QCOMPARE(commit, first);
        QVERIFY(QFileInfo::exists(again + QStringLiteral("/init.luau")));
        QVERIFY(!fetcher.fetch(gitSource(repo), {0, 1, 0}, {}, staging(), commit).isEmpty());
    }

    // A package holds code of the app's code suffixes only, and no executable file.
    void refusesProgramsInAGitTree_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<bool>("executable");
        QTest::addColumn<QString>("why");
        QTest::newRow("executable") << "tool.luau" << QByteArray("return {}") << true << "executable";
        QTest::newRow("elf") << "data/blob.dat"
                             << QByteArray(
                                    "\x7f"
                                    "ELF\2\1\1")
                             << false << "binary";
        QTest::newRow("wasm") << "plugin.wasm" << QByteArray("\0asm\1\0\0\0", 8) << false << "binary";
        QTest::newRow("shared library") << "lib/x.so" << QByteArray("x") << false << "code of a kind";
        QTest::newRow("python") << "hook.py" << QByteArray("print()") << false << "code of a kind";
        QTest::newRow("shebang") << "hook" << QByteArray("#!/bin/sh\n") << false << "#!";
    }
    void refusesProgramsInAGitTree()
    {
        QFETCH(QString, file);
        QFETCH(QByteArray, content);
        QFETCH(bool, executable);
        QFETCH(QString, why);
        const QString repo = path(QStringLiteral("programs-%1").arg(++m_count));
        initRepo(repo);
        put(repo + QStringLiteral("/package.json"), manifest(QStringLiteral("tool"), QStringLiteral("1.0.0")));
        put(repo + QLatin1Char('/') + file, content, executable);
        commitAndTag(repo, QStringLiteral("v1.0.0"));
        QString commit;
        const QString error = GitFetcher(m_profile).fetch(gitSource(repo), {1, 0, 0}, {}, staging(), commit);
        QVERIFY2(error.contains(why), qPrintable(error));
    }

    // The sizes of the tree count against the limits before a blob is read.
    void refusesAGitTreePastItsLimitsBeforeItReadsIt()
    {
        const QString repo = path(QStringLiteral("big"));
        initRepo(repo);
        put(repo + QStringLiteral("/package.json"), manifest(QStringLiteral("big"), QStringLiteral("1.0.0")));
        put(repo + QStringLiteral("/a.json"), QByteArray(600, 'a'));
        put(repo + QStringLiteral("/b.json"), QByteArray(600, 'b'));
        commitAndTag(repo, QStringLiteral("v1.0.0"));
        AppProfile tight = m_profile;
        tight.limits.maxFileBytes = 1000;
        tight.limits.maxTotalBytes = 1000;
        QString commit;
        const QString dir = staging();
        const QString why = GitFetcher(tight).fetch(gitSource(repo), {1, 0, 0}, {}, dir, commit);
        QVERIFY2(why.contains(QLatin1String("larger than 1000")), qPrintable(why));
        QVERIFY(files(dir).isEmpty());
    }

    void refusesAnotherTransport()
    {
        AppProfile profile = m_profile;
        Source ext;
        ext.kind = Source::Kind::Git;
        ext.spec = QStringLiteral("ext");
        ext.url = QStringLiteral("ext::sh -c touch% ") + path(QStringLiteral("pwned"));
        QList<RemoteVersion> versions;
        QVERIFY(!GitFetcher(profile).versions(ext, versions).isEmpty());
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("pwned"))));
    }

    void unpacksArchivesSafely()
    {
        const QByteArray bytes = makeArchive({
            file("fmt-0.3.0/package.json", manifest(QStringLiteral("fmt"), QStringLiteral("0.3.0"))),
            file("fmt-0.3.0/init.luau", "return {}"),
            file("fmt-0.3.0/fonts/a.ttf", QByteArray("\0\1\0\0", 4)),
            file("fmt-0.3.0/.hidden", "x"),
            directory("fmt-0.3.0/dir"),
            symbolicLink("fmt-0.3.0/link", "/etc/passwd"),
            hardLink("fmt-0.3.0/hard", "fmt-0.3.0/init.luau"),
            fifo("fmt-0.3.0/fifo"),
        });
        const QString url = writeArchive(QStringLiteral("fmt.tar.gz"), bytes);
        const QString dir = staging();
        QString sha;
        ArchiveFetcher fetcher(m_profile);
        const QString why = fetcher.fetch(*Source::parse(url), {}, dir, sha);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(sha, QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
        QCOMPARE(
            files(dir),
            (QStringList{QStringLiteral("fonts/a.ttf"), QStringLiteral("init.luau"), QStringLiteral("package.json")}));
        // A pinned hash that differs.
        QVERIFY(fetcher.fetch(*Source::parse(url), QString(64, QLatin1Char('0')), staging(), sha)
                    .contains(QLatin1String("lock file pins")));

        // A zip, with no top directory.
        const QByteArray zip =
            makeArchive({file("package.json", manifest(QStringLiteral("z"), QStringLiteral("1.0.0"))),
                         file("a/b.glsl", "void main() {}")},
                        true);
        const QString zipDir = staging();
        QVERIFY(fetcher.unpack(zip, zipDir).isEmpty());
        QCOMPARE(files(zipDir), (QStringList{QStringLiteral("a/b.glsl"), QStringLiteral("package.json")}));
    }

    void refusesBadArchives_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("why");
        const QByteArray ok = manifest(QStringLiteral("x"), QStringLiteral("1.0.0"));
        QTest::newRow("parent") << makeArchive({file("package.json", ok), file("../evil.luau", "x")})
                                << "leaves the package";
        QTest::newRow("nested parent") << makeArchive({file("top/package.json", ok), file("top/../../evil.luau", "x")})
                                       << "leaves the package";
        QTest::newRow("absolute") << makeArchive({file("/etc/evil.luau", "x")}) << "leaves the package";
        QTest::newRow("executable") << makeArchive({file("package.json", ok), file("run.luau", "x", 0755)})
                                    << "executable";
        QTest::newRow("native") << makeArchive({file("package.json", ok),
                                                file("x.bin",
                                                     "\x7f"
                                                     "ELF")})
                                << "binary";
        QTest::newRow("twice") << makeArchive({file("package.json", ok), file("package.json", ok)}) << "twice";
        QTest::newRow("empty") << makeArchive({directory("dir")}) << "no files";
        QTest::newRow("not an archive") << QByteArray("hello") << "not an archive";
        QTest::newRow("file and directory") << makeArchive({file("a", "x"), file("a/b", "y")}) << "same name";
    }
    void refusesBadArchives()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, why);
        const QString dir = staging();
        const QString error = ArchiveFetcher(m_profile).unpack(bytes, dir);
        QVERIFY2(error.contains(why), qPrintable(error));
        // Nothing was written outside.
        QVERIFY(!QFileInfo::exists(QFileInfo(dir).absolutePath() + QStringLiteral("/evil.luau")));
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("evil.luau"))));
        const QStringList beside =
            QDir(QFileInfo(dir).absolutePath()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (const QString& name : beside)
            QVERIFY2(name.toInt() > 0, qPrintable(name));
    }

    void keepsArchivesInTheirLimits()
    {
        AppProfile tight = m_profile;
        tight.limits.maxFileBytes = 100;
        tight.limits.maxTotalBytes = 150;
        tight.limits.maxFiles = 3;
        tight.limits.maxEntries = 6;
        tight.limits.maxDownloadBytes = 4096;
        ArchiveFetcher fetcher(tight);
        QVERIFY(fetcher.unpack(makeArchive({file("a", QByteArray(101, 'x'))}), staging())
                    .contains(QLatin1String("larger than")));
        QVERIFY(fetcher.unpack(makeArchive({file("a", QByteArray(80, 'x')), file("b", QByteArray(80, 'x'))}), staging())
                    .contains(QLatin1String("more than 150")));
        QVERIFY(fetcher.unpack(makeArchive({file("a", "1"), file("b", "2"), file("c", "3"), file("d", "4")}), staging())
                    .contains(QLatin1String("more than 3 files")));
        QList<Member> many;
        for (int i = 0; i < 7; ++i)
            many.append(directory("d" + QByteArray::number(i)));
        QVERIFY(fetcher.unpack(makeArchive(many), staging()).contains(QLatin1String("entries")));
        // A compressed bomb: small on disk, larger than the limits unpacked.
        const QString url =
            writeArchive(QStringLiteral("bomb.tar.gz"), makeArchive({file("a", QByteArray(1024 * 1024, '\0'))}));
        QString sha;
        QVERIFY(fetcher.fetch(*Source::parse(url), {}, staging(), sha).contains(QLatin1String("larger than")));
        tight.limits.maxDownloadBytes = 10;
        QVERIFY(ArchiveFetcher(tight)
                    .fetch(*Source::parse(url), {}, staging(), sha)
                    .contains(QLatin1String("download is larger")));
    }
};

QTEST_GUILESS_MAIN(TestFetch)
#include "test_fetch.moc"

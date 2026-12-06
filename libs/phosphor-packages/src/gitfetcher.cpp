// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Fetch.h>

#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QDeadlineTimer>

#include <algorithm>
#include <chrono>

#include <sys/resource.h>

namespace PhosphorPackages {

namespace {
bool objectId(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z"));
    return re.match(text).hasMatch();
}

struct Blob
{
    QString path;
    QString object;
    bool executable;
};
} // namespace

GitFetcher::GitFetcher(const AppProfile& profile)
    : m_profile(profile)
{
}

QString GitFetcher::run(const QStringList& arguments, QByteArray& output, const QByteArray& input) const
{
    QProcess git;
    // Only https and file transports: no ext::, ssh or git://. No hooks, no
    // prompt for a password, and checks of each object that comes in. The
    // variables of an outer git (GIT_DIR in a hook) do not reach it.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString& key : env.keys()) {
        if (key.startsWith(QLatin1String("GIT_")))
            env.remove(key);
    }
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    // No system or user configuration: no url.insteadOf, credential helper
    // or fsmonitor of theirs. A proxy comes from the environment.
    env.insert(QStringLiteral("GIT_CONFIG_NOSYSTEM"), QStringLiteral("1"));
    env.insert(QStringLiteral("GIT_CONFIG_GLOBAL"), QStringLiteral("/dev/null"));
    env.insert(QStringLiteral("GIT_PROTOCOL_FROM_USER"), QStringLiteral("0"));
    // No credentials: a source that a package names is fetched as anyone
    // fetches it, never with the user's tokens.
    env.insert(QStringLiteral("GIT_ASKPASS"), QStringLiteral("/bin/false"));
    env.insert(QStringLiteral("SSH_ASKPASS"), QString());
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    git.setProcessEnvironment(env);
    git.setProgram(m_profile.gitProgram);
    git.setArguments(QStringList{QStringLiteral("-c"), QStringLiteral("protocol.allow=never"), QStringLiteral("-c"),
                                 QStringLiteral("protocol.https.allow=always"), QStringLiteral("-c"),
                                 QStringLiteral("protocol.file.allow=always"), QStringLiteral("-c"),
                                 QStringLiteral("core.hooksPath=/dev/null"), QStringLiteral("-c"),
                                 QStringLiteral("transfer.fsckObjects=true"), QStringLiteral("-c"),
                                 QStringLiteral("credential.helper=")}
                     + arguments);
    // A file that git writes, such as the pack of a fetch, stays within the
    // limits of a download and a package.
    const rlim_t fileLimit = rlim_t(m_profile.limits.maxDownloadBytes + m_profile.limits.maxTotalBytes);
    git.setChildProcessModifier([fileLimit] {
        const rlimit limit{fileLimit, fileLimit};
        ::setrlimit(RLIMIT_FSIZE, &limit);
    });
    git.start();
    if (!git.waitForStarted())
        return QStringLiteral("cannot run %1: %2").arg(m_profile.gitProgram, git.errorString());
    if (!input.isEmpty())
        git.write(input);
    git.closeWriteChannel();
    // The output as it comes, within the size of a package and its listing.
    const qint64 outputLimit = m_profile.limits.maxTotalBytes + qint64(m_profile.limits.maxEntries) * 512;
    QDeadlineTimer deadline(std::chrono::seconds(m_profile.limits.timeoutSeconds));
    output.clear();
    while (git.state() != QProcess::NotRunning) {
        if (deadline.hasExpired()) {
            git.kill();
            git.waitForFinished();
            return QStringLiteral("git %1 took longer than %2 seconds")
                .arg(arguments.value(0))
                .arg(m_profile.limits.timeoutSeconds);
        }
        git.waitForReadyRead(int(std::min<qint64>(deadline.remainingTime(), 1000)));
        output += git.readAllStandardOutput();
        if (output.size() > outputLimit) {
            git.kill();
            git.waitForFinished();
            return QStringLiteral("git %1 gave more than %2 bytes").arg(arguments.value(0)).arg(outputLimit);
        }
    }
    output += git.readAllStandardOutput();
    if (git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0) {
        const QString message = QString::fromUtf8(git.readAllStandardError()).trimmed().section(QLatin1Char('\n'), -1);
        return QStringLiteral("git %1 failed: %2").arg(arguments.value(0), message.left(300));
    }
    return {};
}

QString GitFetcher::versions(const Source& source, QList<RemoteVersion>& out) const
{
    out.clear();
    QByteArray output;
    if (const QString why = run({QStringLiteral("ls-remote"), QStringLiteral("--tags"), source.url}, output);
        !why.isEmpty())
        return why;
    // An annotated tag has two lines: the tag object, and the commit that
    // "^{}" peels it to. The commit wins.
    QHash<QString, QString> commits;
    for (const QByteArray& line : output.split('\n')) {
        const QList<QByteArray> fields = line.split('\t');
        if (fields.size() != 2 || !fields[1].startsWith("refs/tags/"))
            continue;
        QString name = QString::fromUtf8(fields[1].mid(int(qstrlen("refs/tags/"))));
        const bool peeled = name.endsWith(QLatin1String("^{}"));
        if (peeled)
            name.chop(3);
        const QString object = QString::fromLatin1(fields[0]);
        if (!Version::fromTag(name) || !objectId(object))
            continue;
        if (peeled || !commits.contains(name))
            commits.insert(name, object);
    }
    for (auto it = commits.cbegin(); it != commits.cend(); ++it)
        out.append({*Version::fromTag(it.key()), it.value()});
    std::sort(out.begin(), out.end(), [](const RemoteVersion& a, const RemoteVersion& b) {
        return a.version < b.version;
    });
    return {};
}

QString GitFetcher::fetch(const Source& source, const Version& version, const QString& expectedCommit,
                          const QString& staging, QString& commit) const
{
    commit.clear();
    if (!expectedCommit.isEmpty() && !objectId(expectedCommit))
        return QStringLiteral("the commit %1 is not a Git object ID").arg(expectedCommit.left(80));
    QTemporaryDir repository(QFileInfo(staging).absolutePath() + QStringLiteral("/git-XXXXXX"));
    if (!repository.isValid())
        return QStringLiteral("cannot make a temporary Git repository");
    const QString dir = repository.path();
    QByteArray output;
    if (const QString why = run({QStringLiteral("init"), QStringLiteral("--bare"), QStringLiteral("-q"), dir}, output);
        !why.isEmpty())
        return why;
    const QString tag = version.tag();
    const QString ref = QStringLiteral("refs/tags/") + tag;
    QString fetched =
        run({QStringLiteral("-C"), dir, QStringLiteral("fetch"), QStringLiteral("-q"), QStringLiteral("--no-tags"),
             QStringLiteral("--depth"), QStringLiteral("1"), source.url, QStringLiteral("+%1:%1").arg(ref)},
            output);
    QString wanted = ref + QStringLiteral("^{commit}");
    if (!fetched.isEmpty()) {
        if (expectedCommit.isEmpty())
            return QStringLiteral("%1 has no tag %2: %3").arg(source.spec, tag, fetched);
        // The tag is gone: the commit that the lock file pins still installs.
        const QString byCommit =
            run({QStringLiteral("-C"), dir, QStringLiteral("fetch"), QStringLiteral("-q"), QStringLiteral("--no-tags"),
                 QStringLiteral("--depth"), QStringLiteral("1"), source.url, expectedCommit},
                output);
        if (!byCommit.isEmpty())
            return QStringLiteral("%1 has neither the tag %2 nor the commit %3: %4")
                .arg(source.spec, tag, expectedCommit, byCommit);
        wanted = expectedCommit + QStringLiteral("^{commit}");
    }
    if (const QString why = run({QStringLiteral("-C"), dir, QStringLiteral("rev-parse"), QStringLiteral("--verify"),
                                 QStringLiteral("-q"), wanted},
                                output);
        !why.isEmpty())
        return QStringLiteral("%1 %2 is not a commit").arg(source.spec, tag);
    commit = QString::fromLatin1(output.trimmed());
    if (!expectedCommit.isEmpty() && commit != expectedCommit)
        return QStringLiteral("the tag %1 of %2 points to %3 now, and the lock file pins %4")
            .arg(tag, source.spec, commit, expectedCommit);

    if (const QString why = run({QStringLiteral("-C"), dir, QStringLiteral("ls-tree"), QStringLiteral("-r"),
                                 QStringLiteral("-z"), QStringLiteral("-l"), QStringLiteral("--full-tree"), commit},
                                output);
        !why.isEmpty())
        return why;
    Staging files(staging, m_profile);
    QList<Blob> blobs;
    QByteArray batch;
    for (const QByteArray& record : output.split('\0')) {
        if (record.isEmpty())
            continue;
        // "<mode> <type> <object> <size>\t<path>"
        const qsizetype tab = record.indexOf('\t');
        const QList<QByteArray> fields = record.left(tab).simplified().split(' ');
        if (tab < 0 || fields.size() != 4)
            return QStringLiteral("git ls-tree gave a line that it cannot read");
        const QString path = QString::fromUtf8(record.mid(tab + 1));
        const QByteArray& mode = fields[0];
        if (mode != "100644" && mode != "100755") {
            // A link (120000) or a submodule (160000): never written.
            if (const QString why = files.countEntry(); !why.isEmpty())
                return why;
            continue;
        }
        bool skip = false;
        // Counted with the sizes of the tree, so a tree past the limits is
        // refused before any blob is read.
        if (const QString why = files.reserve(path, fields[3].toLongLong(), skip); !why.isEmpty())
            return why;
        if (skip)
            continue;
        blobs.append({path, QString::fromLatin1(fields[2]), mode == "100755"});
        batch += fields[2] + '\n';
    }
    if (blobs.isEmpty())
        return QStringLiteral("%1 %2 has no files").arg(source.spec, tag);
    if (const QString why =
            run({QStringLiteral("-C"), dir, QStringLiteral("cat-file"), QStringLiteral("--batch")}, output, batch);
        !why.isEmpty())
        return why;
    // "<object> blob <size>\n<contents>\n" for each object, in order.
    qsizetype at = 0;
    Staging writer(staging, m_profile);
    for (const Blob& blob : std::as_const(blobs)) {
        const qsizetype end = output.indexOf('\n', at);
        const QList<QByteArray> header = output.mid(at, end - at).split(' ');
        if (end < 0 || header.size() != 3 || header[0] != blob.object.toLatin1() || header[1] != "blob")
            return QStringLiteral("git cat-file gave an answer that it cannot read");
        const qsizetype size = header[2].toLongLong();
        if (size < 0 || end + 1 + size > output.size())
            return QStringLiteral("git cat-file gave an answer that it cannot read");
        if (const QString why = writer.add(blob.path, output.mid(end + 1, size), blob.executable); !why.isEmpty())
            return why;
        at = end + 1 + size + 1;
    }
    return {};
}

} // namespace PhosphorPackages

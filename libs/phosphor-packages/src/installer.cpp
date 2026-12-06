// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Fetch.h>
#include <PhosphorPackages/Installer.h>
#include <PhosphorPackages/PackageIndex.h>
#include <PhosphorPackages/Resolver.h>
#include <PhosphorPackages/Store.h>
#include <PhosphorPackages/TreeHash.h>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>

#include <algorithm>
#include <functional>
#include <map>

namespace PhosphorPackages {

namespace {
/// "A", "A and B", "A, B and C".
QString joinNames(const QStringList& names)
{
    if (names.size() < 2)
        return names.join(QString());
    return names.mid(0, names.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + names.last();
}
} // namespace

/// The catalog of real sources. It fetches each version one time into a
/// staging directory of the store, and apply() adopts it from there. A
/// version that the lock file has and the store holds is read from the store.
class FetchCatalog : public Catalog
{
public:
    FetchCatalog(const AppProfile& profile, const Store& store, const Lock& lock)
        : m_profile(profile)
        , m_store(store)
        , m_lock(lock)
        , m_git(profile)
        , m_archives(profile)
    {
    }

    QString versions(const Source& source, QList<Candidate>& out) override
    {
        out.clear();
        const IndexEntry* listed = nullptr;
        if (const QString why = indexEntry(source, listed); !why.isEmpty())
            return why;
        if (source.kind == Source::Kind::Archive) {
            // An archive holds one version: fetch it to know which.
            Candidate c;
            if (const QString why = fetchArchive(source, {}, c); !why.isEmpty())
                return why;
            out.append(c);
            return {};
        }
        QHash<QString, QList<Candidate>>::const_iterator all = m_versions.constFind(source.url);
        if (all == m_versions.cend()) {
            QList<RemoteVersion> remote;
            if (const QString why = m_git.versions(source, remote); !why.isEmpty())
                return why;
            QList<Candidate> tags;
            for (const RemoteVersion& r : std::as_const(remote))
                tags.append({r.version, r.commit, {}, {}, {}});
            all = m_versions.insert(source.url, tags);
        }
        // A source that is held to the index: only the versions that it
        // reviewed, at the commits that it pins. The cache holds every tag,
        // because a source can be held to the index after the cache is filled.
        for (const Candidate& c : *all) {
            if (!listed || listedAt(*listed, source, c))
                out.append(c);
        }
        if (listed && out.isEmpty() && !all->isEmpty())
            return QStringLiteral(
                       "the package index %1 lists no version of %2 that its source tags at the pinned commit")
                .arg(heldIndex(source), listed->id);
        return {};
    }

    QString indexSource(const QString& id, const Source* dependent, const QString& dependentId, QString& spec) override
    {
        spec.clear();
        // A package from index X takes its short dependencies from X only.
        const QString from = dependent ? heldIndex(*dependent) : QString();
        const QString& by = dependentId;
        const auto context = [&](const QString& why) {
            return dependent ? QStringLiteral("%1 requires %2: %3").arg(by, id, why) : why;
        };
        QStringList names;
        if (!from.isEmpty())
            names << from;
        else
            for (const IndexSource& index : m_profile.indexes)
                names << index.name;
        QStringList listing;
        QString failed;
        for (const QString& name : std::as_const(names)) {
            QString why;
            const PackageIndex* index = this->index(name, why);
            if (!index) {
                if (failed.isEmpty())
                    failed = why;
                continue;
            }
            if (index->packages.contains(id))
                listing << name;
        }
        if (names.isEmpty() || !failed.isEmpty()) {
            // An installed package that an index gave keeps its source, also
            // when no index that could give it can be read. A new version of
            // it still fails the check of that index.
            QString why;
            if (keepInstalled(id, from, by, spec, why))
                return why;
            return names.isEmpty() ? Catalog::indexSource(id, dependent, dependentId, spec) : context(failed);
        }
        if (listing.isEmpty())
            return !from.isEmpty()
                ? QStringLiteral("%1 requires %2, which the package index %3 does not list").arg(by, id, from)
                : dependent ? QStringLiteral("%1 requires %2, which is in no package index").arg(by, id)
                            : QStringLiteral("%1 is in no package index").arg(id);
        if (listing.size() > 1) {
            // The index of the lock file, else the user must choose. A hold
            // of this plan does not choose: the result would depend on the
            // order of the requirements.
            const QString locked = m_lock.packages.value(id).index;
            if (!listing.contains(locked))
                return dependent
                    ? QStringLiteral("%1 requires %2, which is in the package indexes %3. Add NAME/%2 to choose one")
                          .arg(by, id, joinNames(listing))
                    : QStringLiteral("%1 is in the package indexes %2. Add NAME/%1 to choose one")
                          .arg(id, joinNames(listing));
            listing = {locked};
        }
        return takeFrom(listing.first(), id, by, spec);
    }

    /// The source of @p id in the package index @p name, for `NAME/ID`.
    QString indexSourceIn(const QString& name, const QString& id, QString& spec)
    {
        spec.clear();
        if (!hasIndex(name))
            return QStringLiteral("the package index %1 is not set up").arg(name);
        QString why;
        const PackageIndex* index = this->index(name, why);
        if (!index) {
            QString held;
            return keepInstalled(id, name, {}, spec, held) ? held : why;
        }
        if (!index->packages.contains(id))
            return QStringLiteral("%1 is not in the package index %2").arg(id, name);
        return takeFrom(name, id, {}, spec);
    }

    /// Holds @p source of @p id to the package index @p index for
    /// @p dependent (empty: the user): its versions are those that the
    /// index lists, with the files that it pins. A hold from the lock file
    /// gives way. A hold of this plan to another index is refused, so the
    /// order of the requirements never chooses the pins.
    QString hold(const Source& source, const QString& index, const QString& id, const QString& dependent)
    {
        const QString key = PackageIndex::sourceKey(source);
        const auto it = m_held.constFind(key);
        if (it != m_held.cend() && !it->seeded) {
            if (it->index == index)
                return {};
            const auto who = [](const QString& by) {
                return by.isEmpty() ? QStringLiteral("the user") : by;
            };
            return QStringLiteral(
                       "%1 needs %2 from the package index %3, and %4 needs it from the package index %5. One plan "
                       "takes a source from one index only")
                .arg(who(it->dependent), id, it->index, who(dependent), index);
        }
        m_held.insert(key, {index, id, dependent, false});
        return {};
    }
    /// Holds @p source of the installed @p id to the package index of its
    /// lock entry, until a hold of this plan replaces it.
    void holdInstalled(const Source& source, const QString& index, const QString& id)
    {
        m_held.insert(PackageIndex::sourceKey(source), {index, id, {}, true});
    }
    /// The package index that @p source is held to, else empty.
    QString heldIndex(const Source& source) const
    {
        return m_held.value(PackageIndex::sourceKey(source)).index;
    }
    /// @p loader gives the package index of this plan with a name, else
    /// nullptr when the profile has no index with that name.
    void setIndexLoader(std::function<const LoadedIndex*(const QString&)> loader)
    {
        m_loadIndex = std::move(loader);
    }

    QString manifest(const Source& source, Candidate& candidate, Manifest& out) override
    {
        const IndexEntry* listed = nullptr;
        if (const QString why = indexEntry(source, listed); !why.isEmpty())
            return why;
        if (const QString why = fetch(source, candidate); !why.isEmpty())
            return why;
        // The files must be those that the index reviewed.
        if (const QString why = checkPin(listed, source, candidate); !why.isEmpty())
            return why;
        if (const QString why = Manifest::read(candidate.directory, m_profile, out); !why.isEmpty())
            return why;
        if (listed) {
            if (out.kind != listed->kind)
                return QStringLiteral("%1 %2 declares the kind %3, and the package index %4 lists the kind %5")
                    .arg(listed->id, candidate.version.toString(), Manifest::kindName(out.kind), heldIndex(source),
                         Manifest::kindName(listed->kind));
            if (out.permissions.keys() != listed->versions.value(candidate.version).permissions)
                return QStringLiteral("the permissions of %1 %2 are not those that the package index %3 lists")
                    .arg(listed->id, candidate.version.toString(), heldIndex(source));
        }
        return {};
    }

    /// Fetches the files of @p candidate when it has none, with no check
    /// against the index.
    QString fetch(const Source& source, Candidate& candidate)
    {
        if (!candidate.directory.isEmpty())
            return {};
        return source.kind == Source::Kind::Archive ? fetchArchive(source, candidate.archiveSha256, candidate)
                                                    : fetchGit(source, candidate);
    }

    /// For a source that is held to the index: whether the index lists
    /// @p candidate, at the commit or archive and the tree that it pins.
    QString checkListed(const Source& source, const Candidate& candidate) const
    {
        const IndexEntry* listed = nullptr;
        if (const QString why = indexEntry(source, listed); !why.isEmpty())
            return why;
        return checkPin(listed, source, candidate);
    }

    /// Fetches the version that @p entry pins. Its tree must match.
    QString fetchPinned(const LockEntry& entry, Candidate& out)
    {
        QString why;
        const auto source = Source::parse(entry.source, &why);
        if (!source)
            return why;
        out = {entry.version, entry.commit, entry.archiveSha256, {}, {}};
        // Fetched again, not from a fetch of this session that found other files.
        why = source->kind == Source::Kind::Archive ? fetchArchive(*source, entry.archiveSha256, out, true)
                                                    : fetchGit(*source, out, true);
        if (!why.isEmpty())
            return why;
        if (out.tree != entry.tree)
            return QStringLiteral("the files of %1 %2 from %3 hash to %4 now, and the lock file pins %5")
                .arg(entry.id, entry.version.toString(), entry.source, out.tree, entry.tree);
        return {};
    }

private:
    struct Hold
    {
        QString index;
        QString id;
        QString dependent; ///< the package that asked for the hold; empty: the user
        bool seeded = false; ///< from the lock file
    };

    bool hasIndex(const QString& name) const
    {
        return std::any_of(m_profile.indexes.cbegin(), m_profile.indexes.cend(), [&](const IndexSource& index) {
            return index.name == name;
        });
    }

    /// The package index @p name of this plan, else nullptr and @p why.
    const PackageIndex* index(const QString& name, QString& why) const
    {
        const LoadedIndex* loaded = m_loadIndex ? m_loadIndex(name) : nullptr;
        if (!loaded) {
            why = QStringLiteral("the package index %1 is not set up").arg(name);
            return nullptr;
        }
        why = loaded->error;
        return why.isEmpty() ? &loaded->index : nullptr;
    }

    /// The source of @p id from the package index @p name, which lists it,
    /// for @p dependent.
    QString takeFrom(const QString& name, const QString& id, const QString& dependent, QString& spec)
    {
        QString why;
        spec = index(name, why)->packages.value(id).source;
        if (const auto source = Source::parse(spec))
            return hold(*source, name, id, dependent);
        return {};
    }

    /// The source of the installed @p id that an index gave (the index
    /// @p from, when it is not empty), held to that index for @p dependent.
    /// @p why is the reason that the hold is refused.
    bool keepInstalled(const QString& id, const QString& from, const QString& dependent, QString& spec, QString& why)
    {
        why.clear();
        const auto installed = m_lock.packages.constFind(id);
        if (installed == m_lock.packages.cend() || installed->index.isEmpty()
            || (!from.isEmpty() && installed->index != from))
            return false;
        spec = installed->source;
        if (const auto source = Source::parse(spec))
            why = hold(*source, installed->index, id, dependent);
        return true;
    }

    /// The entry of @p source when the source is held to an index. A
    /// source that is held to an index fails closed: with no index of that
    /// name, an index that cannot be read, or no entry for it.
    QString indexEntry(const Source& source, const IndexEntry*& out) const
    {
        out = nullptr;
        const auto held = m_held.constFind(PackageIndex::sourceKey(source));
        if (held == m_held.cend())
            return {};
        if (!hasIndex(held->index))
            return QStringLiteral(
                       "%2 comes from the package index %1, which is not set up. Add the index again, or "
                       "remove %2")
                .arg(held->index, held->id);
        QString why;
        const PackageIndex* index = this->index(held->index, why);
        if (!index)
            return QStringLiteral("cannot check %1 against the package index %2: %3")
                .arg(source.spec, held->index, why);
        out = index->entryFor(source);
        if (!out)
            return QStringLiteral("the package index %1 no longer lists %2").arg(held->index, source.spec);
        return {};
    }

    static bool listedAt(const IndexEntry& entry, const Source& source, const Candidate& c)
    {
        const auto pin = entry.versions.constFind(c.version);
        return pin != entry.versions.cend()
            && (source.kind == Source::Kind::Git ? pin->commit == c.commit : pin->archiveSha256 == c.archiveSha256);
    }

    QString checkPin(const IndexEntry* listed, const Source& source, const Candidate& c) const
    {
        if (listed && (!listedAt(*listed, source, c) || listed->versions.value(c.version).tree != c.tree))
            return QStringLiteral("the files of %1 %2 do not match the package index %3")
                .arg(listed->id, c.version.toString(), heldIndex(source));
        return {};
    }

    QString finish(const QString& staging, Candidate& c)
    {
        Tree tree;
        if (const QString why = Tree::compute(staging, m_profile.limits, tree); !why.isEmpty()) {
            removeTree(staging);
            return why;
        }
        c.tree = tree.hash;
        c.directory = staging;
        return {};
    }

    /// @p fresh fetches again, past the cache and the store.
    QString fetchGit(const Source& source, Candidate& c, bool fresh = false)
    {
        const QString key = source.url + QLatin1Char(' ') + c.version.toString() + QLatin1Char(' ') + c.commit;
        if (const auto it = m_fetched.constFind(key); !fresh && it != m_fetched.cend()) {
            c = *it;
            return {};
        }
        // The version that the lock pins and the store holds needs no fetch.
        for (const LockEntry& entry : m_lock.packages) {
            if (fresh)
                break;
            if (entry.commit == c.commit && !c.commit.isEmpty() && Source::parse(entry.source)
                && Source::parse(entry.source)->sameAs(source) && m_store.verify(entry).isEmpty()) {
                c.tree = entry.tree;
                c.directory = m_store.directory(entry.id, entry.tree);
                m_fetched.insert(key, c);
                return {};
            }
        }
        const QString staging = m_store.makeStaging();
        if (staging.isEmpty())
            return QStringLiteral("cannot make a staging directory in %1").arg(m_profile.storeDir);
        QString commit;
        if (const QString why = m_git.fetch(source, c.version, c.commit, staging, commit); !why.isEmpty()) {
            removeTree(staging);
            return why;
        }
        c.commit = commit;
        if (const QString why = finish(staging, c); !why.isEmpty())
            return why;
        m_fetched.insert(key, c);
        return {};
    }

    QString fetchArchive(const Source& source, const QString& expected, Candidate& c, bool fresh = false)
    {
        const QString key = source.url + QLatin1Char(' ') + expected;
        if (const auto it = m_fetched.constFind(key); !fresh && it != m_fetched.cend()) {
            c = *it;
            return {};
        }
        const QString staging = m_store.makeStaging();
        if (staging.isEmpty())
            return QStringLiteral("cannot make a staging directory in %1").arg(m_profile.storeDir);
        QString sha;
        if (const QString why = m_archives.fetch(source, expected, staging, sha); !why.isEmpty()) {
            removeTree(staging);
            return why;
        }
        c.archiveSha256 = sha;
        if (const QString why = finish(staging, c); !why.isEmpty())
            return why;
        Manifest manifest;
        if (const QString why = Manifest::read(staging, m_profile, manifest); !why.isEmpty()) {
            removeTree(staging);
            return why;
        }
        c.version = manifest.version;
        m_fetched.insert(key, c);
        return {};
    }

    const AppProfile& m_profile;
    const Store& m_store;
    const Lock& m_lock;
    GitFetcher m_git;
    ArchiveFetcher m_archives;
    QHash<QString, QList<Candidate>> m_versions;
    QHash<QString, Candidate> m_fetched;
    std::function<const LoadedIndex*(const QString&)> m_loadIndex;
    /// The package index that each source is held to, by its sourceKey().
    QHash<QString, Hold> m_held;
};

namespace {
LockEntry lockEntry(const Resolved& r)
{
    LockEntry e;
    e.id = r.id;
    e.version = r.candidate.version;
    e.kind = r.manifest.kind;
    e.source = r.source.spec;
    if (r.source.kind == Source::Kind::Git)
        e.commit = r.candidate.commit;
    else
        e.archiveSha256 = r.candidate.archiveSha256;
    e.tree = r.candidate.tree;
    e.range = r.range;
    e.requiredBy = r.requiredBy;
    return e;
}
} // namespace

struct Installer::Private
{
    explicit Private(AppProfile p)
        : profile(normalized(std::move(p)))
        , store(profile)
    {
    }
    /// One spelling of each directory, as Store has them.
    static AppProfile normalized(AppProfile p)
    {
        if (QDir::isAbsolutePath(p.storeDir))
            p.storeDir = QDir::cleanPath(p.storeDir);
        if (QDir::isAbsolutePath(p.linkDir))
            p.linkDir = QDir::cleanPath(p.linkDir);
        return p;
    }

    AppProfile profile;
    Store store;
    Lock lock;
    std::unique_ptr<QLockFile> storeLock;
    /// The package indexes of this plan, each read on its first use. A
    /// node-based map: the catalog keeps pointers into it during a call.
    std::map<QString, LoadedIndex> indexes;
    std::unique_ptr<FetchCatalog> catalog;

    /// The index @p name of this plan, else nullptr when the profile has no
    /// index with that name.
    const LoadedIndex* loadIndex(const QString& name)
    {
        auto it = indexes.find(name);
        if (it == indexes.end()) {
            const auto source =
                std::find_if(profile.indexes.cbegin(), profile.indexes.cend(), [&](const IndexSource& index) {
                    return index.name == name;
                });
            if (source == profile.indexes.cend())
                return nullptr;
            LoadedIndex loaded;
            loaded.name = name;
            loaded.error = PackageIndex::load(profile, *source, loaded.index, loaded.offline);
            it = indexes.emplace(name, loaded).first;
        }
        return &it->second;
    }

    bool hasIndex(const QString& name) const
    {
        return std::any_of(profile.indexes.cbegin(), profile.indexes.cend(), [&](const IndexSource& index) {
            return index.name == name;
        });
    }

    /// The names of the indexes whose copy this plan read, in the order of
    /// the profile.
    QStringList offlineIndexes() const
    {
        QStringList out;
        for (const IndexSource& source : profile.indexes) {
            const auto it = indexes.find(source.name);
            if (it != indexes.cend() && it->second.error.isEmpty() && it->second.offline)
                out << source.name;
        }
        return out;
    }

    FetchCatalog& fetcher()
    {
        if (!catalog)
            catalog = makeCatalog(std::nullopt);
        return *catalog;
    }

    /// A new catalog and index for a plan: each plan asks the sources and
    /// the index again. A lock entry that the index gave keeps its source
    /// held to the index, except @p leaving, an explicit source of an add.
    void newCatalog(const std::optional<Source>& leaving = std::nullopt)
    {
        indexes.clear();
        catalog = makeCatalog(leaving);
    }

    std::unique_ptr<FetchCatalog> makeCatalog(const std::optional<Source>& leaving)
    {
        auto made = std::make_unique<FetchCatalog>(profile, store, lock);
        made->setIndexLoader([this](const QString& name) {
            return loadIndex(name);
        });
        for (const LockEntry& entry : lock.packages) {
            const auto source = Source::parse(entry.source);
            if (!entry.index.isEmpty() && source && !(leaving && leaving->sameAs(*source)))
                made->holdInstalled(*source, entry.index, entry.id);
        }
        return made;
    }

    /// The installed packages as resolved choices, from the store.
    QMap<QString, Resolved> seed(const QStringList& except) const
    {
        QMap<QString, Resolved> out;
        for (const LockEntry& entry : lock.packages) {
            if (except.contains(entry.id))
                continue;
            const auto source = Source::parse(entry.source);
            Manifest manifest;
            const QString directory = store.directory(entry.id, entry.tree);
            // A package that is not in the store, or changed there, is chosen
            // again, from its source.
            if (!source || !store.verify(entry).isEmpty() || !Manifest::read(directory, profile, manifest).isEmpty())
                continue;
            out.insert(entry.id,
                       Resolved{entry.id, *source,
                                Candidate{entry.version, entry.commit, entry.archiveSha256, entry.tree, directory},
                                manifest, entry.requiredBy, entry.range});
        }
        return out;
    }

    QList<Requirement> roots(const QString& except) const
    {
        QList<Requirement> out;
        for (const LockEntry& entry : lock.packages) {
            if (entry.direct() && entry.id != except)
                out.append({entry.id, entry.source, *VersionRange::parse(entry.range), {}});
        }
        return out;
    }

    QString plan(const QList<Requirement>& roots, const QMap<QString, Resolved>& seed, Plan& out)
    {
        QMap<QString, Resolved> resolved;
        if (const QString why = resolve(roots, fetcher(), seed, profile.limits.maxPackages, resolved); !why.isEmpty())
            return why;
        // A version that the resolver kept from the installed packages, or
        // chose before its source was held to the index, is checked here.
        for (const Resolved& r : std::as_const(resolved)) {
            const QString held = fetcher().heldIndex(r.source);
            if (held.isEmpty())
                continue;
            // A lock entry that this index gave was checked when it was
            // added. It needs no index while it does not change.
            const auto before = lock.packages.constFind(r.id);
            const LockEntry after = lockEntry(r);
            const auto from = before == lock.packages.cend() ? std::nullopt : Source::parse(before->source);
            if (from && before->index == held && from->sameAs(r.source) && before->version == after.version
                && before->commit == after.commit && before->archiveSha256 == after.archiveSha256
                && before->tree == after.tree)
                continue;
            if (const QString why = fetcher().checkListed(r.source, r.candidate); !why.isEmpty())
                return QStringLiteral("%1 %2: %3").arg(r.id, r.candidate.version.toString(), why);
        }
        out = {};
        out.offlineIndexes = offlineIndexes();
        for (const Resolved& r : std::as_const(resolved)) {
            LockEntry entry = lockEntry(r);
            entry.index = fetcher().heldIndex(r.source);
            out.next.packages.insert(r.id, entry);
        }
        for (const Resolved& r : std::as_const(resolved)) {
            const auto before = lock.packages.constFind(r.id);
            const LockEntry after = out.next.packages.value(r.id);
            if (before == lock.packages.cend())
                out.changes.append({r.id, std::nullopt, after, r.manifest});
            else if (*before != after)
                out.changes.append({r.id, *before, after, r.manifest});
        }
        for (const LockEntry& entry : lock.packages) {
            if (!resolved.contains(entry.id))
                out.changes.append({entry.id, entry, std::nullopt, {}});
        }
        // A plan that changes nothing keeps the point that a rollback goes to.
        out.next.previous = out.changes.isEmpty() ? lock.previous : lock.packages;
        out.next.hasPrevious = out.changes.isEmpty() ? lock.hasPrevious : true;
        return {};
    }

    /// @p ids and the libraries that only they require, also through other
    /// libraries: what an update of @p ids moves.
    QStringList closure(const QStringList& ids) const
    {
        QStringList out = ids;
        for (bool grew = true; grew;) {
            grew = false;
            for (const LockEntry& entry : lock.packages) {
                if (out.contains(entry.id) || entry.direct() || entry.requiredBy.isEmpty())
                    continue;
                if (std::all_of(entry.requiredBy.cbegin(), entry.requiredBy.cend(), [&](const QString& by) {
                        return out.contains(by);
                    })) {
                    out << entry.id;
                    grew = true;
                }
            }
        }
        return out;
    }
};

Installer::Installer(AppProfile profile)
    : d(std::make_unique<Private>(std::move(profile)))
{
}

Installer::~Installer()
{
    // The staging directories of fetches that no plan used.
    if (d->storeLock)
        removeTree(d->profile.storeDir + QStringLiteral("/.staging"));
}

QString Installer::open()
{
    if (d->storeLock)
        return {};
    QStringList names;
    QHash<QString, QString> caches;
    for (const IndexSource& index : std::as_const(d->profile.indexes)) {
        if (!isIndexName(index.name))
            return QStringLiteral(
                       "\"%1\" is not a valid package index name. A name has 1 to 32 of a-z, 0-9 and -, and "
                       "does not start with -")
                .arg(index.name.left(64));
        if (names.contains(index.name))
            return QStringLiteral("two package indexes have the name %1").arg(index.name);
        names << index.name;
        if (!index.url.startsWith(QLatin1String("https://")) && !index.url.startsWith(QLatin1String("file:")))
            return QStringLiteral("the URL of the package index %1 is not an https or file URL").arg(index.name);
        if (index.cache.isEmpty())
            continue;
        const QString cache = QDir::cleanPath(QFileInfo(index.cache).absoluteFilePath());
        if (const auto twin = caches.constFind(cache); twin != caches.cend())
            return QStringLiteral("the package indexes %1 and %2 have one copy file, %3. Each index needs its own")
                .arg(*twin, index.name, cache);
        caches.insert(cache, index.name);
    }
    if (!QDir::isAbsolutePath(d->profile.storeDir) || !QDir::isAbsolutePath(d->profile.linkDir)
        || !QDir::isAbsolutePath(d->profile.lockFile))
        return QStringLiteral("the installer needs an absolute store directory, link directory and lock file");
    if (!QDir().mkpath(d->profile.storeDir))
        return QStringLiteral("cannot make %1").arg(d->profile.storeDir);
    d->storeLock = std::make_unique<QLockFile>(d->profile.storeDir + QStringLiteral("/.lock"));
    d->storeLock->setStaleLockTime(0);
    if (!d->storeLock->tryLock(2000)) {
        d->storeLock.reset();
        return QStringLiteral("another installer is running");
    }
    // An installer that cannot read the lock file stays closed: a plan from
    // a part of it would drop the other packages, and prune their files.
    if (const QString why = Lock::read(d->profile.lockFile, d->lock); !why.isEmpty()) {
        d->storeLock.reset();
        d->lock = {};
        return why;
    }
    return {};
}

const Lock& Installer::lock() const
{
    return d->lock;
}

QString Installer::planAdd(const QString& spec, const QString& rangeText, bool replace, Plan& out)
{
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    QString why;
    // A package ID alone names an entry of a package index, and NAME/ID an
    // entry of the index NAME. A source always has a ':'.
    QString given = spec;
    QString id = spec;
    QString indexName;
    if (!spec.contains(QLatin1Char(':'))) {
        const qsizetype slash = spec.indexOf(QLatin1Char('/'));
        if (slash >= 0) {
            indexName = spec.left(slash);
            id = spec.mid(slash + 1);
            if (!isIndexName(indexName) || !isPackageId(id))
                return QStringLiteral("%1 is not a source, a package ID or NAME/ID").arg(spec.left(128));
        }
    }
    const bool byName = !indexName.isEmpty() || (isPackageId(spec) && !Source::parse(spec));
    std::optional<Source> source;
    if (byName) {
        // Each plan asks the sources and the indexes again: a tag can come
        // between two plans.
        d->newCatalog();
        const QString failed = indexName.isEmpty() ? d->fetcher().indexSource(id, nullptr, {}, given)
                                                   : d->fetcher().indexSourceIn(indexName, id, given);
        if (!failed.isEmpty())
            return failed;
        source = Source::parse(given, &why);
    } else {
        source = Source::parse(spec, &why);
        // An explicit source can leave the index: an index holds it only
        // when it gives the source again in this plan.
        d->newCatalog(source);
    }
    if (!source)
        return why;
    const auto range = VersionRange::parse(rangeText.isEmpty() ? QStringLiteral("*") : rangeText, &why);
    if (!range)
        return why;
    // The ID is in the manifest of the version to install.
    QList<Candidate> candidates;
    if (const QString failed = d->fetcher().versions(*source, candidates); !failed.isEmpty())
        return failed;
    std::optional<Candidate> best;
    for (const Candidate& c : std::as_const(candidates)) {
        if (range->contains(c.version) && (!best || c.version > best->version))
            best = c;
    }
    if (!best)
        return candidates.isEmpty() ? QStringLiteral("%1 has no version tag vX.Y.Z").arg(spec)
                                    : QStringLiteral("no version of %1 is in %2").arg(spec, range->toString());
    Manifest manifest;
    if (const QString failed = d->fetcher().manifest(*source, *best, manifest); !failed.isEmpty())
        return failed;
    if (byName && manifest.id != id)
        return QStringLiteral("the package index %1 names %2, but its source holds %3")
            .arg(d->fetcher().heldIndex(*source), id, manifest.id);
    // Another source for an installed ID takes over its approvals and its
    // state in the app: only on the user's explicit word.
    if (const auto installed = d->lock.packages.constFind(manifest.id); installed != d->lock.packages.cend()) {
        const auto from = Source::parse(installed->source);
        const QString toIndex = d->fetcher().heldIndex(*source);
        if (!replace && from && from->sameAs(*source) && !installed->index.isEmpty() && !toIndex.isEmpty()
            && installed->index != toIndex)
            return QStringLiteral(
                       "%1 is installed from the package index %2. Replace it to take it from the package "
                       "index %3")
                .arg(manifest.id, installed->index, toIndex);
        if (!replace && (!from || !from->sameAs(*source)))
            return QStringLiteral(
                       "%1 holds the package %2, which is installed from %3 already. Remove that package "
                       "first, or replace it")
                .arg(source->spec, manifest.id, installed->source);
    }
    QList<Requirement> roots = d->roots(manifest.id);
    roots.append({manifest.id, given, *range, {}});
    return d->plan(roots, d->seed({manifest.id}), out);
}

QString Installer::planUpdate(const QStringList& ids, Plan& out)
{
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    // Each plan asks the sources and the index again: a tag can come between
    // two plans.
    d->newCatalog();
    for (const QString& id : ids) {
        if (!d->lock.packages.contains(id) || !d->lock.packages.value(id).direct())
            return QStringLiteral("%1 is not a package that was added").arg(id);
    }
    // An update of every package keeps those whose index left the profile:
    // they cannot be checked, and the others still move.
    QStringList except;
    if (ids.isEmpty()) {
        for (const LockEntry& entry : std::as_const(d->lock.packages)) {
            if (entry.index.isEmpty() || d->hasIndex(entry.index))
                except << entry.id;
        }
    } else {
        except = d->closure(ids);
    }
    return d->plan(d->roots({}), d->seed(except), out);
}

QString Installer::planRemove(const QString& id, Plan& out)
{
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    // Each plan asks the sources and the index again: a tag can come between
    // two plans.
    d->newCatalog();
    const auto it = d->lock.packages.constFind(id);
    if (it == d->lock.packages.cend() || !it->direct())
        return QStringLiteral("%1 is not a package that was added").arg(id);
    if (const QString why = d->plan(d->roots(id), d->seed({}), out); !why.isEmpty())
        return why;
    if (out.next.packages.contains(id))
        return QStringLiteral("%1 stays, because %2 requires it")
            .arg(id, out.next.packages.value(id).requiredBy.join(QStringLiteral(", ")));
    return {};
}

QString Installer::planRollback(Plan& out)
{
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    // Each plan asks the sources and the index again: a tag can come between
    // two plans.
    d->newCatalog();
    if (!d->lock.hasPrevious)
        return QStringLiteral("there is no change to roll back");
    out = {};
    out.next.packages = d->lock.previous;
    out.next.previous = d->lock.packages;
    out.next.hasPrevious = true;
    QStringList ids = d->lock.packages.keys() + d->lock.previous.keys();
    ids.removeDuplicates();
    for (const QString& id : std::as_const(ids)) {
        const auto before = d->lock.packages.constFind(id);
        const auto after = out.next.packages.constFind(id);
        Change change{id, std::nullopt, std::nullopt, {}};
        if (before != d->lock.packages.cend())
            change.before = *before;
        if (after != out.next.packages.cend()) {
            change.after = *after;
            // The manifest that the app asks about. A version that is not in
            // the store any more is fetched at its pin.
            QString why = Manifest::read(d->store.directory(id, after->tree), d->profile, change.manifest);
            if (!why.isEmpty()) {
                Candidate pinned;
                why = d->fetcher().fetchPinned(*after, pinned);
                if (why.isEmpty())
                    why = Manifest::read(pinned.directory, d->profile, change.manifest);
            }
            if (!why.isEmpty())
                return QStringLiteral("%1 %2: %3").arg(id, after->version.toString(), why);
        }
        if (change.before != change.after)
            out.changes.append(change);
    }
    return {};
}

QString Installer::apply(const Plan& plan)
{
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    // Every file first: the lock file names only packages that the store holds.
    for (const LockEntry& entry : plan.next.packages) {
        if (d->store.verify(entry).isEmpty())
            continue;
        Candidate c{entry.version, entry.commit, entry.archiveSha256, {}, {}};
        QString why;
        const auto source = Source::parse(entry.source, &why);
        if (!source)
            return why;
        // The fetch that the plan made, else a fetch at the pin. The plan
        // checked it against the package index.
        Manifest manifest;
        why = d->fetcher().fetch(*source, c);
        if (why.isEmpty())
            why = Manifest::read(c.directory, d->profile, manifest);
        if (why.isEmpty() && c.tree != entry.tree)
            why = d->fetcher().fetchPinned(entry, c);
        if (!why.isEmpty())
            return QStringLiteral("%1: %2").arg(entry.id, why);
        if (c.directory != d->store.directory(entry.id, entry.tree)) {
            if (const QString failed = d->store.adopt(c.directory, entry.id, entry.tree); !failed.isEmpty())
                return QStringLiteral("%1: %2").arg(entry.id, failed);
        }
    }
    if (const QString why = plan.next.write(d->profile.lockFile); !why.isEmpty())
        return why;
    d->lock = plan.next;
    d->catalog.reset();
    const QStringList problems = d->store.link(d->lock);
    d->store.prune(d->lock);
    return problems.join(QLatin1Char('\n'));
}

QString Installer::sync(QStringList& fetched)
{
    fetched.clear();
    if (!d->storeLock)
        return QStringLiteral("the installer is not open");
    for (const LockEntry& entry : std::as_const(d->lock.packages)) {
        if (d->store.verify(entry).isEmpty())
            continue;
        Candidate c;
        if (const QString why = d->fetcher().fetchPinned(entry, c); !why.isEmpty())
            return QStringLiteral("%1: %2").arg(entry.id, why);
        if (const QString why = d->store.adopt(c.directory, entry.id, entry.tree); !why.isEmpty())
            return QStringLiteral("%1: %2").arg(entry.id, why);
        fetched.append(entry.id);
    }
    d->catalog.reset();
    const QStringList problems = d->store.link(d->lock);
    d->store.prune(d->lock);
    return problems.join(QLatin1Char('\n'));
}

QList<LoadedIndex> Installer::loadIndexes()
{
    d->indexes.clear();
    QList<LoadedIndex> out;
    for (const IndexSource& index : std::as_const(d->profile.indexes))
        out.append(*d->loadIndex(index.name));
    return out;
}

QStringList Installer::verify() const
{
    QStringList problems;
    for (const LockEntry& entry : std::as_const(d->lock.packages)) {
        if (const QString why = d->store.verify(entry); !why.isEmpty())
            problems << why;
        if (entry.kind == Manifest::Kind::Library)
            continue;
        const QString linkPath = d->profile.linkDir + QLatin1Char('/') + entry.id;
        if (QFileInfo(linkPath).symLinkTarget() != d->store.directory(entry.id, entry.tree))
            problems << QStringLiteral("%1 does not point to %2 %3 in the store")
                            .arg(linkPath, entry.id, entry.version.toString());
    }
    return problems;
}

} // namespace PhosphorPackages

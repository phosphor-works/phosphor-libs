<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# phosphor-packages

phosphor-packages installs the script packages of an app. It is for apps that load packages of Luau, GLSL and data
files, and that let the user install them from a Git repository or an archive.

## Responsibility

The library owns what every app needs to install a package and to trust it again at each load:

| Part | What it does |
| --- | --- |
| Manifests | Reads the fields of `package.json` that the installer needs: the ID, the version, the kind (`package` or `library`), the API version, the permissions and the dependencies. The app reads the other fields itself. |
| Versions | `MAJOR.MINOR.PATCH` versions and the ranges that a dependency gives (`^0.3`, `~1.2.3`, `>=1.0.0 <2.0.0`). |
| The tree hash | One SHA-256 hash of the files of a package. The lock file pins it, and the app checks it again at each load. |
| The lock file | `packages.lock.json`: each installed package with its version, its source, its commit or archive hash and its tree hash, and the packages before the last change. |
| The store | One read-only directory for each version of each package, and a link in the package directory of the app to the version in use. |
| Sources and fetch | `gh:OWNER/REPOSITORY`, `git+https://` and `git+file://` Git sources, whose versions are tags `vX.Y.Z`, and `https://` and `file://` tar and zip archives. Git runs as a program with no work tree, no user configuration, no credentials and only the `https` and `file` transports. libarchive unpacks archives with its built-in filters. Each file goes through the checks of a package before it is written. |
| Resolution | One version and one source for each ID, in every range that asks for it. An installed version stays while it is in every range. A dependency is a library, and a package from the network cannot name a local file as a source. |
| The installer | Add, update, remove, roll back, sync from the lock file with no network when the store holds every version, and verify. Each operation is a plan that the app shows to the user before it applies it. One installer at a time locks the store. |
| The package indexes | Reviewed `index.json` files of packages, with the source and the pinned versions of each. The app gives a list of indexes, each with a name. A package ID that one index lists installs by its ID. When several indexes list it, `NAME/ID` chooses one. A short dependency `"id": "^0.3"` of a package from an index resolves through that index only. Of another package, it resolves through the one index that lists it, or through the index of its lock entry. One plan takes each source from one index. Only the versions that an index lists install, and their files must match its pins. The lock file records the index of each package, and an update stays on it. A move to another index needs a replace. Each index keeps a copy of its last good read for offline use, in its own file, with the URL that it came from. |

The app owns its profile (AppProfile): its name, the API version of its scripts, its permission names, the file
suffixes of its code, and its directories. The library names no app. The app also owns the questions to the user about
permissions, and the load of a package.

## Key types

| Type | Header | Purpose |
| --- | --- | --- |
| `AppProfile`, `Limits` | `AppProfile.h` | What the app passes in, and the limits of a package. `checkFile()` decides if a package can hold a file. |
| `Version`, `VersionRange` | `Version.h` | A version and a range of versions |
| `Manifest`, `Dependency` | `Manifest.h` | The fields of `package.json` that the installer reads |
| `Tree`, `TreeFile` | `TreeHash.h` | The tree hash of a directory, with the SHA-256 of each file |
| `Lock`, `LockEntry` | `LockFile.h` | `packages.lock.json` |
| `Store` | `Store.h` | The store directories, their checks, and the links |
| `Source` | `Source.h` | A source spec and the URL that it fetches |
| `Staging`, `GitFetcher`, `ArchiveFetcher`, `RemoteVersion` | `Fetch.h` | The checks of fetched files, and the fetchers of Git sources and archives |
| `resolve()`, `Catalog`, `Requirement`, `Candidate`, `Resolved` | `Resolver.h` | The choice of one version for each ID |
| `Installer`, `Plan`, `Change`, `LoadedIndex` | `Installer.h` | The operations on the lock file, the store and the links |
| `IndexSource` | `AppProfile.h` | One package index of the profile: its name, its URL and the file of its copy |
| `PackageIndex`, `IndexEntry`, `IndexVersion` | `PackageIndex.h` | One package index, its copy for offline use, and its search |

## Use

```cpp
#include <PhosphorPackages/Store.h>
#include <PhosphorPackages/TreeHash.h>

PhosphorPackages::AppProfile profile;
profile.appName = QStringLiteral("example");
profile.apiVersion = 1;
profile.permissionNames = {QStringLiteral("files.read")};
profile.codeSuffixes = {QStringLiteral(".luau"), QStringLiteral(".glsl")};
profile.storeDir = dataDir + QStringLiteral("/package-store");
profile.linkDir = dataDir + QStringLiteral("/packages");
profile.lockFile = configDir + QStringLiteral("/packages.lock.json");
// Optional: the package indexes, in the user's order.
profile.indexes = {{QStringLiteral("main"), QStringLiteral("https://packages.example.org/index.json"),
                    cacheDir + QStringLiteral("/index-main.json")}};

// A command of the app: plan, show the plan and ask, then apply.
PhosphorPackages::Installer installer(profile);
PhosphorPackages::Plan plan;
QString problem = installer.open();
if (problem.isEmpty())
    problem = installer.planAdd(QStringLiteral("gh:alice/fmt"), QStringLiteral("^0.3"), false, plan);
// ... show plan.changes and the permissions of each change.manifest, and ask ...
if (problem.isEmpty())
    problem = installer.apply(plan);

// At each load of an installed package: its files must still hash to the pin.
PhosphorPackages::Lock lock;
PhosphorPackages::Lock::read(profile.lockFile, lock);
const PhosphorPackages::Store store(profile);
const QString changed = store.verify(lock.packages.value(QStringLiteral("tool")));
```

The phosphor-libs tree builds this library only when `PHOSPHOR_LIBS_PACKAGES` is on. It is on at the top level and
off as a subproject, so an app that installs packages sets it to `ON` before it adds the tree.

## The tree hash

The hash is `sha256-` and the hex SHA-256 of one line for each regular file, in the byte order of the UTF-8 paths. A
line is the hex SHA-256 of the file, a space, its size in decimal, a space, its path relative to the package, and a
line feed. File modes and times are not in the hash. A symbolic link or a special file in the tree fails the hash.

## What a package can hold

Code in a package is only the kinds that the app names in `AppProfile::codeSuffixes`. `AppProfile::checkFile()`
refuses these files:

- A file that is executable.
- A native binary (ELF, Mach-O, PE) or a WASM module, by its first bytes.
- A script that starts with `#!`.
- A code file of another kind, such as `.so`, `.wasm`, `.py` or `.sh`.

A data file of any other type is allowed: images, fonts, sounds, JSON. The app lets a package read such files only
through its own API, and only in the package directory.

## Limits

| Limit | Default | At the limit |
| --- | --- | --- |
| Files of one package | 1,024 | The package does not install. |
| One file | 4 MiB | The package does not install. |
| All the files of one package | 32 MiB | The package does not install. |
| One archive, compressed | 32 MiB | The download stops, and the package does not install. |
| Entries of one archive or Git tree, also those that it leaves out | 8,192 | The package does not install. |
| Packages of one resolution, the libraries included | 64 | The resolution stops. |
| One run of `git`, or one download | 300 seconds | The run or the download stops. |

## Dependencies

- Qt6::Core and Qt6::Network
- libarchive 3.6 or later
- The `git` program at run time, for Git sources, and for the tests

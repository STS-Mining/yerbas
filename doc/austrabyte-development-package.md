# Private native development packages

The checked Linux x86-64 profiles use Ubuntu 24.04 headless and Debian 13
system Qt 6.8+. Windows native daemon, CLI, Qt and ZIP passed build #90;
the Intel macOS 15 private backend and independent source rebuild passed #99.
The next macOS gate builds and tests a headless development tar.gz with the
native daemon and CLI, validates Intel Mach-O headers, rejects non-system
dynamic-library references, verifies archive bytes and modes, exercises the
extracted programs against a disposable private node, and records its SHA-256.
Build #103 passed all eight platform gates, including native Intel macOS
Qt and its independent source archive rebuild. The next gate additionally
packages the private macOS Qt app and daemon/CLI as a separate development
archive. It bundles only the required pinned native Qt dylibs and the Cocoa
and minimal platform plugins, replaces build-time search paths with local
Mach-O paths, includes notices, and ad-hoc signs the app. After extraction,
it rechecks code signatures and dependency paths, rejects foreign/default
directories, and launches the extracted GUI with both platform plugins
against a disposable authenticated read-only node. It checks that the wallet
is unchanged and records the archive SHA-256. The app is not Developer ID
signed or notarized, and does not imply public release approval. Manual development and headless archive names remain distinct from the
release asset contract. After build #104 passed all eight native gates,
CI now selects the manifest-defined, versioned candidate archive name on
each matching native Qt profile. The packagers verify the actual archive
under that name and record its target, revision, version and checksums.
The full existing native runtime, GUI relocation and independent source
rebuild gates remain required. Only verification evidence is uploaded;
candidate archives are not retained as public-repository artifacts.
Combined release metadata and private integrated asset retention remain
separate validation milestones.
Inherited installers retain their identity and are not AustraByte packages.

After the matching development build passes, create and verify its bundle:

```bash
python3 ci/package_austrabyte_development.py \
  --revision "$(git rev-parse HEAD)" \
  --epoch "$(git show -s --format=%ct HEAD)" \
  --output /absolute/private/package-output
```

Add `--with-qt` only after building the private Qt target with compatible
system libraries. The script never installs a service or desktop handler,
changes firewall rules, migrates wallets, or starts a public network.
The optional GUI remains read-only and requires the existing private node.

The explicit file list contains only the private executables, their original
artwork when applicable, COPYING, checked-in vendor notices and accurate
upstream/project documentation. It excludes inherited binaries, databases,
wallets, keys, compiler caches and test state. The archive has a distinct
development name, revision, normalized metadata and SHA-256 file manifest.
It is a matching-build-OS bundle; it does not claim cross-distribution Qt
portability or production-release installer verification.

CI extracts the actual archive, checks its exact paths, modes, ownership
metadata and file bytes, then exercises the relocated programs with build
library-path overrides removed. It rejects missing or build-tree-only
dependencies, checks all private help identities, starts a fresh genesis-only
node in a disposable directory, queries the private dashboard through the
relocated CLI, and stops it cleanly. No existing user data is used.

CI uploads verification logs and the disposable-wallet screenshot. Bundles
are built and tested without publishing binaries or performing an install.
This new packaging revision requires a successful result from both jobs.

## Branding verification scope

The final private-product check scans the tracked canonical private sources
and original artwork. Its six exact reviewed exceptions retain legal
attribution, isolation/provenance comments and the shared asset-opcode
identifier. Unknown legacy labels, changed/duplicated attribution or changed
unreviewed artwork fail. The public runtime flag must remain disabled.

The separate full-branch inventory remains required and visible. Inherited
compatibility applications, the shared consensus ABI, historical documents,
upstream translations/artwork and immutable fixtures are deliberately not
silently renamed or described as AustraByte runtime functionality. A passing
private-product check is not a claim that the whole inherited tree has no
old strings or that a public release is ready.

## Independent source-archive rebuild

The next final verification gate extracts the actual source distribution into
an unrelated temporary directory without Git metadata, runs its distributed
configure script, and builds every target again. It reuses only the already
verified pinned dependency prefix and compiler cache; no original object,
archive or executable is copied into the source tree. Both headless and Qt
profiles retain wallet, benchmark and test support.

The rebuilt native executable must pass the full report gate. The distributed
private runtime regression then exercises the newly rebuilt node and CLI.
The Qt profile also reruns all eight suites from the extracted sources and
checks their reports. Logs and XML are retained; temporary builds are removed.
A successful layout/hash inspection alone does not establish this rebuild.

## Combined native release evidence

Each target-named package emits a standard receipt only after its existing
extraction and runtime verification. A separate job waits for all eight native
targets and independent source rebuilds. It rejects missing/duplicate targets,
wrong names, versions or revisions, public-network flags, and mismatched notice
archives or member hashes. Notices retain target-specific paths and upstream
attribution. SHA256SUMS and BUILD-PROVENANCE.json record all eight package hashes.

This stage retains receipts and licensing evidence only. Binary hashes are
attested by native jobs; the aggregate does not download or rehash binaries.
Source-hosted GitHub archives and private retention/reverification of the actual
binary set remain separate milestones. No public release is created.

## Hosted source archive identity gate

Build #106 passed all eleven enabled jobs, including the combined receipt gate.
The next aggregate job downloads GitHub ZIP and TAR.GZ snapshots by full commit
SHA and compares every tracked regular file, byte and executable bit against
Git objects, preserving the existing Git export-subst version expansion
with GitHub's eight-character commit abbreviation. Missing, additional, duplicate, unsafe or nonregular members fail;
archives are inspected without extraction. Both archive hashes enter the combined
provenance and SHA256SUMS only after verification. These hosted snapshots differ
from the Automake source distribution, whose independent rebuilds stay required.
No hosted-source rebuild or private binary retention is implied by this check.
Only evidence is uploaded; source archives remain transient and no public release
is created. Native CI must verify the new gate before it is considered complete.

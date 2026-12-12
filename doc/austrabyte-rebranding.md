# AustraByte rebranding migration

This is a staged source and build migration on `new-coin`, based on the verified private development runtime at build #40. It is not a search-and-replace of consensus-critical data. Preserve all existing copyright/third-party notices, accurate historical upstream references and the pinned development genesis bytes. The original upstream README and repository history remain historical evidence.

## Stage 1 — internal build identity

Rename internal project static libraries and their Automake target variables:
`libaustrabyte_server.a`, `libaustrabyte_common.a`,
`libaustrabyte_consensus.a`, `libaustrabyte_cli.a`,
`libaustrabyte_util.a`, `libaustrabyte_wallet.a`,
`libaustrabyte_zmq.a`, `crypto/libaustrabyte_crypto_base.a`
and optional SIMD archives, `qt/libaustrabyteqt.a`.
All existing library source lists and linker relationships are preserved.
The headless gate checks the required outputs and all previously required native/runtime tests. Optional Qt/ZMQ/SIMD configurations still need their own coverage.

The build gate produces a branch-wide text and filename inventory using `python3 ci/audit_austrabyte_branding.py`. It scans tracked regular UTF-8/UTF-16/UTF-32 text files, lists old product/ticker matches by file and line numbers, and reports binary, unknown-encoding, nonregular and LFS entries for manual review. Notice-line classification is a heuristic, never permission to delete or relabel authorship. The inventory intentionally reports historical references and its own matching patterns. It does not scan ignored generated files or inspect artwork visually; a successful inventory marker does not mean the migration is finished.

## Stage 2 — test and benchmark build identity

Rename the native unit-test executable to `src/test/test_austrabyte`,
the deserialization fuzz target to `src/test/test_austrabyte_fuzzy`,
the optional Qt test executable to `src/qt/test/test_austrabyte-qt`,
and the optional benchmark to `src/bench/bench_austrabyte`.
Rename the four native test harness source/header files and the benchmark
entry source, their includes, header guard, Makefile/coverage targets,
ignore rules, test runners and related packaging references together.
The existing test case names, fixture bytes, inherited chain contexts,
expected consensus results and all previous AustraByte test requirements
are unchanged. The dedicated headless gate checks the renamed executable
and harness files, and rejects old test/benchmark identifiers in
tracked source/build files. Historical documentation may still cite
old artifact names; this check is not a general branding exemption.
Qt tests and benchmarks are renamed but not executed by the headless
gate. They require separate build/packaging verification.

## Stage 3a — canonical generated configuration header

Autoconf and Autoheader generate `src/config/austrabyte-config.h` from
`src/config/austrabyte-config.h.in`. During the include migration, the
existing `src/config/yerbas-config.h` is generated from that very same
template, with the same definitions and a shared guard. The legacy guard
macro remains defined for compatibility. The two generated headers have
separate Automake stamps. The version, utility and platform compatibility
headers begin using the canonical name, and the headless gate checks the
generated definitions agree. This is a transitional step, not a claim
that all inherited includes have been renamed.

Package tarball/installer identity remains unchanged because these build
targets still distribute inherited executables. Changing the package name
before auditing all consumers and separating those executable identities
could mislabel an upstream-network build. The public shared consensus ABI,
network parameters, runtime config files and data-directory names are
unchanged.

## Stage 3b — core include migration

Migrate verified direct configuration-header includes in the platform
compatibility, byte order, crypto, networking, locked memory, time,
utility and ZMQ code. Preserve the existing include search form and
all generated definitions. The legacy header remains available for
unmigrated source files and optional build configurations.

The headless gate now also logs exact tracked-text references to the
legacy configuration header and guard, including their locations. This
inventory is separate from the general branding inventory; a nonzero
count is expected during migration. The existing strict test-name,
archive and header-definition checks remain in place.

## Stage 3c — remove generated header compatibility

Build #45 provided the exact legacy header-reference inventory. Migrate
the remaining 28 direct source includes (including Qt, optional test,
daemon and CLI sources), remove the compatibility header and guard from
Autoconf, remove its extra stamp rule and update cleanup/ignore rules.
The headless gate requires zero legacy header references in tracked text
outside this historical record and the gate itself, and checks that the
canonical generated header exists without legacy outputs. Use a fresh
checkout for this migration: old generated headers/templates and the
second stamp may remain in earlier local build directories.

The next package-identifier inventory records consumers of the inherited
package tarname and Autoconf metadata macros. It is evidence for a
separate scoped package migration, not a claim that package branding or
optional Qt and benchmark builds are complete.

## Stage 3d — separate source-package and inherited application identity

Build #46 verified zero active legacy configuration-header references
and provided the package-consumer inventory. The top-level Autoconf
source package is now `AustraByte Development`, with tarname
`austrabyte-development`. The version, copyright and third-party
package definitions remain unchanged. The source distribution directory
and source archive consumers use the new tarname.

Define an explicit inherited application name, tarname and URL for the
inherited runtime messages, Qt translation extraction, installer and
macOS volume metadata, Windows URI registration, and shared-library
pkg-config description. Keep the inherited binary archive names in
Gitian and change only the source archive names and consumers. The
existing inherited executables and shared consensus ABI remain unchanged
and are not relabeled as AustraByte production applications.

The headless gate now verifies the generated header, Makefile, test
configuration and installer metadata, and rejects source-package
identity macros in tracked C/C++/Windows resource code. The source
package is for development, not a release of AustraByte public-network
binaries. Qt, benchmark, actual distribution archive, installer and
Gitian builds still need their own verification.

## Stage 4a — private development directory and configuration identity

Build #47 verified the source-package identity and inherited application
separation with zero active legacy configuration-header references.
Enable compilation/linking of the renamed headless benchmark in the
existing CI gate without running the inherited benchmarks. Optional Qt
and release packaging verification remain separate.

For the private development programs, document
`$HOME/.austrabyte-development` as the suggested explicit directory, never
an automatic default. Both programs explain this in their help. Preserve
the existing `abyte-` storage names, formats, private-directory checks,
and explicit path requirement. No configuration file is supported; do
not introduce implicit reads, migration, or fallback to the inherited
data directory. Add a required disposable-home runtime regression covering
missing paths, rejection of inherited directories and config options,
the conventionally named directory, unchanged legacy sentinel files and
ignored configuration-file names. No inherited runtime default, service,
wallet or network setting is modified.

## Verified directory and benchmark checkpoint

[Build #48](https://github.com/STS-Mining/yerbas/actions/runs/48977983759)
at `818b30da06d044e541dcd3c7c8e5dd114558d2b3` passed all 404 executed
native cases, including 77 mandatory AustraByte cases / 13,864 assertions.
The downloaded XML evidence was checked with the committed report verifier.
Three pre-existing disabled native cases remain disabled; no required case
was skipped. The private directory identity, benchmark compilation,
archive/header/package identity, wallet and local runtime gates passed.
Both caches restored; compiler hits were 454/479 (94.78%). No Node.js 20
action deprecation warning was present. This verifies the headless stage,
not the Qt wallet, distribution archive or release installers.

## Stage 4b — private RPC display identity and errors

Private chain information and opt-in read-only wallet replies identify
the application as `AustraByte Development`, with `austrabyte-dev` and
`ABYTE` retained as the chain and ticker. Local socket errors carry the
application name; the CLI retains its `austrabyte-cli:` diagnostic prefix.
The existing error-string envelope and scalar/array result types remain
unchanged. Display branding never replaces transport version strings,
the stored identity, genesis bytes, consensus rejection codes or hashes.

A required runtime regression inspects real same-user UNIX socket replies
and CLI errors for disabled mining/spending, unauthenticated wallet access
and malformed blocks. It verifies unchanged chain state and continued
operation after every rejection. Existing read-only wallet tests verify
the added application/chain/ticker fields. This revision requires its own
successful build; the build #48 result does not verify these new changes.
Inherited HTTP RPC remains explicitly attached to the inherited runtime;
its addresses, currency and examples must not be mislabeled as AustraByte.

## Remaining stages

1. Verify the private directory identity regression and benchmark build. Verify optional Qt and packaging builds separately. Review the public shared consensus ABI and its symbols separately; avoid silent binary-incompatible substitution.
2. Separate or retire the inherited network entry points before assigning production AustraByte binary names. The existing private `austrabyted` and `austrabyte-cli` are not aliases for inherited executables. Keep public runtime disabled.
3. Migrate configuration/data-directory names, user-facing logs/RPC strings, translation resources, UI assets, icons, installer and package metadata. Verify actual binary images separately. Do not silently access or migrate existing upstream wallets/configuration.
4. Review every remaining tracked match and path against a narrow explicit list of copyright, provenance/history and immutable consensus-data exceptions. Add a final zero-unapproved-reference gate and separately verify generated output and GUI/package builds.
5. Repository rename to `STS-Mining/austrabyte` is last, after reviewing branch isolation, existing repository consumers, CI links and remotes. This stage leaves the current repo and main unchanged.

Rebranding alone must not alter network magic, genesis, chain selection, monetary rules, transaction validity, reward schedule or smartnode collateral. Never give inherited public-network binaries AustraByte names just to satisfy a text search. Miningcore integration and public testnet remain later gated work.

## Optional Qt and source-distribution verification

The private RPC identity change passed [build #49](https://github.com/STS-Mining/yerbas/actions/runs/48978899594)
at `ef4e5121905eb035961fd6ddfecc3fa934a92ec0`: all 404 executed native cases,
77 required AustraByte cases / 13,864 assertions, the new raw-socket/CLI
identity regression and all previous runtime checks. Downloaded XML passed
the report verifier; compiler hits were 476/479 (99.37%).

The development workflow now has a second, isolated Debian 13 job using
Debian's Qt 6.8-or-newer development packages through the existing supported
`USE_SYSTEM_QT=1` depends mode. It compiles the inherited Qt application,
the renamed internal Qt archive and Qt test target. It runs the same full
native and private-runtime gates plus every existing Qt suite, with
disposable HOME/TMPDIR/XDG locations and the minimal display backend.
It never starts the normal GUI application or a public-network daemon.
The seven JUnit reports must contain all mandatory methods and no failures,
errors or skipped cases. Both jobs retain fresh test execution and have
separate toolchain/dependency-scoped caches. Reports and logs alone are
uploaded, never binaries, wallets or source archives.

Both configurations now run `make dist` and verify the actual development
source archive's name, single root and exact key source/header/attribution
contents. Include both current and original upstream READMEs explicitly.
The evidence verifier has negative regression coverage for missing/stale
archive files, wrong roots/names, duplicate paths and incomplete/failed/
skipped Qt reports. These new checks require a successful workflow result.

This is optional-build compatibility verification of the staged source
changes. It does not make the inherited GUI an AustraByte wallet, approve
artwork, verify pinned static Qt/cross-platform release installers, or
establish a rebuild from the source archive. Those remain separate work.

Build #50 exposed two failures in the new checks: the inherited source
distribution referred to an absent `share/pixmaps/yerbas.ico`, and the Qt
container's Git ownership check prevented the build from starting. Point
the distribution and inherited NSIS template to the existing inherited Qt
icon, scope Git trust to the selected CI checkout across disposable HOME
changes, and use checkout-relative Qt evidence paths. The native and
private-runtime gates passed before the distribution failure; the overall
run failed. Keep all checks enabled and require a fresh successful run.

Build #51 progressed past the icon failure and found the missing UniValue
generator source `src/univalue/gen/gen.cpp` referenced by its existing
distribution recipe. Restore it from the MIT-licensed upstream
[UniValue source](https://github.com/jgarzik/univalue/blob/a31231b51965effa6f2d7be1ba8392d652b9f971/gen/gen.cpp),
retaining the BitPay copyright. Its compiled output matches the existing
tracked escape table byte for byte; CI now requires that equality without
rewriting the table. Narrow the ignore rule to the generator executable.
No parser table, transaction or consensus behavior is changed.
The completed Qt job passed all 404 executed native cases, all 77 required
AustraByte cases / 13,864 assertions, all private runtime checks, and all
seven Qt suites / 35 cases. Downloaded XML evidence was independently
checked. Both jobs still failed overall at the missing distribution source;
these passing tests do not establish a successful archive build.

The resource audit also found the inherited application's resource PNG
omitted from its source list. Include it and compare every referenced
Qt resource and translation source inside the real archive, including
negative tests for missing artwork and stale translations. These checks
verify completeness, not approval of inherited artwork as AustraByte art.
Keep Qt source/resource declarations available to Automake's distribution
recipe in headless configurations, while retaining the existing Qt and
Qt-test conditions on compiled targets. A headless source archive must
include the sources needed to build its optional GUI configuration.

The user selected adapting Qt to the private AustraByte backend. Implement
that through the explicit private directory and same-user socket; do not
redirect the inherited application into a renamed public network. Preserve
the private runtime's current wallet spending and networking restrictions.

The optional job now explicitly saves its verified dependency packages and
compiler-object cache even when a later test or archive check fails. Saving
is allowed only after the unchanged dependency build succeeds and its site
file exists; it never saves final binaries, test state or wallets. Exact
toolchain-scoped keys, compiler-content checks and all fresh tests remain
required. This avoids repeating the first cold dependency build for every
later packaging correction.

## Private Qt adaptation (requires verification)

The source-distribution corrections passed [build #52](https://github.com/STS-Mining/yerbas/actions/runs/48983980748)
at `473ac39d7700a6c074ae56fadabd4d80ae51f3bd`. Both configurations passed
404 executed native cases and 77 required AustraByte cases / 13,864
assertions, every private runtime gate, the generator equality check, and
actual source archives (1,841 entries headless; 1,842 Qt). All seven Qt
suites / 35 cases passed. Downloaded XML evidence was independently checked.
Both Qt caches saved successfully. This establishes the baseline, not the
new private GUI's behavior.

As selected by the user, add a separate `qt/austrabyte-qt` entry point for the
private backend, with an asynchronous authenticated local adapter and a
coherent read-only dashboard. It does not call the inherited Qt startup,
wallet models, settings or payment handlers. Preserve all existing private
wallet and network restrictions. Add an eighth Qt suite with real private
node/rendering and malformed-response tests, and inspect actual executable
symbols for inherited runtime/artwork leakage. Keep every earlier test.
See [private Qt scope and usage](austrabyte-private-qt.md).

Use original transparent AustraByte artwork in its own resource namespace;
retain upstream artwork and copyright. Verify icon rendering and include a
disposable-wallet screenshot as visual evidence, plus exact source/archive
resource comparisons. This is a private Linux development frontend, not a
production/public wallet or verification of release installers.

Wallet metadata already supplies its chain identifier. Remove the redundant
second chain field added during private RPC branding and require duplicate-
free JSON in the runtime checks. This changes no value or storage format.
The new dashboard is same-user/local only and contains no private keys.
All these new changes require their own successful build before completion.

## Private GUI checkpoint and development-package verification

[Build #53](https://github.com/STS-Mining/yerbas/actions/runs/48987917869),
commit `2493f01c811e970de90bfa84d895cf962212815a`, passed both jobs:
404 native cases, 77 required AustraByte cases / 13,864 assertions, all
private runtime checks, all eight Qt suites / 46 cases, private executable
isolation and source archives. Downloaded XML evidence was checked. The
Qt compiler cache hit rate was 98.43%.

Visual inspection found the default minimal Qt backend rendering text as
boxes. Enable its supported `enable_fonts` option for the private rendering
tests and require a real font supporting letters and digits. Keep the
existing Qt suite and every native/runtime check unchanged. The actual
screenshot must be reviewed again after this correction.

Add allowlisted private Linux bundle creation, exact extraction/hash checks
and real relocated node/CLI execution. Retain copyright/vendor notices and
the upstream README. Add a strict canonical-private-source/artwork branding
check with six exact reviewed attribution/provenance/opcode exceptions,
while retaining the separate full-branch inventory and inherited ABI and
compatibility identities. See [development package scope](austrabyte-development-package.md).
These new checks and the font correction require their own successful build.

## Verified private Linux package and visual checkpoint

[Build #54](https://github.com/STS-Mining/yerbas/actions/runs/48992382651),
commit `f3dd1efd2e4e058d115ad3a85a7eb202de1f2162`, passed both jobs:
404 executed native cases, 77 mandatory cases / 13,864 assertions, every
private runtime gate, all eight Qt suites / 46 cases, linked GUI isolation,
source archives, canonical private branding (37 files / six exact reviewed
exceptions), and actual relocated Linux packages (15 headless / 17 Qt files).
Qt compiler hits were 634/636 (99.69%); headless hits were 478/479 (99.79%).
Downloaded Qt/native reports passed the report gates, and the corrected
screenshot was visually reviewed: real readable glyphs, original icon,
exact ABYTE amounts and attribution are present.

The final source-package gate now extracts the actual archive into a fresh
non-Git directory, configures/builds every target with the verified pinned
dependency prefix, and reruns native, private-runtime and optional Qt checks.
The distributed test/verifier scripts are included explicitly. No compiled
checkout objects or binaries are copied. Tests get a new disposable HOME,
TMPDIR and XDG directories. This new gate needs its own successful build;
archive content inspection alone does not prove a source rebuild.

No consensus-source, pinned chain-parameter or root COPYING change occurred
between the starting build #48 and the verified #54 checkpoint. The main
branch is unchanged. Windows/macOS private backend ports and packaging are
not implied by the Linux result; inherited release tools retain their identity.

## Source-rebuild fixture correction

Build #55 passed the checkout native/runtime/Qt, source-layout, branding and
relocated-package checks, then both independent archive rebuilds failed:
`bench/data/block813851.raw` was absent, so Make could not regenerate
`bench/data/block813851.raw.h`. Add the unchanged tracked raw fixture to
unconditional source distribution data and to the byte-for-byte archive
manifest. Keep benchmark compilation and the independent rebuild required.
The generated header is not committed or substituted for its source. A fresh
successful build is required; #55 is an overall failed run.

Build #56 got past the raw benchmark fixture and exposed another source-only
omission: the SPH hash implementations textually include `crypto/md_helper.c`,
which was not distributed as a standalone object or extra source. Add that
unchanged helper to unconditional distribution data and exact verification.
The archive checker now follows quoted local implementation includes and has
a regression proving an omitted included helper is rejected. The clean
rebuild remains required. No cryptographic implementation bytes are changed.

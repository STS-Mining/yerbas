# AustraByte native build gate

## Purpose and scope

Compile and test the complete headless source on Ubuntu 24.04 x86-64, using the inherited pinned dependency system. The gate builds both inherited compatibility targets (yerbasd, yerbas-cli, test_austrabyte) and the isolated development programs (austrabyted, austrabyte-cli). Only the latter are exercised as private running nodes in disposable directories. This gate does not install software, start an inherited node, connect to a public coin network, publish binaries, change public network selection, or activate mainnet consensus. The optional private Qt client is checked in the separate Debian 13 profile. Cross-platform builds, funded wallet runtime tests and a security review remain separate later gates.

The dedicated [AustraByte workflow](../.github/workflows/austrabyte-build.yml) runs on new-coin pushes if repository Actions are enabled and accepts manual dispatch where supported. It is separate from the inherited Yerbas release matrix. The workflow uses read-only repository permissions, pinned action revisions copied from the inherited build, an Ubuntu 24.04 runner and two parallel compiler jobs. It uploads only logs, XML reports and a disposable-wallet screenshot, not binaries or wallets. Since this repository is a fork, Actions may need to be enabled by the owner. An absent run or a failed run is not a passed build.

## Build caching

The private GUI now has its own Qt suite with nine test methods alongside the seven
inherited suites: 46 Qt cases in the verified #53 baseline. Its renderer
uses `minimal:enable_fonts` and checks real glyph availability for meaningful
visual evidence. The current revision also checks canonical private-product
branding and actually extracts/runs allowlisted relocated Linux bundles.
These checks retain every native/runtime/Qt requirement; bundles are not
uploaded or installed. See the [development-package guide](austrabyte-development-package.md).

The workflow also verifies the optional Qt configuration in an isolated
Debian 13 container, using its supported system Qt 6.8+ packages and a
separate cache scope. Set `AUSTRA_QT_MODE=system` locally only when the Qt
development prerequisites are installed. The default remains headless.
Both modes run the full native and private-runtime tests. Qt mode adds the private Qt suite and all
seven existing Qt suites with checked JUnit reports and never runs the
normal inherited GUI. Both modes also build and inspect the actual source
distribution archive. See the [migration record](austrabyte-rebranding.md)
for the exact scope and remaining release/GUI limitations.

The development workflow now restores the pinned dependency source archives and built package archives (`depends/sources`, `depends/built`) with the pinned actions/cache v5.1.0 revision (Node.js 24). The exact dependency cache key includes the headless wallet-enabled x86-64 profile, dependency recipes and build-tool/runner fingerprint. The original depends Makefile still runs its package/source checks, assembles the prefix and generates config.site. Do not cache a complete configured tree, final binaries, wallets, logs, or test reports.

A separate ccache directory under runner temporary storage is bounded to 1 GiB (ccache 1G setting) and restored from the latest compatible successful run. Its key includes the same scope plus the run ID and attempt, so a newer run can save new compiler objects rather than being stuck with an immutable first cache. ccache checks compiler content; no relaxed matching options are configured. The native configure stage explicitly requires ccache in CI (`--enable-ccache`), using its existing compiler-wrapper support. Cache counters are reset at the beginning and the build emits ccache-version, ccache-reset and ccache-stats logs, uploaded with the existing build evidence. Local builds retain automatic detection unless AUSTRA_REQUIRE_CCACHE=1 is specified. The build still uses two parallel jobs and still executes every native test and verifies fresh XML evidence. A cache hit never replaces the test run.

The first run populates both caches; it can take as long as an uncached build. Subsequent compatible runs should save the dependency compilation time and reuse unchanged C/C++ compilation results, but cache eviction, toolchain/recipe changes or broad header changes can cause misses. Timing improvement requires measurement on a subsequent successful warm-cache build. This configuration was checked locally for YAML and Bash syntax, expected cache paths and stable/invalidation behavior of the cache-scope script using a simulated toolchain. The live cache action and ccache execution require GitHub's runner.

The last uncached candidate-payment build ([run 48917074181](https://github.com/STS-Mining/yerbas/actions/runs/48917074181), commit e06eebd0c40a09f5279b1e12508cf8c55f2455db) passed 45 required AustraByte cases / 9,739 assertions and the full native invocation. It spent 20 minutes 29 seconds on dependency building, 37 seconds on autogen/configure, 11 minutes 24 seconds on native compilation and about three minutes on native tests. This is a baseline, not a measured cache speedup.

## Local Ubuntu 24.04 build

Use a fresh dedicated checkout, never an existing wallet or node data directory. No service installation or port change is required.

```bash
sudo apt-get update
sudo apt-get install -y git build-essential autoconf automake libtool autotools-dev \
    pkg-config curl ca-certificates python3 python3-venv bsdextrautils cmake zip file

mkdir -p ~/crypto
git clone --branch new-coin --single-branch https://github.com/STS-Mining/yerbas.git ~/crypto/austrabyte-dev
cd ~/crypto/austrabyte-dev
BUILD_JOBS=2 bash ci/austrabyte-build.sh
```

The script builds the pinned headless dependencies (wallet enabled, no Qt or UPnP), runs autogen/configure/make, checks the three expected native executables, tests the public-key fund tool and genesis serializer, runs fourteen named AustraByte native suites individually, and runs the entire native unit-test executable. The report verifier requires each of 60 mandatory named AustraByte test cases to have passed with actual assertions, including both fixed genesis cases; the optional expensive genesis nonce search is disabled. The full report must also contain passing inherited monetary, PoW, multisig, deterministic-node, miner and wallet suites. XML reports guard against silent early exits, missing suites or skipped required cases. The check is not a substitute for real consensus integration. Build logs are stored in the newly created directory printed at startup, with a separate temporary HOME and data/config/cache directories for tests. AUSTRA_BUILD_LOG_DIR can select the log parent; BUILD_JOBS defaults to 2. Do not run the inherited daemon. The isolated development daemon can be exercised using the explicit private instructions in [the native runtime guide](austrabyte-native-connect.md).

## Executed local checks

The branch source could not be fully cloned here because GitHub DNS resolution failed. That prevented a local full build; the separate GitHub baseline build subsequently passed, as recorded below. The new native monetary integration revision requires its own CI result. The following independent local checks did run:

- Bash syntax and workflow YAML parsing/branch/permission checks passed.
- Seven report-gate regression tests passed, covering valid reports and rejection of missing, truncated, duplicate, skipped, empty, failed and incomplete reports.
- The existing four verified standalone executables were rerun with detailed Boost XML reports: 22 cases, 8,286 assertions (monetary 1,626; transition 2,531; coinbase 3,949; Smartnode 180). The new report gate accepted all four. Their source hashes match the committed standalone sources.
- The original Yerbas native multisig report (3 cases, 123 assertions) was correctly rejected as proof of a full AustraByte build.

The baseline build and native-test gate passed at commit 1595f18edc8faea5c26cf3749aa99a25e1e9d05a ([run 48909714415](https://github.com/STS-Mining/yerbas/actions/runs/48909714415)): 33 required AustraByte cases, 8,551 assertions, and the full 360-case native test invocation completed successfully. The next [native monetary integration](austrabyte-native-money.md) adds five required cases. The first native monetary revision 383895619b48e634cf6ea780622811a6fd9e1b45 also passed ([run 48913589180](https://github.com/STS-Mining/yerbas/actions/runs/48913589180)): 38 required cases, 8,651 assertions, all 365 native cases. The next [native candidate payments stage](austrabyte-native-payments.md) adds seven required cases. Those earlier results do not establish that the changed revision passes. No live AustraByte network is selectable. Required native tests should be kept in the report verifier manifest as the source evolves.

## Integration order after a successful build

1. Establish an isolated development-only startup path and pinned test-only fund script; keep public activation disabled.
2. Audit and implement chain-specific native money limits, subsidy and maturity, including all cumulative amounts and fee arithmetic. No global Yerbas monetary change.
3. Connect deterministic candidate-parent eligibility and reward history to complete block validation and the shared coinbase builder. Use a single authenticated payee decision for validation, block templates and last-paid state, with transactional writes only after full validation.
4. Verify native block acceptance/rejection, real reorg and restart/reindex behavior, registration and migration, asset charges, and quorum activation separately. Then test a private multi-node network.

## Candidate registration gate

The cold-cache baseline ([run 48921103467](https://github.com/STS-Mining/yerbas/actions/runs/48921103467), revision 0a5b6f01c79004212017d5c9a15c183f7604bde7) passed 45 required native cases and 9,739 assertions, and saved both caches. The [candidate registration stage](austrabyte-native-registration.md) adds five required native cases. It requires its own successful build. No live profile is enabled.

## Candidate Smartnode management gate

The warm-cache [run 48924550670](https://github.com/STS-Mining/yerbas/actions/runs/48924550670) at f575ced590194951e2921370370ed91ee28010f0 passed all 50 required native cases, 10,303 assertions and the full 377-case native invocation. Both caches restored; the workflow took 4m27s versus 26m19s for the cold-cache baseline, with 449/454 cacheable compiler calls hitting (98.9%). The [management stage](austrabyte-native-management.md) adds four mandatory cases to the existing native registration suite. The earlier result does not establish that the changed revision passes.

## Persistent candidate state gate

The management build [48925460855](https://github.com/STS-Mining/yerbas/actions/runs/48925460855) at bd62332a6c2617ba6f9dce3dde0f29d7c22d68d1 passed 54 mandatory cases, 10,491 assertions and all 381 native cases in 3m01s. Both caches restored, with 98.9% compiler hits. The [persistent state stage](austrabyte-native-state.md) adds three required cases, including real database close/reopen. It requires its own successful native build.

## Isolated native connection gate

The persistent candidate state [run 48926076330](https://github.com/STS-Mining/yerbas/actions/runs/48926076330), revision 91fdc551f71098f36a352525e8ce37dbd99d983d, passed 57 required cases / 10,604 assertions and the full 384-case native invocation in 8m55s (85.68% compiler hits). The [isolated native connection stage](austrabyte-native-connect.md) adds three required cases and a separate bounded real GhostRider block search/connection smoke test. The workflow opts into the smoke once per build for this stage; it can take longer than ordinary cached builds. Pin the verified nonce and remove the search opt-in in a later revision. No daemon is launched.

## Internal build-artifact rebranding

The first rebranding stage changes project-owned static archive targets to the AustraByte naming family, including the common, server, native consensus, CLI, utilities, wallet, crypto and optional Qt/ZMQ/SIMD archives. The active gate checks the renamed required headless artifacts and the Automake definitions. The public shared consensus ABI, inherited executable filenames and release packaging are intentionally not renamed in this stage. The gate also produces `branding-inventory.log` from the entire tracked checkout; see [the migration guide](austrabyte-rebranding.md). The new build must pass independently; the earlier build #40 is not proof that these names link successfully.

## Renamed native test targets

The headless build gate invokes `src/test/test_austrabyte`, checks the renamed fuzzy target and harness paths, and requires `AUSTRABYTE_TEST_TARGET_NAMES=1` before the unchanged native and private runtime regression gates. Optional `src/qt/test/test_austrabyte-qt` and `src/bench/bench_austrabyte` require their own build tests. Historical build evidence remains tied to the original commit and artifact names.

# AustraByte native build gate

## Purpose and scope

First compile and test the complete headless source on Ubuntu 24.04 x86-64, using the inherited pinned dependency system and the existing wallet, daemon, CLI and native test targets. The existing binaries are still named yerbasd, yerbas-cli and test_yerbas; they do not implement a live AustraByte network. This gate does not install software, launch the daemon, connect to a coin network, publish binaries, change network selection, or activate consensus. GUI and cross-platform builds, functional block tests and a security review are separate later gates.

The dedicated [AustraByte workflow](../.github/workflows/austrabyte-build.yml) runs on new-coin pushes if repository Actions are enabled and accepts manual dispatch where supported. It is separate from the inherited Yerbas release matrix. The workflow uses read-only repository permissions, pinned action revisions copied from the inherited build, an Ubuntu 24.04 runner and two parallel compiler jobs. It uploads only logs and XML reports, not binaries or wallets. Since this repository is a fork, Actions may need to be enabled by the owner. An absent run or a failed run is not a passed build.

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

The script builds the pinned headless dependencies (wallet enabled, no Qt or UPnP), runs autogen/configure/make, checks the three expected native executables, tests the public-key fund tool and genesis serializer, runs twelve named AustraByte native suites individually, and runs the entire native unit-test executable. The report verifier requires each of 45 mandatory named AustraByte test cases to have passed with actual assertions, including both fixed genesis cases; the optional expensive genesis nonce search is disabled. The full report must also contain passing inherited monetary, PoW, multisig, deterministic-node, miner and wallet suites. XML reports guard against silent early exits, missing suites or skipped required cases. The check is not a substitute for real consensus integration. Build logs are stored in the newly created directory printed at startup, with a separate temporary HOME and data/config/cache directories for tests. AUSTRA_BUILD_LOG_DIR can select the log parent; BUILD_JOBS defaults to 2. Do not run the built daemon.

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

# AustraByte Core (ABYTE)

AustraByte is an independent cryptocurrency under development, derived from the upstream source identified below. It uses the approved GhostRider proof of work and a 120-second target block interval. **Development only: no public network, real-value funds or mainnet activation.**

## Current development status

The `new-coin` branch has a separately validated private development blockchain, an isolated Linux node and CLI, committed history and UTXO recovery, bounded loopback peer synchronisation, and a persistent local transaction pool. An encrypted offline development wallet supports address creation, backup/restore, balance calculations and signed transaction construction. Opt-in read-only wallet commands use the private same-user UNIX socket. These features are not an audited production wallet or public network.

The verified private Qt/package checkpoint is [build #54](https://github.com/STS-Mining/yerbas/actions/runs/48992382651) at commit `f3dd1efd2e4e058d115ad3a85a7eb202de1f2162`: both jobs passed all 404 executed native cases, 77 required AustraByte cases / 13,864 assertions and the private runtime gates. All eight Qt suites / 46 cases passed, including the real private-node GUI, coherent dashboard, exact amounts, disconnect clearing, malformed responses, executable isolation and original artwork. Actual source distributions and relocated private Linux packages passed. Font glyph checks passed and the corrected wallet screenshot was visually reviewed.

This revision adds an independent rebuild from the actual source archive, without Git metadata or copied build objects, followed by native/runtime/Qt verification. This new gate requires its own fresh build. The separate full-branch inventory continues to show retained inherited compatibility code, historical references and the shared consensus ABI.

See:
- [Project identity, specifications and upstream provenance](doc/project-identity.md)
- [Development genesis and network profile](doc/austrabyte-network.md)
- [Smartnode collateral and eligibility](doc/austrabyte-smartnodes.md)
- [Native connection, private runtime and wallet commands](doc/austrabyte-native-connect.md)
- [Headless build and test gate](doc/austrabyte-build.md)
- [Rebranding migration and audit](doc/austrabyte-rebranding.md)
- [Private Qt frontend, restrictions and usage](doc/austrabyte-private-qt.md)
- [Private Linux development-package scope](doc/austrabyte-development-package.md)

## Build the isolated development binaries

Use a dedicated clean checkout on Ubuntu 24.04 x86-64. Follow the native build guide above. The headless gate builds and verifies `src/austrabyted` and `src/austrabyte-cli`, along with inherited compatibility targets and native tests. The separate Debian 13 Qt configuration adds `src/qt/austrabyte-qt`. Only the explicitly isolated AustraByte programs may be used for the private development runtime.

The inherited node, CLI, GUI, shared consensus ABI, network configuration and release tooling are **not AustraByte network entry points**. Rebranding does not activate them or alter their consensus. Do not install or launch inherited binaries for this project.

The private development chain has a 256-block replay/transport bound (including genesis), no public peer discovery, no production mining interface and no online signing. Funded wallet runtime testing, mining integration, production/cross-platform wallet releases, independent network/security review and public testnet remain outstanding.

## Source baseline and licensing

- Upstream: [The-Yerbas-Endeavor/yerbas](https://github.com/The-Yerbas-Endeavor/yerbas)
- Baseline: [Yerbas Core v4.0.1.7](https://github.com/The-Yerbas-Endeavor/yerbas/releases/tag/v4.0.1.7)
- Source commit: [08110fb8d0757bac4661fe240485b93f2c7a1646](https://github.com/The-Yerbas-Endeavor/yerbas/commit/08110fb8d0757bac4661fe240485b93f2c7a1646)
- [Original upstream README](README.yerbas.md) (historical reference only)

The inherited source is distributed under the MIT licence; see [COPYING](COPYING). Preserve copyright and third-party notices, source history and accurate upstream attribution.

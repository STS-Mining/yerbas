# AustraByte Core (ABYTE)

AustraByte is an independent cryptocurrency under development, derived from the upstream source identified below. It uses the approved GhostRider proof of work and a 120-second target block interval. **Development only: no public network, real-value funds or mainnet activation.**

## Current development status

The `new-coin` branch has a separately validated private development blockchain, an isolated Linux node and CLI, committed history and UTXO recovery, bounded loopback peer synchronisation, and a persistent local transaction pool. An encrypted offline development wallet supports address creation, backup/restore, balance calculations and signed transaction construction. Opt-in read-only wallet commands use the private same-user UNIX socket. These features are not an audited production wallet or public network.

The last verified development build before the rebranding work was [build #40](https://github.com/STS-Mining/yerbas/actions/runs/48960947986) at commit `24e673f2d2940d671f95ace173b1b2e08b377685`: 404 native tests, 77 required AustraByte cases, 13,864 assertions, including the read-only wallet runtime gate.

See:
- [Project identity, specifications and upstream provenance](doc/project-identity.md)
- [Development genesis and network profile](doc/austrabyte-network.md)
- [Smartnode collateral and eligibility](doc/austrabyte-smartnodes.md)
- [Native connection, private runtime and wallet commands](doc/austrabyte-native-connect.md)
- [Headless build and test gate](doc/austrabyte-build.md)
- [Rebranding migration and audit](doc/austrabyte-rebranding.md)

## Build the isolated development binaries

Use a dedicated clean checkout on Ubuntu 24.04 x86-64. Follow the native build guide above. The headless gate builds and verifies `src/austrabyted` and `src/austrabyte-cli`, along with inherited compatibility targets and native tests. Only the two explicitly isolated AustraByte programs may be used for the private development runtime.

The inherited node, CLI, GUI, shared consensus ABI, network configuration and release tooling are **not AustraByte network entry points**. Rebranding does not activate them or alter their consensus. Do not install or launch inherited binaries for this project.

The private development chain has a 256-block replay/transport bound (including genesis), no public peer discovery, no production mining interface and no online signing. Funded wallet runtime testing, mining integration, graphical wallet builds, independent network/security review and public testnet remain outstanding.

## Source baseline and licensing

- Upstream: [The-Yerbas-Endeavor/yerbas](https://github.com/The-Yerbas-Endeavor/yerbas)
- Baseline: [Yerbas Core v4.0.1.7](https://github.com/The-Yerbas-Endeavor/yerbas/releases/tag/v4.0.1.7)
- Source commit: [08110fb8d0757bac4661fe240485b93f2c7a1646](https://github.com/The-Yerbas-Endeavor/yerbas/commit/08110fb8d0757bac4661fe240485b93f2c7a1646)
- [Original upstream README](README.yerbas.md) (historical reference only)

The inherited source is distributed under the MIT licence; see [COPYING](COPYING). Preserve copyright and third-party notices, source history and accurate upstream attribution.

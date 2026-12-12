# AustraByte

**AustraByte is the working name for a new cryptocurrency project derived from Yerbas Core.** The current project name is AustraByte. The verified development genesis retains its original embedded message and all consensus rules remain unchanged.

## Development status

This branch contains upstream source, project documentation and an isolated AustraByte consensus arithmetic module with standalone tests. A zero-issuance [development genesis block](doc/austrabyte-genesis.md) has been mined and verified using native GhostRider, with nonce 4365 and independently verified serialization. It is not yet enabled by a chain profile. An independent AustraByte blockchain has not yet been implemented or built. See the [consensus implementation and security test record](doc/austrabyte-consensus-testing.md) for results and blockers.

The runtime still uses Yerbas names, network settings and consensus rules. Building this source currently produces Yerbas software; the project name in this README does not change which network it connects to.

See the [project identity and decisions](doc/project-identity.md) for the confirmed working name, current status and implementation steps.

The approved ticker is **ABYTE**. The offline [development network profile](doc/austrabyte-network.md) now binds the verified genesis, development-only magic and address prefixes to a separate parameter fixture. The approved ports and fee policies are recorded; the daemon/CLI names and live chain selection have not yet been implemented.

The shared [coinbase output builder and validator](doc/austrabyte-coinbase.md) now has passing standalone security-oriented regression tests. Its native transaction adapter is written but the full node and native tests remain unbuilt. No live validation path is changed.

The [Smartnode eligibility and branch-history module](doc/austrabyte-smartnodes.md) now implements collateral confirmation, grace-period, deterministic selection and branch-specific reward-start rules. Standalone tests pass; native adapters and full runtime integration remain unbuilt.

The next development gate is the [headless native build and test workflow](doc/austrabyte-build.md). It requires actual native regression reports before runtime integration; existing Yerbas binaries remain unchanged and are not ready for AustraByte mining.

The [native monetary integration](doc/austrabyte-native-money.md) routes the inherited subsidy API, candidate transaction and block amount checks, and coinbase maturity through the offline AustraByte profile. The successful baseline build is recorded; the revised branch requires its own CI result. Live node operation is still disabled.

The [native candidate payment bridge](doc/austrabyte-native-payments.md) constructs and checks actual native coinbases using a pinned canonical fund redeem script, validated parent history, and an authenticated parent-list/coin-view snapshot. The standalone mandatory-payment precheck passed. The new native cases still require CI verification; no live chain is enabled.

The [native candidate Smartnode registration stage](doc/austrabyte-native-registration.md) adds candidate-parent collateral admission, ownership checks and a registration/spend-only list transition using exact validated payments. It remains offline, pending the new native build and full runtime integration.

The [native candidate Smartnode management stage](doc/austrabyte-native-management.md) adds operator-authorized service changes/revocations, owner-authorized registrar updates, recovery and same-block conflict checks. It requires a new native build. The candidate list still is not connected to the live chain.

The [persistent candidate state stage](doc/austrabyte-native-state.md) adds block-hash-keyed Smartnode snapshots and reward history, checked branch transitions and transactional storage. Its new native tests include disk reopen; full live blockchain integration remains disabled.

The [isolated native block connection stage](doc/austrabyte-native-connect.md) composes native input/script/lock checks, exact GhostRider proof of work, candidate payments and transactional state staging. It remains an offline connector, not a selectable node network; a separate one-off native mining smoke test is enabled in the build gate.

## Source baseline

- Upstream project: [The-Yerbas-Endeavor/yerbas](https://github.com/The-Yerbas-Endeavor/yerbas).
- Baseline release: [Yerbas Core v4.0.1.7](https://github.com/The-Yerbas-Endeavor/yerbas/releases/tag/v4.0.1.7).
- Starting source commit: [08110fb8d0757bac4661fe240485b93f2c7a1646](https://github.com/The-Yerbas-Endeavor/yerbas/commit/08110fb8d0757bac4661fe240485b93f2c7a1646).
- Development branch: `new-coin`.

The [original Yerbas README](README.yerbas.md) is preserved for upstream context. Its links, product descriptions and instructions describe Yerbas.

## Next milestone

Implement an isolated development network and demonstrate node synchronization, mining and wallet transfers. Most monetary rules and features are documented; the new consensus module must be connected to an isolated chain and real block validation before network testing. Remaining design choices are recorded in the project documentation.

## Licensing and attribution

The inherited source is distributed under the MIT licence; see [COPYING](COPYING). Existing copyright notices and third-party licence notices remain applicable. The source history and upstream attribution are retained.

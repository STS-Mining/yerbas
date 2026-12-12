# STSBIT

**STSBIT is the working name for a new cryptocurrency project derived from Yerbas Core.** STSBIT supersedes the former working name Austrabyte. The monetary design and previously verified development genesis are unchanged.

## Development status

This branch contains upstream source, project documentation and an isolated STSBIT consensus arithmetic module with standalone tests. A zero-issuance [development genesis block](doc/austrabyte-genesis.md) has been mined and verified using native GhostRider, with nonce 4365 and independently verified serialization. It is not yet enabled by a chain profile. An independent STSBIT blockchain has not yet been implemented or built. See the [consensus implementation and security test record](doc/austrabyte-consensus-testing.md) for results and blockers.

The runtime still uses Yerbas names, network settings and consensus rules. Building this source currently produces Yerbas software; the project name in this README does not change which network it connects to.

See the [project identity and decisions](doc/project-identity.md) for the confirmed working name, current status and implementation steps.

The existing development genesis embeds the original Austrabyte message, which is preserved byte-for-byte to retain its verified proof of work. Internal source paths and test identifiers still use the previous name to preserve tested code and stable references. The eventual independent STSBIT runtime branding and public genesis will be implemented separately.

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

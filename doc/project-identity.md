# Project identity and decisions

## Working identity

| Item | Decision |
| --- | --- |
| Project / coin name | **Austrabyte**, accepted as a working name |
| Naming direction | Australia and digital technology |
| Naming flexibility | The working name can change during development |
| Ticker | Undecided |
| Mining algorithm | **GhostRider proof of work — confirmed 12 December 2026** |
| Proposed software label | Austrabyte Core; a display-name proposal, not an implemented binary name |
| Current source repository | [STS-Mining/yerbas](https://github.com/STS-Mining/yerbas) |
| Development branch | `new-coin` |
| Final repository name and public branding | Undecided |

The current working name supersedes the earlier naming candidates. Name acceptance does not select monetary rules, a ticker or a public launch date. GhostRider is confirmed; smartnodes and asset creation have not yet been confirmed.

## Upstream baseline

Development starts from [Yerbas Core v4.0.1.7](https://github.com/The-Yerbas-Endeavor/yerbas/releases/tag/v4.0.1.7), using source commit [08110fb8d0757bac4661fe240485b93f2c7a1646](https://github.com/The-Yerbas-Endeavor/yerbas/commit/08110fb8d0757bac4661fe240485b93f2c7a1646).

The original upstream README is preserved at [README.yerbas.md](../README.yerbas.md). Preserve the source history, [COPYING](../COPYING), copyright headers and dependency notices as development proceeds.

## Completed preparation

- Confirmed the existing repository is a fork of the official Yerbas source.
- Prepared the `new-coin` branch at the baseline source commit.
- Recorded Austrabyte as the provisional project name.
- Confirmed retention of GhostRider proof of work; preserve its hashing implementation and verify miner and pool compatibility against the independent network.
- Added a branch overview that distinguishes project preparation from a running independent network.

These are repository and documentation steps. The source still has Yerbas's executable names, network identity, seed nodes, consensus settings and payment destinations. There is no implemented or tested Austrabyte network or release yet.

## Open design choices

| Area | Decisions still needed |
| --- | --- |
| Identity | Ticker, logo, final software naming and public repository arrangement |
| Mining | Retain GhostRider (confirmed); target block interval, initial difficulty and retarget parameters remain undecided |
| Smartnodes | Whether to retain them; collateral, reward allocation and initial quorum setup |
| Assets | Whether to retain asset creation and which features to enable initially |
| Issuance | Emission schedule, total-supply policy, block rewards and any premine |
| Developer allocation | Whether any allocation exists, its amount and its destination |
| Network operation | Initial nodes, discovery addresses and ownership of any administrative signing keys |
| Launch | Test-network rollout, release platforms and conditions for a later public network |

Upstream values are inherited implementation details, not confirmed Austrabyte design decisions. In particular, upstream payment destinations and administrative authority identifiers must be reviewed deliberately before an independent network is operated.

## First implementation milestone

The first technical milestone is an isolated development network:

1. Record the initial feature set and label any experimental parameters as provisional.
2. Apply coordinated software branding, including executable, configuration and data-directory names.
3. Create separate network identities and genesis blocks; replace upstream discovery nodes and chain-specific checkpoints.
4. Implement the chosen reward destinations, authority setup and smartnode/asset activation rules.
5. Build the software and verify independent node synchronization, mining, transfers and wallet recovery.
6. Document observed results and remaining limitations before preparing any public release.

A successful upstream build does not by itself validate these new-network changes.

## Renaming later

Use this document as the record of the current working name. A later rename must update user-visible branding and the affected software identifiers together, while preserving upstream attribution.

During initial development, changing the working name is straightforward. Once software, wallets or nodes are in use, a rename needs a compatibility and migration plan. Network identifiers and the genesis block should not be changed merely to update a display name.

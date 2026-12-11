# Project identity and decisions

## Working identity

| Item | Decision |
| --- | --- |
| Project / coin name | **Austrabyte**, accepted as a working name |
| Naming direction | Australia and digital technology |
| Naming flexibility | The working name can change during development |
| Ticker | Undecided |
| Mining algorithm | **GhostRider proof of work — confirmed 12 December 2026** |
| Target block interval | **60 seconds — confirmed 12 December 2026** |
| Initial block subsidy | **3,000 coins** |
| Miner share | **60% (1,800 coins initially)** |
| Smartnode share | **30% (900 coins initially)** |
| Initial smartnode collateral | **200,000 coins** |
| Smartnode collateral schedule | **300,000 at year 1; 500,000 at year 2; 800,000 at year 3** |
| Burn share | **5% (150 coins initially)** |
| Development fund share | **5% (150 coins initially)** |
| Maximum supply | **8,000,000,000 coins (gross lifetime issuance ceiling, before burns)** |
| Reward reduction | Working schedule: 20% every 525,600 blocks (carried forward from the preceding proposal; not separately confirmed) |
| Proposed software label | Austrabyte Core; a display-name proposal, not an implemented binary name |
| Current source repository | [STS-Mining/yerbas](https://github.com/STS-Mining/yerbas) |
| Development branch | `new-coin` |
| Final repository name and public branding | Undecided |

The current working name supersedes the earlier naming candidates. Name acceptance does not select monetary rules, a ticker or a public launch date. GhostRider and smartnode rewards are confirmed, along with the 60-second target block interval, initial block subsidy, its revised allocation including a burn, and the 8-billion-coin maximum supply. The revised smartnode collateral schedule starts at 200,000 coins and rises to 300,000, 500,000 and 800,000 at the first three annual thresholds. Asset creation remains undecided.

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

## Confirmed initial block reward

Revised 12 December 2026: the initial ordinary block subsidy is 3,000 Austrabyte coins, allocated 60% to the miner, 30% to the eligible smartnode reward allocation, 5% to permanent burning, and 5% to the development fund. Initial amounts are 1,800, 900, 150 and 150 coins respectively. This supersedes the earlier 70/25/5 split. The initial amount available as spendable rewards is 2,850 coins per block before any other unissued or unspendable allocations. The percentages apply to the block subsidy; allocation of transaction fees has not been decided. A consensus-enforced, provably unspendable coinbase output is the proposed burn mechanism; finalize its script and tests before implementation. No burn output may be spendable or recoverable by any party. Reward activation heights, behavior when no smartnode qualifies, fund destination, rounding at future subsidy levels and any genesis or premine allocation still require explicit design decisions. Do not inherit upstream payment destinations or silently redirect unallocated smartnode rewards. Enforce the payout rules and burn in consensus and test valid and invalid coinbase transactions before release.

## Confirmed block interval

Confirmed 12 December 2026: Austrabyte targets one block per 60 seconds, replacing the upstream 120-second target. At the initial 3,000-coin subsidy, theoretical issuance is 1,440 blocks and 4,320,000 coins per day, or 525,600 blocks and 1,576,800,000 coins per 365-day year if the subsidy remains unchanged and all reward shares are issued. Actual block arrivals vary. The difficulty adjustment, target timespans, confirmation and maturity periods, activation heights, quorum timing and other inherited block-height or time-based parameters must be reviewed for the shorter interval. The gross issuance figures include the 5% burn allocation; at the initial subsidy, 4,104,000 coins per day and 1,497,960,000 coins per 365-day year remain after that burn, assuming all other shares are issued.

## Supply ceiling and working emission schedule

The confirmed maximum supply is 8,000,000,000 coins, interpreted consistently with the preceding proposal as a gross lifetime issuance ceiling including burned coins and any special issuance. Burned amounts must not reopen issuance capacity. The working emission schedule carries forward the previously proposed 20% subsidy reduction every 525,600 blocks (approximately one year at the target interval); the user accepted the 8-billion ceiling but did not separately restate the reduction rate. Starting at 3,000 coins, the idealized geometric schedule yields 7,884,000,000 coins gross, of which 394,200,000 are burned and 7,489,800,000 remain potentially spendable. Miner, smartnode and development allocations total 4,730,400,000, 2,365,200,000 and 394,200,000 coins respectively, before integer rounding, any unissued rewards and special issuance. The schedule does not guarantee that the ceiling will be reached. Exact integer arithmetic, cap accounting (including genesis and any premine), and final subsidy termination need specification and tests. Burned coins are excluded from spendable supply; actual circulating supply may differ because of collateral, lost coins and other locks.

## Confirmed smartnode collateral schedule

Revised 12 December 2026: the starting collateral is 200,000 Austrabyte coins per smartnode, superseding the previously confirmed 250,000. The following tiers are confirmed. The proposed height mapping uses 525,600 blocks per target year at the 60-second target interval; elapsed calendar time will vary.

| Network age | Proposed starting height (inclusive) | Collateral (coins) |
| --- | ---: | ---: |
| Launch | 0 | 200,000 |
| 1 year | 525,600 | 300,000 |
| 2 years | 1,051,200 | 500,000 |
| 3 years | 1,576,800 | 800,000 |

No additional tiers beyond year three are confirmed. The previously discussed 2.4-million ceiling, doubling schedule, and grace period remain proposals, not final rules. Collateral is a qualifying locked/unspent holding, not a fee or a coin burn. Spending the qualifying collateral must remove eligibility under the smartnode rules. Activation height, registration requirements, confirmation depth, collateral migration and grace-period rules, quorum bootstrapping and payout behavior when no smartnode is eligible remain undecided. Replace inherited Yerbas collateral values and height schedules and test transitions at each threshold when implementing the Austrabyte consensus rules. At the initial subsidy, 900 coins per block are allocated to eligible smartnode rewards, or a theoretical 1,296,000 coins per day across all eligible nodes at target block frequency, before any reward reductions. Individual payouts depend on eligibility, selection rules, network size and actual block arrivals.

## Open design choices

| Area | Decisions still needed |
| --- | --- |
| Identity | Ticker, logo, final software naming and public repository arrangement |
| Mining | Retain GhostRider and 60% miner subsidy share (confirmed); 60-second target block interval confirmed; initial difficulty, retarget parameters and transaction fee treatment remain undecided |
| Smartnodes | Retain smartnode rewards (30% of subsidy confirmed) with confirmed collateral tiers of 200,000, 300,000, 500,000 and 800,000 coins; future tiers after year three, maximum collateral, exact activation heights, migration rules, eligibility, initial quorum setup and no-eligible-node payout behavior remain undecided |
| Assets | Whether to retain asset creation and which features to enable initially |
| Issuance | Initial subsidy of 3,000 coins and 8-billion gross ceiling confirmed; working 20% reduction every 525,600 blocks, final integer schedule, cap accounting and any premine remain to be finalized |
| Burn | 5% of subsidy confirmed; provably unspendable output proposed, exact mechanism and consensus tests pending |
| Developer allocation | 5% of subsidy confirmed; fund address or script, activation and governance remain undecided |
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

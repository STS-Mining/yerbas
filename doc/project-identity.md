# Project identity and decisions

## Working identity

| Item | Decision |
| --- | --- |
| Project / coin name | **AustraByte**, confirmed as the current name |
| Naming direction | Australia and digital technology |
| Naming flexibility | The working name can change during development |
| Ticker | **ABYTE** — confirmed |
| Mining algorithm | **GhostRider proof of work — confirmed 12 December 2026** |
| Target block interval | **120 seconds — revised 12 December 2026** |
| Mining reward (coinbase) maturity | **50 blocks** |
| Smartnode collateral confirmations | **50 blocks** |
| Initial block subsidy | **3,000 coins** |
| Miner share | **90% until the first eligible smartnode payout at or after height 8,800; 60% thereafter** |
| Smartnode share | **0% until the first eligible smartnode payout at or after height 8,800; 30% when eligible thereafter** |
| Initial smartnode collateral | **100,000 coins** |
| Smartnode collateral schedule | **100,000 / 200,000 / 350,000 / 500,000 / 800,000 / 1,200,000 / 1,800,000**; see deadline and registration schedule below |
| Maximum smartnode collateral | **1,800,000 coins** |
| Burn share | **5% (150 coins initially)** |
| Development fund share | **5% (150 coins initially)** |
| Maximum supply | **8,400,000,000 coins (gross lifetime issuance ceiling, before burns)** |
| Launch | **Public fair launch; zero premine and no spendable genesis allocation** |
| Smartnode reward activation | **Block 8,800** (approximately 12.22 target days; earliest payout height; waiting for first eligible payee preserves 90% miner share) |
| Reward reduction | **20% every 555,555 blocks** |
| ChainLocks | **Retain**; activate only after safe quorum formation |
| InstantSend | **Retain**; activate only after safe quorum formation |
| Asset creation | **Retain**; creation and reissuance burn charges confirmed; activation pending |
| Software label | AustraByte Core (approved; staged rebranding in progress) |
| Executables | `austrabyted`, `austrabyte-cli` (verified isolated Linux development binaries); `austrabyte-qt` (approved name; GUI not built) |
| Linux data directory / config | `~/.austrabyte` / `austrabyte.conf` (approved; runtime wiring pending) |
| P2P / RPC ports | 17420 / 17419 (approved defaults; host availability unverified) |
| P2PKH address prefix | A (development version byte 23) |
| Minimum relay fee | 0.01 ABYTE per kB (policy, not a consensus minimum) |
| Ordinary transaction fee allocation | 100% to miners |
| Decimal places | 8 |
| Collateral upgrade grace period | 21,600 blocks (30 target days) |
| No eligible smartnode | 30% goes to miners until rewards first start; thereafter a missing payee leaves 30% unissued |
| Development fund | **2-of-3 multisignature wallet**; actual public keys, signers and pinned script pending |
| Governance superblock issuance | Disabled |
| Current source repository | [STS-Mining/yerbas](https://github.com/STS-Mining/yerbas) |
| Development branch | `new-coin` |
| Approved repository name | `STS-Mining/austrabyte` (not yet renamed; current repository preserved) |

Confirmed 12 December 2026: retain AustraByte as the project and coin name (with capital A and B), superseding the briefly considered STSBIT name. This changes display branding only; retain the existing development genesis message, serialized bytes, hashes, source identifiers and agreed monetary rules. ABYTE and the network/policy defaults below are confirmed by the user; no public launch date is selected. GhostRider and smartnode rewards are confirmed, along with the 120-second target block interval, initial block subsidy, its revised allocation including a burn, and the 8.4-billion-coin maximum supply and zero-premine public launch. The smartnode collateral schedule starts at 100,000 coins and rises to 200,000, 350,000, 500,000, 800,000, 1,200,000 and finally a permanent ceiling of 1,800,000 coins at the final accelerated collateral threshold. The subsidy reduction interval is 555,555 blocks, with a 20% reduction each interval. The revised 8.4-billion gross ceiling accommodates this emission schedule without an early cutoff. Block 8,800 is the earliest smartnode reward height. Miners receive 90% until the first eligible smartnode payout and 60% from that payout onward. ChainLocks, InstantSend and asset creation are confirmed features; their activation conditions remain to be specified; initial asset creation and reissuance burn charges are confirmed.

## Upstream baseline

Development starts from [Yerbas Core v4.0.1.7](https://github.com/The-Yerbas-Endeavor/yerbas/releases/tag/v4.0.1.7), using source commit [08110fb8d0757bac4661fe240485b93f2c7a1646](https://github.com/The-Yerbas-Endeavor/yerbas/commit/08110fb8d0757bac4661fe240485b93f2c7a1646).

The original upstream README is preserved at [README.yerbas.md](../README.yerbas.md). Preserve the source history, [COPYING](../COPYING), copyright headers and dependency notices as development proceeds.

## Completed preparation

- Confirmed the existing repository is a fork of the official Yerbas source.
- Prepared the `new-coin` branch at the baseline source commit.
- Recorded AustraByte as the provisional project name.
- Confirmed retention of GhostRider proof of work; preserve its hashing implementation and verify miner and pool compatibility against the independent network.
- Added a branch overview that distinguishes project preparation from a running independent network.

The branch now includes the isolated C++ AustraByte monetary consensus module and its unit tests. All seven standalone test cases (1,626 assertions) passed with UBSan enabled. See [consensus implementation and security test record](austrabyte-consensus-testing.md) for the implementation decisions and remaining integration/security blockers. The runtime still uses Yerbas's executable names, network identity, seed nodes, consensus settings and payment destinations. A separate zero-issuance development genesis was mined and verified using the official Yerbas v4.0.1.7 native hashing functions: nonce 4365, block ID d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7. Its structure and proof are verified; see [development genesis](austrabyte-genesis.md). The new integrated regression tests and full node build are still pending. No independent network or release has been enabled.

## Confirmed initial block reward

Revised 12 December 2026: the initial ordinary block subsidy is 3,000 AustraByte coins, allocated 60% to the miner, 30% to the eligible smartnode reward allocation, 5% to permanent burning, and 5% to the development fund from the first eligible smartnode payout at or after height 8,800. Before that payout, miners receive 90% (2,700 coins), smartnodes receive 0%, and the 5% burn and 5% development allocations remain unchanged. Initial amounts are 1,800, 900, 150 and 150 coins respectively. This supersedes the earlier 70/25/5 split. The initial amount available as spendable rewards is 2,850 coins per block before any other unissued or unspendable allocations. The percentages apply only to the block subsidy; 100% of ordinary transaction fees go to miners. A consensus-enforced, provably unspendable coinbase output is the proposed burn mechanism; finalize its script and tests before implementation. No burn output may be spendable or recoverable by any party. The missing smartnode share remains unissued only after the first eligible payout; fund script, exact rounding integration and final public genesis remain outstanding; no premine or spendable genesis allocation is permitted. Do not inherit upstream payment destinations or silently redirect unallocated smartnode rewards. Enforce the payout rules and burn in consensus and test valid and invalid coinbase transactions before release.

## Confirmed block interval

Revised 12 December 2026: AustraByte targets one block per 120 seconds (two minutes). At the initial 3,000-coin subsidy, theoretical issuance is 720 blocks and 2,160,000 coins per day, or 262,800 blocks and 788,400,000 coins per 365-day year if the subsidy remains unchanged and all reward shares are issued. Actual block arrivals vary. After the 5% burn, 2,052,000 coins per day and 748,980,000 per 365-day year remain potentially spendable assuming all other shares are issued. Review difficulty adjustment, activation windows and quorum timing before launch. The subsidy reduction interval remains 555,555 blocks, not a fixed calendar period.

## Confirmed supply ceiling and emission interval

Confirmed 12 December 2026: the maximum supply is 8,400,000,000 coins, a gross lifetime issuance ceiling including burned coins. This supersedes the 8-billion ceiling. Burned amounts must not reopen issuance capacity. Reduce the ordinary block subsidy by 20% every 555,555 blocks (approximately 771.60 days or 2.114 target years at the 120-second interval). The idealized geometric schedule beginning at 3,000 coins yields 8,333,325,000 gross coins, of which 416,666,250 would be burned and 7,916,658,750 potentially spendable if all ordinary allocations are issued. Before accounting for the launch-phase allocation, the theoretical miner, smartnode and development allocations under the normal split are 4,999,995,000, 2,499,997,500 and 416,666,250 coins, respectively. The launch-phase miner allocation shifts 7,919,100 coins from the smartnode allocation to miners if the first eligible payout occurs at height 8,800; it shifts more if the first eligible payout occurs later, without increasing scheduled gross issuance or changing the burn or development allocations. The schedule is below the ceiling by 66,675,000 coins; this is unused headroom, not authorization for a reserve, premine or extra issuance. The ceiling is not a target to mint up to. Actual issuance may be lower due to integer rounding, unissued smartnode allocations or other unclaimed subsidies. Finalize exact integer arithmetic, height indexing, cap accounting, subsidy termination, long-term fee incentives and consensus tests. Burned coins are excluded from spendable supply; actual circulating supply may differ because of collateral, lost coins and other locks.

## Confirmed launch and smartnode activation

Confirmed 12 December 2026: launch publicly with zero premine, no private mining period and no spendable genesis allocation. Publish the source, verified binaries, genesis/network parameters, disclosed development allocation and launch timing in advance, and provide equal public access to mining at launch. The ordinary 5% development fund allocation is retained, not a separate initial allocation. Smartnode rewards may first activate at height 8,800 (approximately 12.22 target days), but only if an eligible payee exists. Heights 1 through 8,799 always use the launch allocation; height 0 is the non-spendable genesis. At or after height 8,800, miners continue receiving the launch allocation until the first eligible smartnode payout on the candidate chain. That first payout changes the split to the standard allocation. Subsequent absent payees leave the smartnode share unissued. Registration rules and the confirmed 50-block collateral confirmation requirement must be implemented and tested so eligible nodes can be ready; do not require smartnode quorum signatures before enough independent nodes exist. ChainLocks and InstantSend are confirmed features, but their activation conditions remain separate from the smartnode reward start height.

| Allocation | Before height 8,800 (per ordinary reward block) | From height 8,800 (initial subsidy, eligible node available) |
| --- | ---: | ---: |
| Miner | 90% / 2,700 | 60% / 1,800 |
| Smartnode | 0% / 0 | 30% / 900 |
| Burn | 5% / 150 | 5% / 150 |
| Development | 5% / 150 | 5% / 150 |
| Total | 100% / 3,000 | 100% / 3,000 |

The pre-activation smartnode allocation goes to miners; it is not unissued, escrowed, or redirected to developers. For the minimum 8,799 ordinary reward blocks before the earliest possible activation (assuming the non-spendable genesis at height 0), scheduled issuance is 26,397,000 coins, comprising 23,757,300 miner coins, 1,319,850 burned coins and 1,319,850 development coins. This does not alter the lifetime gross issuance ceiling or the 5% burn rate. At or after height 8,800, continue the launch split until the first eligible smartnode payout. After that payout on the candidate chain, any missing smartnode share remains unissued. This preserves the previously agreed post-start absent-payee rule and avoids rewarding miners for disrupting an established network. Test the activation boundary and both eligible and no-eligible-node cases before release.

## Confirmed smartnode collateral schedule

Revised 12 December 2026: The user confirmed launch collateral of 100,000 ABYTE, superseding the 200,000 starting tier, so all six previously supplied deadline milestones (68,800; 86,800; 107,800; 134,800; 168,800; 209,800) now correspond to actual increases to 200,000; 350,000; 500,000; 800,000; 1,200,000; and 1,800,000, respectively. Target spacing remains 120 seconds. Retain the established exclusive-deadline interpretation and 21,600-block grace window (30 target days). A higher registration tier starts 21,600 blocks before its associated deadline. Each existing registration retains its own tier's deadline, including during overlapping grace periods. At height 47,200 new registrations require 200,000; existing eligible 100,000 registrations may continue through height 68,799. At height 65,200 new registrations require 350,000, while the two older tiers may still qualify until their own deadlines. Height 68,800 expires the original 100,000 tier; eligible 200,000 registrations can continue through 86,799. The cap remains 1,800,000. Actual registration and migration enforcement remain outstanding; elapsed wall-clock time varies.

| Collateral (ABYTE) | Required for new registrations from height | Deadline for outgoing collateral (exclusive) |
| ---: | ---: | ---: |
| 100,000 | 0 | N/A |
| 200,000 | 47,200 | 68,800 |
| 350,000 | 65,200 | 86,800 |
| 500,000 | 86,200 | 107,800 |
| 800,000 | 113,200 | 134,800 |
| 1,200,000 | 147,200 | 168,800 |
| 1,800,000 | 188,200 | 209,800 |

The collateral ceiling is permanent under the confirmed design; the uncapped doubling schedule and 2.4-million proposal are superseded. The approved collateral upgrade grace period is 21,600 blocks (30 target days); exact transition and re-registration rules remain to be implemented. Collateral is a qualifying locked/unspent holding, not a fee or a coin burn. Spending the qualifying collateral must remove eligibility under the smartnode rules. The earliest possible smartnode reward activation is height 8,800; 50-block collateral confirmation requirement confirmed; exact registration requirements, implementation of collateral migration and the approved grace period, and quorum bootstrapping remain undecided; missing-node payouts remain unissued only after the first eligible payout. Replace inherited Yerbas collateral values and height schedules and test transitions at each threshold when implementing the AustraByte consensus rules. At the initial subsidy, 900 coins per block are allocated to eligible smartnode rewards, or a theoretical 648,000 coins per day across all eligible nodes at target block frequency, before any reward reductions. Individual payouts depend on eligibility, selection rules, network size and actual block arrivals.

## Confirmed additional features

Retain the inherited ChainLocks, InstantSend and asset-creation capabilities in AustraByte. These are feature requirements, not a decision to reuse upstream activation heights, administrative keys or network-specific exceptions. ChainLocks and InstantSend must not activate until the new deterministic smartnode network has sufficient eligible, synchronized, independently operated nodes and functioning quorums. Define and test quorum sizes, signing thresholds, activation and safe behavior during insufficient participation, network partitions and collateral migrations. Height 8,800 is the smartnode reward activation threshold, not an automatic activation threshold for these two services. For assets, retain creation, ownership and transfer functionality, review issuance/reissuance rules, naming, burn or fee destinations, activation heights, supply accounting and wallet support, and test all inherited consensus paths on the isolated network. Asset issuance must not bypass the native coin supply ceiling. Exact activation heights and authority model are not yet approved. Initial asset burn charges are specified below. Do not reuse upstream authority keys or payment destinations. Hardware wallet support and encrypted-wallet changes remain separate decisions; ordinary transaction fees are now confirmed to go to miners.

## Confirmed asset creation and reissuance charges

Confirmed 12 December 2026: the user's correction clarifies that the requested 50% reduction applies to confirmation requirements, not asset charges. Restore the previously confirmed 10,000 / 2,500 / 500 / 1,000 asset charge schedule. All amounts are denominated in native AustraByte coins.

| Asset operation | Native coins burned |
| --- | ---: |
| Create a main asset | 10,000 |
| Create a sub-asset | 2,500 |
| Create a unique asset (NFT) | 500 |
| Reissue an eligible existing asset | 1,000 |
| Ordinary asset transfer | No additional asset burn; standard transaction fee applies |

These fixed charges are separate from ordinary transaction fees and from the 5% block-subsidy burn. All creation and reissuance charges above must be permanently and provably unspendable, not paid to a developer, smartnode or miner, and must not reopen native issuance capacity. Transfer fees remain subject to the ordinary transaction-fee policy. Validate these charges in consensus, transaction construction and wallet UI, including missing/incorrect burn outputs and reissuance eligibility. Audit any other inherited asset operations and charge types separately; no additional fee rates or asset activation height are implied by these decisions.

## Confirmed maturity and collateral confirmations

The user's clarification on 12 December 2026 indicates that the requested 50% reduction applies to the proposed 100-block confirmation requirements rather than asset creation charges. Interpret this as applying to both 100-block settings: mining reward (coinbase) maturity is 50 blocks, and smartnode collateral requires 50 confirmations. At the 120-second block target this is approximately 100 minutes, not a guaranteed wall-clock waiting time. Ordinary transaction confirmation requirements are separate and are not modified by this decision. Implement and test spend maturity and registration/eligibility at the precise boundaries, including reorganizations; verify the security implications for the early proof-of-work network before public release. The ordinary transaction fee policy, fee recipients, decimal places and collateral upgrade grace period were subsequently approved.

## Smartnode reward-start clarification

The user clarified that miners should continue receiving the smartnode share until smartnodes actually come online. Interpret this as the first eligible deterministic payee at or after block 8,800, rather than a fixed switch at height 8,800 or an observation of peer connectivity. Preserve the previously approved unissued fallback only after rewards have started. This post-start interpretation remains subject to review. Derive reward-start history and eligibility from the candidate chain's authenticated ancestry, including reorg, restart, reindex and competing-branch behavior; never use a process-global latch, mempool state or miner assertion. An unresolved state must not be treated as no eligible node. The pure helper now distinguishes these cases and has passed standalone tests; actual block validation and selection remain pending.

## Approved network identity and final policy defaults

ABYTE is the approved ticker. The approved names, ports, 8 decimals, minimum relay fee, miner fee allocation, 30-day collateral grace period, unissued absent-smartnode share after reward start, dedicated 2-of-3 multisignature development fund and disabled governance subsidy are recorded above. The offline development profile is implemented in [chainparams_austrabyte.h](../src/chainparams_austrabyte.h) and [austrabyte_network.h](../src/consensus/austrabyte_network.h); see [network implementation record](austrabyte-network.md). Its development magic and address/key version bytes are implementation defaults, not approved public-chain identifiers. Asset activation remains deferred until validation. The network is not selectable from the daemon or CLI. No actual fund keys or addresses have been created, no ports opened, and no repository renamed.

## Coinbase output enforcement implementation

The shared [coinbase builder and validator](austrabyte-coinbase.md) is implemented offline. Five standalone test cases and 3,949 assertions passed with UBSan. The proposed development format uses one miner output followed by exact positive burn (OP_RETURN), development P2SH and smartnode outputs. It preserves launch rewards until the first positive eligible smartnode payout and leaves a later absent share unissued. The real fund script, operator payout handling, native build, candidate-chain history/eligibility and runtime integration are still outstanding. The existing Yerbas runtime is unchanged.

## Confirmed development fund threshold

The user approved a 2-of-3 multisignature development fund for the existing 5% subsidy share. The offline public-key script constructor and native helper are prepared; see [fund design and verification](austrabyte-fund.md). The three actual independent public keys, custody and immutable destination remain pending. Do not use fixture keys or store secrets in the repository. The proposed compressed, lexicographically ordered P2SH form is an implementation choice. No real signing keys or fund address have been created or enabled.

## Smartnode eligibility and reward-history implementation

The offline [Smartnode rules and history module](austrabyte-smartnodes.md) is implemented and passed 6 standalone cases / 180 assertions under UBSan. Development implementation decisions: a single eligible node can receive the first reward at or after height 8,800; eligibility uses the candidate parent's authenticated list and UTXO state; 50 inclusive confirmations are checked at that parent; current-tier collateral is required for new registrations, with each previously registered tier payable until its own exclusive deadline, even if grace windows overlap. Select the oldest effective paid/registered/revived height, then native registration hash order. Reward-start history is keyed by block hash and is not a process-global flag. Native list/UTXO and EvoDB adapters and tests are prepared but not compiled, authenticated list reconstruction and full runtime wiring remain outstanding. Operator splits, registration/migration enforcement, quorum behavior and actual fund scripts must be resolved before enabling a live chain.

## Open design choices

| Area | Decisions still needed |
| --- | --- |
| Identity | ABYTE and runtime names confirmed; logo, final repository migration and public chain-specific identifiers pending |
| Mining | Retain GhostRider and confirmed 90% launch-phase / 60% post-activation miner subsidy shares; 120-second target block interval confirmed; 50-block coinbase maturity confirmed; initial difficulty, retarget parameters and integration of approved transaction fee policy remain outstanding |
| Smartnodes | Retain smartnode rewards (30% of subsidy confirmed) with confirmed collateral tiers of 100,000, 200,000, 350,000, 500,000, 800,000, 1,200,000 and a permanent maximum of 1,800,000 coins; earliest reward activation at block 8,800 with pre-first-payout smartnode share going to miners; 50 collateral confirmations confirmed; registration heights, implementation of the first-eligible reward transition and post-start unissued fallback and grace period, migration rules, other eligibility rules and initial quorum setup remain outstanding |
| ChainLocks / InstantSend | Both retained; safe quorum sizes, thresholds, activation and failure behavior remain undecided |
| Assets | Creation/reissuance burn charges confirmed at 10,000 / 2,500 / 500 / 1,000 coins; standard transaction fee for transfers; activation, other inherited asset operations and burn script implementation remain undecided |
| Issuance | Initial subsidy of 3,000 coins, 8.4-billion gross ceiling, 20% reduction every 555,555 blocks and zero premine confirmed; final integer schedule, cap accounting, genesis construction and long-term incentives remain to be finalized |
| Burn | 5% of subsidy confirmed; provably unspendable output proposed, exact mechanism and consensus tests pending |
| Developer allocation | 5% of subsidy confirmed; fund allocation begins with ordinary public mining; 2-of-3 multisignature wallet confirmed; actual address/script, signers, custody and governance remain undecided |
| Network operation | Offline development profile prepared; live chain wiring, public network magic, seeds, host port checks and administrative signing authority remain outstanding |
| Launch | Public fair launch with zero premine confirmed; test-network rollout, release platforms, advance notice and public launch timing remain undecided |

Upstream values are inherited implementation details, not confirmed AustraByte design decisions. In particular, upstream payment destinations and administrative authority identifiers must be reviewed deliberately before an independent network is operated.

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

## Current implementation and rebranding status (12 December 2026)

The private development daemon and CLI, isolated chain validation, persistent local mempool, encrypted offline wallet, transaction signing and opt-in read-only local wallet RPC are implemented and verified through build #40. Earlier entries above describe their original milestones and are historical records, not the present runtime status. Public runtime activation, real-value spending and mining/GUI release integration remain disabled. The staged [rebranding migration](austrabyte-rebranding.md) follows this verified milestone; it preserves the pinned genesis and all agreed consensus parameters.

Rebranding stage 1 was verified in [build #41](https://github.com/STS-Mining/yerbas/actions/runs/48961788436): 404 native tests, 77 required AustraByte cases, 13,864 assertions, and both branding inventory and renamed headless archive gates passed. Stage 2 changes test and benchmark target names without changing consensus or test fixture data.

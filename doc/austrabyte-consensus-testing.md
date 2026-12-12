# AustraByte consensus implementation and security test record

## Status: stage 1, monetary rules (not a runnable AustraByte network)

The code in [src/consensus/austrabyte.h](../src/consensus/austrabyte.h) is a deterministic reference implementation of the agreed monetary schedule, collateral tiers, maturity and asset burn charge amounts. The new tests are included in the existing unit-test build manifest and can also run without compiling the full node. No production or test network has been configured to use the module yet. In particular, building this branch still builds Yerbas software with the original network identity and live consensus.

## Implementation decisions

- Native accounting uses eight decimal places (matching inherited atomic-unit representation; confirm before launch).
- Genesis height zero has zero scheduled issuance. Current heights 1 through 8,799 pay 90% miners, 5% burn, 5% development. Height 8,800 is the earliest normal split, and the launch split continues until the first positive eligible payout.
- Reward reductions take effect at current heights divisible by 555,555. Each era floors the prior subsidy multiplied by 4/5, in atomic units. Each non-miner share is floored; the miner receives the small remainder. These rounding rules are implementation proposals for review.
- Target spacing is now 120 seconds. The 30-target-day grace interval is 21,600 blocks. Collateral begins at 100,000 ABYTE and has six actual upgrade deadlines (68,800 / 86,800 / 107,800 / 134,800 / 168,800 / 209,800). The maximum is 1.8 million ABYTE. See the Smartnode rules for the mapping and registration starts. Overlapping grace-window rules are implemented offline; registration and migration integration remain outstanding.
- Coinbase maturity uses spend height minus creation height >= 50. Collateral UTXO confirmations use inclusive tip confirmations >= 50; registration confirmation and PoSe rules remain separate integration work.
- Scheduled allocation does not decide what to do when an eligible smartnode cannot be selected after activation. It does not authenticate scripts, validate actual block outputs, or include ordinary transaction fees.
- Scheduled gross issuance is an upper bound, not a UTXO balance or a chain state counter; additional issuance paths must be disabled or accounted for. The lifetime maximum under the implemented schedule is exactly 8,333,321,998.97222325 coins, leaving 66,678,001.02777675 below the 8.4 billion ceiling. The final positive subsidy is one atomic unit at block 63,888,824, and the first zero subsidy is at block 63,888,825 (approximately 243.10 target years). This is not a guarantee of future actual circulating supply.

## Reproduce the first tests

From repository root on a Linux machine with a C++ compiler and Boost headers installed:

```bash
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O1 -g0 \
  -fsanitize=undefined -fno-sanitize-recover=all \
  -DAUSTRABYTE_STANDALONE_TEST -Isrc \
  src/test/austrabyte_consensus_tests.cpp \
  -o /tmp/austrabyte-consensus-tests
/tmp/austrabyte-consensus-tests --report_level=detailed
```

Recorded local result, 12 December 2026: GCC 14.2.0, all 7 cases and 1,626 assertions passed; no undefined-behaviour diagnostic. Coverage includes zero issuance at genesis, reduction boundaries and terminal subsidy, phase transition and reward conservation, invalid preclassified allocations, lifetime upper bound, range checks, every collateral transition, maturity/confirmation boundaries, and asset charge amounts. This is a standalone module test, not a full-node build, transaction-validation test, fuzz campaign, peer-reviewed audit, or attack simulation.

After configuring/building the full upstream node, the new suite should be available via `src/test/test_yerbas --run_test=austrabyte_consensus_tests` and `make check`. The full build and these integrated test invocations have not been run in this environment because it cannot clone the GitHub repository directly.

## Revised schedule regression result

All four standalone suites were rebuilt and rerun after reducing launch collateral to 100,000 ABYTE and restoring the first actual upgrade, using GCC 14.2.0, C++11, warnings as errors and UBSan with recovery disabled: 22/22 cases and 8,286/8,286 assertions passed (monetary 1,626; reward transition 2,531; coinbase 3,949; smartnode 180). No UBSan diagnostic. These runs cover the new 8,800 boundary, every tier and overlapping grace window, expiry and supply conservation. The earlier ten-height profile smoke test was a historical run on the old schedule, not a native build. See [Smartnode rules](austrabyte-smartnodes.md) for deadline interpretation. The native fixtures remain unbuilt.

## Integration findings and release blockers

| Area | Finding / next implementation step |
| --- | --- |
| Chain separation | A separate zero-issuance development genesis is mined and pinned, with native GhostRider proof and independently verified block ID ([record](austrabyte-genesis.md)); full branch native tests and chain activation remain pending. An offline development fixture now has distinct magic, ports and address version bytes and excludes inherited seeds, chainwork, checkpoints and spork keys. Live runtime wiring, public parameters, datadir and historic exception audit remain outstanding. Do not enable AustraByte monetary code on any existing Yerbas chain. |
| Subsidy | Replace inherited height-dependent subsidy only in the new network. Its API takes previous height, whereas the new module takes current height; use an explicit safe conversion. Disable or explicitly account for governance/superblock and any extra issuance paths. |
| Amount bounds | Inherited src/amount.h MAX_MONEY is 21 million coins, not a supply counter. Audit native range checks, cumulative sums, conversions and all asset/native amount paths before setting the new network limit. Signed 64-bit range alone is not a proof that every intermediate expression is safe. |
| Coinbase validation | The shared output builder/validator now passes 5 standalone cases and 3,949 assertions, including exact amounts/scripts and malformed outputs. Native transaction adapter and regression tests are written but not built. See [coinbase validation](austrabyte-coinbase.md). Connect to miner/template creation and block validation with authenticated fees/payees/history; Existing miner.cpp calls FillBlockPayments and FounderPayment using a reward that includes transaction fees, whereas contextual founder checks compute a subsidy. Do not inherit this mismatch. |
| Smartnodes | Existing GetSmartnodePayment has a ten-node condition and refers to chainActive; audit candidate-branch selection and reorg behavior. The corrected pure helper extends 90% miner rewards until the first eligible payout at or after height 8,800 and leaves the share unissued only for subsequent missing payees. Four standalone transition cases / 2,531 assertions passed; candidate-parent payee selection and reward-record derivation are now implemented and pass six standalone cases / 180 assertions. Native adapter and EvoDB persistence tests are written but not built. Authenticated list reconstruction, registration/migration enforcement, native integration and real reorg/restart tests remain outstanding. See [Smartnode rules and history](austrabyte-smartnodes.md). Replace inherited collateral registration/payability schedules and verify eligibility on the correct chain state, including migration and spent collateral. |
| Maturity | Connect both 50-block requirements to spend validation and collateral UTXO checks. The existing deterministic registration confirmation counter is a separate quantity and must not be silently treated as collateral UTXO depth. |
| Assets | Integrate exact burn amounts in issuance/reissuance validators and wallet builders. Audit inherited other asset operations, fee categories and burn address/script, including unspendability and bypass paths. |
| Quorums | Require adequate functioning independent smartnodes and safe quorums before ChainLocks/InstantSend activation. Re-evaluate upstream spork governance and dynamic quorum exceptions. |
| Fee and fund policy | Approved fee policy: 100% ordinary fees to miners, 0.01 ABYTE/kB minimum relay fee. Dedicated 2-of-3 multisig fund, the corrected first-eligible reward transition (unissued only for subsequent missing payees), and 21,600-block grace period are recorded; the offline fund derivation utility passed seven Python tests and the original native multisig suite passed 123 assertions. See [fund design](austrabyte-fund.md). Actual keys, pinned fund script, new native tests, fee handling, migration and activation integration remain outstanding. |

## Required security tests before release

1. Full node compilation and all inherited unit and functional suites on supported Linux environments; investigate all failures.
2. Two or more isolated nodes: independent genesis/network identities, mining, propagation, restart and reindex, wallet transfer and recovery. Prove that peers from Yerbas cannot join.
3. Real malformed coinbase tests: over-mint, missing/underpaid burn or fund, fake burn destination, wrong smartnode payee, duplicated outputs, rounding, fee double-counting and unauthorized extra issuance. Invalid blocks must be rejected on all nodes even with valid PoW.
4. Reorganizations around heights 50/8800, each registration-tier start and upgrade deadline, and 555555: reconstruct exact payouts and maturity from candidate ancestry; ensure spent, immature and obsolete collateral does not qualify.
5. Asset creation/reissue/transfer tests: wrong or absent burn, incorrect amounts, unsupported operations, overflow, unauthorized reissue and native-supply conservation.
6. Fuzz transaction and block parsing/amount handling; sanitize full-node builds (ASan/UBSan), test malformed peer traffic, difficulty manipulation, low-hashrate reorgs and quorum failure/partition recovery.
7. Independent code review of every consensus path, reproducible release binaries, public launch preparation and a documented security threat model. Do not treat passing arithmetic tests as approval for mainnet launch.

## Native monetary integration

The original complete Ubuntu 24.04 headless build and native regression gate passed (run 48909714415, commit 1595f18edc8faea5c26cf3749aa99a25e1e9d05a, 33 required cases / 8,551 assertions). Stage 1 now routes the native subsidy, output/input limits, maturity and block fee arithmetic through explicit candidate monetary parameters, with checked addition before accumulation. See [native monetary integration](austrabyte-native-money.md). Live block connection, founder-payment fallback, mempool and mining template construction remain guarded. New native tests require a new build; the original result must not be attributed to the changed source.

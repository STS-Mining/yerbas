# AustraByte Smartnode eligibility and branch reward history

## Status

Implemented and tested the pure candidate-parent rules in [austrabyte_smartnodes.h](../src/consensus/austrabyte_smartnodes.h). [austrabyte_smartnodes_native.h](../src/consensus/austrabyte_smartnodes_native.h) provides unbuilt native list/UTXO and EvoDB adapters. Existing live Yerbas code and the verified AustraByte development genesis are unchanged. No live AustraByte chain is selectable.

## Collateral and registration

The user supplied six amounts (200,000; 350,000; 500,000; 800,000; 1,200,000; 1,800,000) and changed target spacing to 120 seconds. Align these with the six previously supplied deadline milestones (68,800; 86,800; 107,800; 134,800; 168,800; 209,800), retaining the previously confirmed starting collateral of 200,000. Thus height 68,800 is a no-change milestone for existing starting-tier nodes; there are five actual increases, with the permanent maximum of 1,800,000. The five actual deadlines are exclusive, and each new-registration tier starts 21,600 blocks before its deadline, preserving the previously approved 30 target days rather than preserving the old 43,200-block count. This mapping and grace interpretation are implementation decisions for review. Each registered tier retains its own deadline, even during an overlapping grace window; at 68,800 new registrations already require 350,000 while existing eligible 200,000 registrations can continue through 86,799. At 86,200 new registrations require 500,000, while both older tiers may still qualify until their own deadlines. Actual registration and migration enforcement remain outstanding. All height thresholds and target-time estimates are independent of actual wall-clock arrivals.

| Collateral (ABYTE) | Required for new registrations from height | Deadline for outgoing collateral (exclusive) |
| ---: | ---: | ---: |
| 200,000 | 0 | N/A (68,800 is a no-change milestone) |
| 350,000 | 65,200 | 86,800 |
| 500,000 | 86,200 | 107,800 |
| 800,000 | 113,200 | 134,800 |
| 1,200,000 | 147,200 | 168,800 |
| 1,800,000 | 188,200 | 209,800 |

The new collateral must be registered and reach 50 inclusive UTXO confirmations on the candidate parent before it can qualify for a reward. It need not wait an additional 50 blocks after registration if its collateral was already mature. Existing PoSe bans exclude candidates. Actual registration transaction validation, owner authorization, single-UTXO collateral replacement/re-registration, wallet workflows and migration rules remain to be integrated. This exact grace and registration interpretation is an implementation decision for review.

A node may register before reward start; the first payout cannot occur before height 8,800. One eligible node is sufficient for subsidy payments; quorum participation and the eventual ChainLocks/InstantSend safety thresholds remain separate. The proposed payment rule uses the parent list and pre-block UTXO state: a node spending its collateral in the candidate block could receive its last payment in that block, but cannot qualify from that spent collateral on the next parent. This matches the inherited parent-list timing and must be enforced and tested in real block processing.

## Selection and branch history

Use a complete deterministic list and UTXO snapshot for the exact candidate parent, not the local active tip, peer status, or miner-supplied flags. Check registered and actual collateral amounts, unspent status, age, registration history and payout script; reject malformed state, unresolved coins, duplicate registration IDs and collateral outpoints. Select the eligible node with the oldest effective payment height (maximum of last-paid, registration and revival heights), breaking ties by raw registration hash bytes, consistent with the inherited uint256 comparator. Update last-paid only for a positive, validated payout. A selected nonzero operator split with a positive reward fails closed rather than skipping the selected node; operator splits must be implemented or explicitly disallowed at registration before enabling the network. No extra split policy is approved by this change.

The first positive eligible payout on an ancestry records its height. On that block miners change from 90% to 60%; subsequent missing eligible payees leave the 30% unissued. On a branch where that first payout never occurred, miners remain on 90%. Derive the result from the shared coinbase validator. Each history record binds the exact block, parent, height and first-positive-payout height. A zero-rounded allocation cannot start history. Invalid outputs or inconsistent state return no record. Do not treat a failed lookup as proof that no Smartnodes qualify.

## Native adapter and persistence preparation

The adapter accepts an already authenticated parent list and coin view, checks their block identifiers/height, and iterates all entries without the inherited active-tip filter or eleven-node minimum. It does not authenticate completeness itself. A caller must distinguish a complete empty list from missing/corrupt database state. Inherited GetListForBlock may treat a missing diff as an initial empty list and calls global adaptive-quorum logic; it must be hardened for this chain before setting authentication flags. Actual on-chain provider transaction, collateral, ban and key validity checks are separate requirements. Never allow peers or a mutable configuration to provide the flags.

The versioned EvoDB record is stored under a separate abyte_reward_v1 namespace, keyed by the exact block hash. The only implicit initial state is the pinned development genesis. Missing or inconsistent non-genesis records fail closed. The proposed write helper checks the parent record and child identity and stages writes in the caller's existing EvoDB transaction; it does not commit the transaction. Invoke only after complete block validation and never on fJustCheck; coordinate with deterministic-list and UTXO commits under the normal locks. Disconnect may retain immutable hash-keyed records, but reconnect must revalidate; reindex must reconstruct records from valid blocks. Native tests exercise snapshot identity and flags plus staged write/rollback/read, duplicate staging and malformed record rejection. These native tests are registered but have **not** been compiled or run. Disk records are trusted derived local state, not cryptographic evidence of validity. Full crash/restart, replay, pruning, storage versioning and real fork/reorg validation remain required.

## Executed tests

Rebuilt and reran after the two-minute spacing and lower collateral change: GCC 14.2.0 / C++11, warnings as errors, UBSan with recovery disabled: **6/6 cases and 160/160 assertions passed**.

| Case | Assertions |
| --- | ---: |
| All collateral tiers and exact grace boundaries | 83 |
| Activation and 50 confirmations | 10 |
| Payee order and grace in selection | 12 |
| Incomplete/inconsistent parent state | 15 |
| Competing branches and invalid coinbase | 34 |
| Terminal zero-share history | 6 |

The competing-branch test models two distinct parent hashes and authenticated fixture snapshots with different registration state, and verifies branch-specific history and rewards, wrong-branch rejection, invalid coinbase rejection, subsequent outage and delayed first payout. It is not an actual multi-node reorg or database restart test.

Reproduce from repository root:

```bash
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O0 -g0 -fsanitize=undefined -fno-sanitize-recover=all -DAUSTRABYTE_STANDALONE_TEST -Isrc src/test/austrabyte_smartnode_tests.cpp -o /tmp/austrabyte-smartnode-tests
/tmp/austrabyte-smartnode-tests --report_level=detailed
```

After a full native build:

```bash
src/test/test_yerbas --run_test=austrabyte_smartnode_tests
src/test/test_yerbas --run_test=austrabyte_native_smartnode_tests
```

## Next integration gates

1. Compile the complete branch, run inherited and new native suites and fix any API/build issues. GitHub direct clone remains unavailable in the current environment.
2. Integrate the current-height subsidy, native amount/maturity rules, fund script, provider transaction registration/upgrade validation, authenticated parent-list reconstruction and the shared coinbase checks in miner/validation paths. Use identical selection for last-paid list updates and reward outputs; do not inherit chainActive-dependent checks or old founder/superblock rules.
3. Test full-block connect/disconnect, real reorg around first payout and tier boundaries, restart/reindex/pruning, operator payout policy and multi-node consistency before enabling the independent development network. Do not claim a production-ready Smartnode system from these offline tests.

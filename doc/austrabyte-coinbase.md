# AustraByte coinbase output validation

## Status

The standalone shared builder and validator in [austrabyte_coinbase.h](../src/consensus/austrabyte_coinbase.h) is implemented and tested. [austrabyte_coinbase_native.h](../src/consensus/austrabyte_coinbase_native.h) adapts the same rules to actual CMutableTransaction, CTransaction, CTxOut and CScript objects. Native adapter tests have been registered, but not compiled or executed in the current environment. Neither module is invoked by the existing block validator, miner, RPC or any live chain profile. The active Yerbas code is unchanged.

## Proposed development-only output format

| Position | Amount | Destination |
| --- | --- | --- |
| 0 | Exact miner subsidy plus all validated ordinary transaction fees | Miner-selected script, at most 10,000 bytes |
| Next, when positive | Exact 5% rounded burn share | Exactly OP_RETURN (hex 6a) |
| Next, when positive | Exact 5% rounded development share | Pinned P2SH multisig-fund script |
| Next, when positive | Exact selected smartnode share | Authenticated selected P2PKH or P2SH payee script |

A single miner output is always present, even at zero subsidy and fees. Zero-valued non-miner allocations are omitted. No extra outputs or over/underclaims are accepted. The comparison is positional and uses exact values and raw script bytes; it never sums attacker-supplied output amounts. Fees are separate from new issuance and bounded by the native gross ceiling together with the issued subsidy. Special fees are rejected in the development fixture until asset validation is integrated.

This canonical order, mandatory exact claim, one miner output, one smartnode output, P2SH fund format and normal v1/v2 native coinbase shape are implementation choices for review, not newly approved public-mainnet consensus. A real multisig requires a reviewed redeem script and independently controlled keys; a P2SH script shape alone proves nothing about its underlying spending rules. Test hashes are synthetic and must not be used to receive funds. The inherited optional operator-reward split and DIP3 coinbase payload must be addressed before activating the corresponding features.

## Reward start and chain history

The context takes a parent-history state and a resolved candidate-chain payee result. Unknown state, invalid phase combinations, missing required scripts and inappropriate special fees fail closed. Before height 8,800 the miner gets 90%. At or after that height, absent payees preserve 90% until the first positive eligible payout. That payout transitions history to Started and the split becomes 60/30/5/5. Subsequent absent payees receive no allocation and leave the 30% unissued; the miner stays at 60%. A zero-rounded share does not itself start the reward history. Ordinary fees always go to miners.

The helper returns the proposed next history only on successful validation. It does not itself authenticate the supplied history or eligibility, persist anything, or derive the selected smartnode. These must come from deterministic state on the actual candidate ancestry; never from local peer status or the untrusted transaction. Commit state only after successful complete block validation, and undo or reconstruct it on disconnect, reorg, restart, reindex and pruning.

## Executed tests

Compiled with GCC 14.2.0, C++11, warnings as errors and UBSan with recovery disabled.

| Standalone case | Assertions passed |
| --- | ---: |
| Launch and first payee | 63 |
| Outage and competing parent history inputs | 20 |
| Malformed outputs and redirected destinations | 71 |
| Context and fee bounds | 45 |
| All subsidy eras and terminal history | 3,750 |
| Total | 3,949 |

All 5 cases passed, including the rerun after the change to height 8,800. No UBSan diagnostic. Coverage includes positive first payout; launch extension; subsequent absence and recovery; conflicting parent histories at the same height (not a real reorganization); one-atomic-unit over/underpayment; incorrect burn, fund and smartnode scripts; missing and duplicate outputs; incorrect order; fee double-counting; amount and fee bounds; unresolved eligibility/history; and exhaustion of the subsidy.

Reproduce from repository root (compiler and Boost headers required):

```bash
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O0 -g0 -fsanitize=undefined -fno-sanitize-recover=all -DAUSTRABYTE_STANDALONE_TEST -Isrc src/test/austrabyte_coinbase_tests.cpp -o /tmp/austrabyte-coinbase-tests
/tmp/austrabyte-coinbase-tests --report_level=detailed
```

After building the native node test executable, run:

```bash
src/test/test_yerbas --run_test=austrabyte_coinbase_tests
src/test/test_yerbas --run_test=austrabyte_native_coinbase_tests
```

Native cases construct and serialize an actual coinbase, check its OP_RETURN unspendability, and attempt invalid transaction mutations. Their execution remains pending; the above recorded result is from the standalone suite only.

## Required integration before enabling the network

1. The 2-of-3 threshold is approved and offline script derivation is implemented ([fund design](austrabyte-fund.md)). Obtain three independently controlled development public keys, verify their spending and recovery, then pin the actual fund script; separately approve public-chain custody and keys. Do not use synthetic test destinations.
2. Candidate-parent selection, collateral eligibility and reward-history derivation now have passing standalone tests, and native list/UTXO and EvoDB adapters are written ([Smartnode rules](austrabyte-smartnodes.md)). Integrate authenticated list reconstruction, operator reward handling, registration/migration enforcement and persistence with disconnect/reindex/pruning tests. Unknown state must fail closed, not grant the launch split.
3. Wire the same builder into miner.cpp and validation into all relevant block-validation paths in validation.cpp. Integrate current-height subsidy, native amount ranges, 50-block coinbase maturity, exact ordinary fees and no extra governance issuance; retain contextual coinbase-height, script, proof-of-work and special-transaction checks. Do not rely on the inherited founder payment or IsBlockPayeeValid rules for AustraByte.
4. Update mining RPC/template output and Miningcore so all mandatory outputs and fees are represented correctly. Verify the proposed exact output order and underclaim behavior are compatible with pools; consider operator payouts and special commitment requirements before finalizing.
5. Build the entire node and run native regression and functional tests, including real malformed blocks, valid-PoW invalid-coinbase rejection, UTXO conservation, reorg, restart/reindex, and multiple independent nodes. The runtime remains disabled until these checks pass.

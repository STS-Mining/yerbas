# AustraByte native candidate coinbase payments (stage 2)

## Verified baseline

Ubuntu 24.04 build [48913589180](https://github.com/STS-Mining/yerbas/actions/runs/48913589180), commit 383895619b48e634cf6ea780622811a6fd9e1b45, completed successfully. Its reports verify all 38 mandatory AustraByte native cases and 8,651 assertions; the full native executable ran 365 cases. This result predates stage 2. The changed branch requires a new successful build.

## Implemented in native code

- The known-height contextual payment check now routes the offline AustraByte profile to its mandatory coinbase output rules instead of the legacy founder payment logic. It checks the exact zero-premine genesis separately, the serialized height and coinbase shape, exact positive burn and development outputs, permitted optional smartnode output, script sizes and checked amount totals. Passing this preliminary check alone is not sufficient for acceptance; the enclosing legacy entry point still returns an explicit disabled-runtime error.
- Consensus parameters have a pinned canonical 2-of-3 redeem-script field. It remains empty in the real profile. The new resolver verifies compressed curve keys, distinct keys, canonical ordering, the two-signature threshold and exact script bytes via the existing native fund helper, then derives the P2SH script. It never accepts a fund destination from a miner, mutable configuration or the candidate block. Disposable unit-test keys are not a live fund.
- The shared native parent context requires caller-authenticated list and UTXO state, and binds them to the same exact parent hash and height. It loads the corresponding reward-history record from EvoDB, refuses missing or inconsistent state, and snapshots it. It does not itself establish that the supplied list was reconstructed from every valid ancestral block; the actual caller must do that.
- `Payments::BuildCandidateCoinbase` in miner.cpp constructs a real native coinbase transaction from the shared payment plan, validated ordinary fees and selected payee. `Payments::CheckCandidatePayments` in validation.cpp enforces exact rewards on real candidate transactions, binds the result to the candidate's Merkle root and block ID, and derives a history record for the verified child. It never stages or commits a database record. Caller-supplied fees must already have been obtained from complete transaction input validation, not inferred from the claimed coinbase outputs.
- The native burn output is exactly OP_RETURN; the tests exercise the actual inherited UTXO cache's refusal to store it. The 5% burn and 5% development amounts, earliest reward height 8,800, waiting/outage policy, collateral schedule, 120-second target and lifetime subsidy schedule are unchanged.

## Tests and evidence

The new pure mandatory-payment rule suite was compiled locally using C++11, warnings as errors and UBSan. All 3 cases and 973 assertions passed (942 all-era/state comparisons, 24 mandatory output/bound checks, 7 precheck-versus-contextual checks). No UBSan diagnostic. Source blob hashes match the tested files.

```bash
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O0 -g0 -fsanitize=undefined -fno-sanitize-recover=all -DAUSTRABYTE_STANDALONE_TEST -Isrc src/test/austrabyte_payment_rules_tests.cpp -o /tmp/abyte-payment-rules-tests
/tmp/abyte-payment-rules-tests --report_level=detailed
```

Four additional native cases exercise canonical pinned-script resolution, genesis-parent binding, real UTXO-derived fees, real native coinbase output creation and burn UTXO exclusion, single-node selection, branch-history recording/outage, and malformed candidate payments. They use synthetic isolated ancestry and temporary databases, not real connected blocks; the new native cases have not yet been compiled or executed. The CI gate now requires 45 named AustraByte cases. Inspect the new run before counting any native success.

## Remaining integration gates

The chain selection, ConnectBlock, mempool and full BlockAssembler entry points remain disabled for ABYTE. The new candidate-only entry points are in the native mining and validation translation units but have not been wired into live block assembly/connection. Exact reward validation does not check proof of work, all scripts, sequence locks, asset rules or all other block validity conditions. An approved fund destination is not yet pinned. Native list reconstruction and registration/update checks must establish authenticated candidate parent state (the legacy missing-diff empty-list behavior is not safe), and a single selected node must be used for validated outputs and last-paid state. Wire the exact payment checks and verified fees into block connection, mining templates and transactional history updates only when these prerequisites are met. Resolve operator rewards, registration/migration, wallet/RPC amount accounting, assets and quorums. Exercise actual connect/disconnect, reorg, restart, reindex, and multi-node tests. No public launch or real fund payment is authorized by this change.

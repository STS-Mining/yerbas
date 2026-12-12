# AustraByte native candidate Smartnode registration (stage 3)

## Baseline

Ubuntu 24.04 run [48921103467](https://github.com/STS-Mining/yerbas/actions/runs/48921103467) at revision 0a5b6f01c79004212017d5c9a15c183f7604bde7 passed 45 required native cases and 9,739 assertions, and saved the dependency and compiler caches. This stage adds five required native cases, for 50 in total. The new cases are authored, not yet verified by a native build.

## Registration and grace rules

| Current registration begins (height) | Exact collateral (ABYTE) | Outgoing tier payment deadline (exclusive) |
| ---: | ---: | ---: |
| 1 | 100,000 | - |
| 47,200 | 200,000 | 68,800 |
| 65,200 | 350,000 | 86,800 |
| 86,200 | 500,000 | 107,800 |
| 113,200 | 800,000 | 134,800 |
| 147,200 | 1,200,000 | 168,800 |
| 188,200 | 1,800,000 | 209,800 |

The grace interval is 21,600 blocks (30 target days at 120 seconds). Every new registration, including a replacement, must use the exact tier at its candidate block height. Overlapping grace windows do not restart or extend an old registration's eligibility. Existing registrations retain their own original deadline. Collateral must have 50 inclusive confirmations at the parent before its node is eligible for payment. Registration itself may be submitted earlier. No changes to the schedule, issuance, subsidy, maturity or reward split are made.

## Native candidate implementation

- `Smartnodes::CheckCandidateRegistration` in providertx.cpp decodes the actual native provider registration payload and validates its type/version, owner/voting/operator keys, payout and collateral destinations, input-hash binding, operator split and exact collateral amount. Internal collateral is a spendable output of that transaction. External collateral must exist in the authenticated candidate-parent UTXO set, not the global active tip or a newly created in-block output; the latter can use the internal form. Reject missing/spent, out-of-range height, self-spent and wrong-amount collateral.
- For the offline candidate profile, external collateral uses the existing compact ECDSA ownership proof with a proposed chain-separated signing hash (serialized string "AustraByte/ProRegTx/v1", pinned genesis hash, serialized unsigned payload hash). This is a development protocol choice to avoid dependence on inherited address formatting and message magic. Wallet/RPC signing support and review of the public signing domain are still required. Disposable keys in tests are not production keys. Internal collateral uses the existing no-extra-signature form and requires validated funding-input scripts.
- Nonzero operator reward splits are temporarily rejected at registration until operator split accounting is implemented. An unset service starts banned, as in the inherited implementation. The offline candidate accepts valid IPv4/IPv6 service addresses with nonzero ports, without inheriting active-tip sporks or legacy port policy. Public service/routability and quorum policy require separate review.
- `Smartnodes::BuildCandidateSmartnodeList` in deterministicmns.cpp uses the actual candidate-payment verifier with authenticated parent list/UTXOs, parent reward history, pinned fund script and already-validated fees. It checks the candidate's registration transactions, detects repeated input spends and registration conflicts, rejects new collateral spent anywhere in that block, applies registrations and spent-collateral removals to a private child-list copy, and increments the last-paid height only for the node actually paid a positive reward if it survives. The current-tier external replacement retains the inherited fresh-registration and fresh-key requirement. An eligible parent node can receive its final payment in the block that removes it. No partial transition is returned on failure.
- The explicit ABYTE `CheckTxInputs` path permits ordinary fee accounting for provider registration transactions (normal inputs minus outputs, special fees zero), with payload/ownership validation separate. Other special transaction types remain blocked. The legacy chain behavior is retained. No live ConnectBlock, mempool, or full mining template guard has been removed.

## Required native cases

1. All seven collateral amounts at every registration boundary, including overlaps, off-by-one amounts and overflowing candidate height.
2. Real external collateral ownership signatures, candidate-parent state binding, wrong signer, altered payload/input, cross-genesis signature rejection, spent collateral and ordinary fee calculation.
3. Malformed provider payload, wrong type/version, invalid output index, unsupported operator split, key reuse, unspendable collateral and improper internal signature.
4. Real candidate payment plus native registration-list construction, actual positive-payee last-paid update, unchanged parent, absent database write, missing authentication, new collateral spend conflicts, duplicate registrations/keys and malformed coinbase.
5. Upgrade from the 100,000 tier, old registration's grace expiry without reset, coexistence and spending of the old collateral with the new 200,000 registration.

These tests use isolated synthetic ancestry, disposable keys and an in-memory database. The caller must establish complete authenticated parent state and full funding-transaction/script/fee validity; matching hashes and heights alone are insufficient. The candidate transition is not a full connected block. Provider updates/revocations, operator reward split support, confirmed-hash/quorum logic, strict list reconstruction, atomic EvoDB list/history writes and real connect/disconnect/reindex/restart testing remain unfinished. Do not enable the daemon profile or use these tests as live network launch authorization.

## Subsequent management stage

The registration revision passed its native gate (run 48924550670; 50 required cases, 10,303 assertions). The later [candidate management stage](austrabyte-native-management.md) implements service/registrar/revocation updates and their fee accounting. The earlier scope/remaining-work notes describe stage 3, not the later implementation. Live activation remains disabled.

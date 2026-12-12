# AustraByte native monetary integration (stage 1)

## Baseline and scope

The full native baseline build passed at revision 1595f18edc8faea5c26cf3749aa99a25e1e9d05a on Ubuntu 24.04 x86-64 (GitHub Actions run [48909714415](https://github.com/STS-Mining/yerbas/actions/runs/48909714415)). The gate verified 33 required AustraByte cases and 8,551 assertions, the native all-suite invocation completed successfully, and Python fund/report and genesis checks passed. This is the last verified full build before this stage.

This stage changes actual native code paths, but deliberately does not enable a live network. Only the offline AustraByte chain-parameter fixture marks its monetary rules as AustraByte. Existing main, test, devnet and regtest profiles remain legacy by default. No daemon/CLI selection or data-directory change is added.

## Integrated native functions

| Native entry point | Stage 1 behavior |
| --- | --- |
| GetBlockSubsidy | Routes the ABYTE profile to the deterministic current-height subsidy. Widens the inherited previous-height argument before adding one. Zero governance subsidy. |
| Consensus::NativeMoneyLimit | Returns the 8.4-billion atomic-unit-scaled limit for ABYTE and the unchanged legacy 21-million limit otherwise. The asset limit remains separate. |
| CTransaction::GetValueOut | Adds an explicit limit overload with overflow-safe accumulation. The no-argument legacy overload retains its original limit. |
| CheckTransaction | Adds an explicit candidate-parameter overload. CheckBlock and AcceptToMemoryPoolWorker use it; older callers retain the legacy default until audited. |
| Consensus::CheckTxInputs | Checks candidate limits and coinbase maturity, validates both input/output totals and fees, and rejects unsupported ABYTE special transactions. The existing overload delegates using active parameters. |
| GetCoinbaseMaturity | Returns 50 for the ABYTE fixture, and retains legacy maturity and its private fast-testnet option. |
| ConnectBlock fee accumulation | Bounds each addition before evaluation instead of checking a potentially overflowing sum. Preserves the legacy signed-special-fee accumulator behavior. |
| CheckBlock cache | Does not treat a legacy cached structural check as a valid ABYTE monetary check, and does not cache the offline ABYTE result. |
| BlockAssembler subsidy lookup | Uses its own chain parameters instead of the global selection. |

The cap used for transaction and aggregate range checks is a sanity limit, not a supply counter. A structural transaction check accepting an amount below the cap does not authorize minting it. Real supply enforcement additionally requires exact coinbase validation, fee conservation, all special-transaction and governance issuance restrictions, and authenticated candidate chain state. This stage does not claim those paths are complete.

The inherited chain uses the same valid-amount bounds as before; reject out-of-range totals before summing rather than after. Existing wallet, UTXO statistics, fee-rate arithmetic, RPC formatting, asset and quorum paths still require review. In particular, no-argument MoneyRange, GetValueOut and older CheckTransaction callers still use the legacy limit. They must be migrated or proved not relevant before enabling the profile. The legacy private-testnet maturity option still follows the active legacy profile. Assets/special transactions and their separate fees have not been integrated.

## Fail-closed runtime

CreateChainParams/CreateBaseChainParams still reject the offline chain. Additional guards in ConnectBlock, CheckBlockFounderPayment, AcceptToMemoryPoolWorker and BlockAssembler::CreateNewBlock prevent accidental use of incomplete ABYTE live validation, legacy founder payouts or legacy template construction. These are mandatory release blockers, not flags for an operator to bypass. No test fund script or actual keys have been pinned. No node has been started or installed.

## Verification

- Independently compiled the exact new amount.h in GCC 14.2.0 with C++11, warnings as errors and UBSan. A wider integer reference compared 100,845 boundary and randomized checked additions, including negative values and signed 64-bit extremes, and verified failed additions do not change the accumulator. All comparisons passed, with no UBSan diagnostic. The legacy and asset limits were also checked.
- Five new native regression cases are registered in austrabyte_native_money_tests and required in the CI report manifest: actual native subsidy boundary routing and legacy isolation; checked accumulation; real transaction and block structural amount checks (including a preexisting cache flag); UTXO-based maturity/fee checks; and live path guards. These are authored tests, not yet a passing native result. The complete changed branch must build and pass its own native gate.
- The original full native result remains a verified baseline only.

## Next stage

Implement a single trusted, branch-specific reward context in native miner and full-block validation, using authenticated parent snapshots, a separately approved test-only pinned fund script, exact subsidy/fee/burn output checks and durable EvoDB reward history. Audit other native monetary call sites and special fee and issuance arithmetic. Add real block acceptance and rejection, connect/disconnect, reindex and multi-node tests. Keep the live profile disabled until the required integration and evidence exist.

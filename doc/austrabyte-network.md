# AustraByte (ABYTE) development network identity

## Status

The user approved the ABYTE ticker and proposed network/consensus settings. The offline native parameter fixture in `src/chainparams_austrabyte.h` binds the verified genesis and does not derive from any existing chain profile. `src/consensus/austrabyte_network.h` defines the approved defaults and the missing-smartnode allocation helper. No daemon chain selection is added. Do not operate the current Yerbas binary as AustraByte.

| Item | Approved or proposed development value |
| --- | --- |
| Project / ticker | AustraByte / ABYTE |
| Executables | austrabyted, austrabyte-cli, austrabyte-qt (approved future names) |
| Linux data directory / config | ~/.austrabyte / austrabyte.conf (approved future paths) |
| P2P / RPC default | 17420 / 17419 |
| Development profile ID | austrabyte-dev (offline only) |
| Development wire magic | a7 b9 e3 d1 |
| P2PKH version | 23 (addresses always begin A) |
| P2SH / WIF versions | 55 / 151 |
| Extended public / private key version bytes | 04ab7920 / 04ab75e6 |
| Development derivation coin type | 1 (test use only; public coin type pending) |
| Development genesis nonce | 4365 |
| Development genesis block ID | d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7 |
| DNS/fixed seeds | None |
| Checkpoints | Block 0 only |
| Minimum chain work / assume-valid | Zero / zero |
| Inherited spork/founder keys | None |
| Runtime selection | Disabled |

The chosen magic, P2SH/WIF/extended key prefixes, development coin type, retarget window and provisional PoW limit are implementation defaults, subject to review before enabling any live network. Use separate public genesis and network magic. Address namespaces and ports must be checked against other projects and the operator's host before use. No global exclusivity of the ticker or ports is claimed. Do not open RPC publicly. The future public and development deployments should use nonconflicting host ports and distinct data directories. The current repository remains STS-Mining/yerbas, branch new-coin; rename/migration and executable builds are separate work.

## Approved policies

- Eight decimal places; 0.01 ABYTE per kB minimum relay policy (not a mandatory consensus fee).
- Ordinary transaction fees go entirely to miners, separate from the subsidy split.
- Smartnode payouts cannot start before height 8,800. If no eligible node has ever qualified for a payout on the candidate chain, miners continue receiving 90%, even beyond that height. At the first eligible payout, the split becomes 60/30/5/5. If no eligible node remains after rewards have started, leave the 30% share unissued (retained post-start policy, subject to review). Eligibility and prior reward-start state must be derived from candidate ancestry. An unresolved state fails closed.
- Two-minute target spacing and 21,600-block collateral grace period (30 target days), with a permanent collateral maximum of 1.8 million ABYTE; overlapping grace windows use each tier's own exclusive cutoff. See [Smartnode rules](austrabyte-smartnodes.md). Actual registration, reorg and migration integration remain outstanding.
- Dedicated 2-of-3 multisig development fund confirmed; public-key derivation helper prepared ([fund design](austrabyte-fund.md)); actual signers, scripts and key custody remain pending.
- No governance superblock issuance. Asset creation remains deferred until validated. ChainLocks and InstantSend remain disabled in this fixture until adequate quorums and integration.

At block 8,800, if no eligible payee has appeared yet, the miner receives 2,700, 150 are burned and 150 are allocated to the fund. After the first eligible payout, if none qualifies on a later block, the miner receives 1,800, 150 are burned, 150 go to development and 900 remain unissued at the initial subsidy. Ordinary fees go to miners separately. The scheduled gross supply ceiling is unchanged.

## Testing

Historical smoke test before the schedule revisions: compiled the pure network-policy header with GCC 14.2.0, C++11, warnings as errors and UBSan. Checked the approved constants and both eligible/absent allocations at heights 0, 1, 99,999, 100,000, 100,001, 525,600, 555,554, 555,555, 63,888,824 and 63,888,825. All assertions passed. Independently checked the full possible Base58Check numeric range for version 23: both extrema encode to a 34-character string beginning A. The native test suite is registered but not compiled or run against the full branch in this environment; it checks profile separation, empty authority/seeds, fixed genesis, rejection of normal chain selection, address acceptance/rejection and message-magic isolation using the actual native APIs.

Once configured and built, run:

```bash
src/test/test_yerbas --run_test=austrabyte_network_tests
src/test/test_yerbas --run_test=austrabyte_genesis_tests
src/test/test_yerbas --run_test=austrabyte_consensus_tests
```

The entire node remains unbuilt here. The offline fixture must never be passed to production validation, peer startup or wallet initialization before integration. Legacy collateral methods, founder rules, subsidy, maximum-money checks, assets and quorum logic remain unchanged in the active Yerbas chain.

### Reward-start clarification tests

Reran the standalone reward-transition suite after changing earliest activation to 8,800 with C++11, warnings as errors and UBSan: **4/4 cases, 2,531/2,531 assertions passed**. Checks cover extended launch rewards, first eligible payout, later absence, invalid/unknown reward states and conservation through every subsidy era. The earlier ten-height absent-payee test predates this correction. Reproduce with:

```bash
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O0 -g0 -fsanitize=undefined -fno-sanitize-recover=all -DAUSTRABYTE_STANDALONE_TEST -Isrc src/test/austrabyte_reward_transition_tests.cpp -o /tmp/austrabyte-reward-transition-tests
/tmp/austrabyte-reward-transition-tests --report_level=detailed
```

The standalone suites were rerun after the two-minute spacing and lower collateral revision. The native suite is registered but the full node has not been built. Real candidate-chain eligibility and activation history, reorgs, and actual coinbase validation remain outstanding.

## Coinbase implementation progress

The shared coinbase output builder and validator are now implemented and tested offline, with exact destination scripts and amounts, fee separation, overflow checks and fail-closed reward-start inputs. A native transaction adapter and additional native regression tests are registered but not yet compiled. See [coinbase validation](austrabyte-coinbase.md).

## Smartnode implementation progress

The offline [Smartnode eligibility and reward-history module](austrabyte-smartnodes.md) has passed 6 standalone cases / 180 assertions. Native parent-view and EvoDB adapters are prepared but not compiled. The live chain remains disabled.

## Next implementation gate

Integrate the shared deterministic coinbase builder/validator with authenticated candidate-chain smartnode selection, durable reward-start history, explicit test-only fund script, native amount checks, 50-block maturity, and approved fee separation. Verify malformed and reorg boundary cases, prevent inherited extra issuance, and ensure every live chain entry point uses independent data/config/network settings. Only then register an explicitly opt-in isolated development network and build/test two nodes. Do not introduce public signing keys or publish a runnable release before review.

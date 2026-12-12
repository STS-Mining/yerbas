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
- No eligible smartnode after height 100,000: leave its 30% unissued. The eligible and absent subsidy calculations share the existing deterministic schedule; no fee or extra issuance is added.
- 43,200-block collateral upgrade grace period. Actual registration, previous-tier qualification, cutoff, reorg and migration rules need design and enforcement.
- Dedicated multisig development fund; signers, threshold, scripts and key custody still need to be established.
- No governance superblock issuance. Asset creation remains deferred until validated. ChainLocks and InstantSend remain disabled in this fixture until adequate quorums and integration.

At block 100,000 with no eligible node, the miner receives 1,800, 150 are burned, 150 are allocated to the fund, and 900 remain unissued. The total scheduled gross coinbase issuance in that case is 2,100 ABYTE, excluding ordinary fees. This policy has no effect on the gross supply ceiling.

## Testing

Executed locally: compiled the pure network-policy header with GCC 14.2.0, C++11, warnings as errors and UBSan. Checked the approved constants and both eligible/absent allocations at heights 0, 1, 99,999, 100,000, 100,001, 525,600, 555,554, 555,555, 63,888,824 and 63,888,825. All assertions passed. Independently checked the full possible Base58Check numeric range for version 23: both extrema encode to a 34-character string beginning A. The native test suite is registered but not compiled or run against the full branch in this environment; it checks profile separation, empty authority/seeds, fixed genesis, rejection of normal chain selection, address acceptance/rejection and message-magic isolation using the actual native APIs.

Once configured and built, run:

```bash
src/test/test_yerbas --run_test=austrabyte_network_tests
src/test/test_yerbas --run_test=austrabyte_genesis_tests
src/test/test_yerbas --run_test=austrabyte_consensus_tests
```

The entire node remains unbuilt here. The offline fixture must never be passed to production validation, peer startup or wallet initialization before integration. Legacy collateral methods, founder rules, subsidy, maximum-money checks, assets and quorum logic remain unchanged in the active Yerbas chain.

## Next implementation gate

Implement a shared deterministic coinbase builder and validator with candidate-chain smartnode selection, exact burn script, explicit test-only fund script, native amount checks, 50-block maturity, and approved fee separation. Verify malformed and reorg boundary cases, prevent inherited extra issuance, and ensure every live chain entry point uses independent data/config/network settings. Only then register an explicitly opt-in isolated development network and build/test two nodes. Do not introduce public signing keys or publish a runnable release before review.

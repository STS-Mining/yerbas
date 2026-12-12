# Austrabyte development genesis

## Status

A zero-issuance block-0 candidate has been constructed, serialized independently and recorded in [genesis-development.json](../contrib/austrabyte/genesis-development.json). **Its GhostRider nonce has not yet been mined or verified.** The nonce-zero block ID is not a valid-proof assertion. No active network has been modified.

The Python serializer independently reproduced the original Yerbas genesis transaction Merkle root and block ID, then passed its checks for the new candidate, serialization length, alternate nonce and invalid nonce range. This is a structural test, not a GhostRider test. The C++ constructor and native test have been added to the unit-test build but have not been compiled here because the build environment cannot clone the complete repository.

## Provisional development parameters

| Field | Value |
| --- | --- |
| Height | 0 |
| Message | 12/Dec/2026 Austrabyte development genesis - zero premine |
| Timestamp | 1796994000 (2026-12-12 00:00:00 AEDT / 2026-12-11 13:00:00 UTC) |
| Version | 4 |
| Previous hash | 32 zero bytes |
| Compact PoW target | 0x20001fff (same as inherited Yerbas genesis) |
| Coinbase output | 0 atomic units, OP_RETURN (provably unspendable) |
| Merkle root | a981a0b52e5e5e500df46c873cbeb7b23c1bc57d2dc8b06a585e802bd09d0349 |
| Nonce | 0, unmined candidate only |
| Nonce-zero block ID | 04a02d031aed374b3075dbd8cbbd9ce1f9a62dc94ba87d81ab881ff2ba98bad5 |
| GhostRider hash | Not yet verified |

The date, message, version and inherited compact target are development defaults chosen for review, not an announced public launch or a final launch-difficulty decision. A future public genesis must use its own approved timestamp/message and parameters, and the network must be isolated before any mining.

## Reproduce the structure

From repository root, Python 3 requires only its standard library:

```bash
python3 contrib/austrabyte/genesis_candidate.py
```

This checks the old and new serialization and prints the candidate in JSON. Use `--nonce N` after a valid nonce is obtained to independently verify the corresponding block ID and serialized block. The script deliberately does not report any proof of work as verified.

## Mine the actual development genesis offline

Build the existing native unit-test binary using the repository's usual build system. See the upstream documentation and build workflow for dependencies. The following commands are for a configured source checkout with compiled tests:

```bash
src/test/test_yerbas --run_test=austrabyte_genesis_tests/zero_premine_and_independent_serialization
AUSTRABYTE_MINE_GENESIS=1 src/test/test_yerbas \
  --run_test=austrabyte_genesis_tests/mine_development_genesis --log_level=message
```

The second test is opt-in and starts at nonce zero, using `CBlockHeader::ComputeHash()` (native GhostRider) and `CheckProofOfWork()`, not the double-SHA-256 block ID. It verifies the original genesis as a native hashing control, searches up to 100,000 nonces at the unchanged target, independently repeats the winning hash calculation, checks the unspendable zero-value output, and prints nonce, Merkle root, block ID, GhostRider hash and serialized block. If the search fails, stop rather than substituting an unverified nonce. No daemon, wallet or peer connection is required to run these tests. Review the results against the independent Python serialization before recording final development constants.

## Before enabling the network

Do not replace an existing Yerbas genesis or start a daemon from this branch expecting it to be Austrabyte. Next, pin a verified development nonce, block ID and Merkle root; add native tests that verify that fixed tuple; implement a separate network identity including magic, ports, data directories, seeds, checkpoints, address prefixes and authority keys; and integrate Austrabyte consensus rules. Exercise actual block validation and cross-network isolation. Use a separate genesis for public mainnet after the public-launch plan and difficulty are approved. The fair launch has no spendable genesis or premine; ordinary mining rewards begin only on the approved public network.

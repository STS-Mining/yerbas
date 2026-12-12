# STSBIT development genesis (original Austrabyte fixture)

## Status: mined and verified, not activated

A distinct zero-issuance development genesis block has been mined with the exact GhostRider implementation in the official Yerbas Core v4.0.1.7 build, and its block ID, Merkle root, header serialization and proof are pinned in [genesis-development.json](../contrib/austrabyte/genesis-development.json) and [the C++ constructor](../src/consensus/austrabyte_genesis.h). No active chain has been changed. The project was renamed from Austrabyte to STSBIT on 12 December 2026. The message, serialized bytes, nonce and hashes below are intentionally unchanged; changing the embedded text would invalidate the recorded proof. The final public STSBIT genesis will be generated separately.

## Verified development parameters

| Field | Value |
| --- | --- |
| Height | 0 |
| Message | 12/Dec/2026 Austrabyte development genesis - zero premine |
| Timestamp | 1796994000 (2026-12-12 00:00:00 AEDT / 2026-12-11 13:00:00 UTC) |
| Version | 4 |
| Previous hash | 32 zero bytes |
| Compact PoW target | 0x20001fff (inherited Yerbas genesis target) |
| Coinbase output | 0 atomic units, OP_RETURN (provably unspendable) |
| Nonce | 4365 |
| Merkle root | a981a0b52e5e5e500df46c873cbeb7b23c1bc57d2dc8b06a585e802bd09d0349 |
| Block ID (double SHA-256) | d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7 |
| GhostRider proof | 001b97bd7603c15923718761c945e7559b6deb5d2351e4925027db228e08eb55 |
| Expanded PoW target | 001fff0000000000000000000000000000000000000000000000000000000000 |

The Genesis date, message, version and initial compact target are chosen development defaults, not an announced public launch or final mainnet launch-difficulty decision. A future public genesis should use its own approved parameters and timestamp and be isolated from any development chain. The fair-launch design requires zero spendable genesis allocation and no private mining period.

## Executed validation, 12 December 2026

The independent Python serializer first reproduced the original Yerbas genesis Merkle root and block ID. It then verified the new transaction, fixed block header, zero-value output, 80-byte header, nonce-dependent block ID and nonce range. The unmodified native hashing functions in the official release build also returned the same block ID and a GhostRider proof below the compact target.

The native binary was the x86-64 Ubuntu 24 test executable from the official [build run 46464609710](https://github.com/The-Yerbas-Endeavor/yerbas/actions/runs/46464609710) at source commit 08110fb8d0757bac4661fe240485b93f2c7a1646, artifact 15404627164 (yerbas-ubuntu24-test-executable). SHA-256 of the extracted test_yerbas executable: 95d969fb9aa12423106f102c91af3785c062b1543277193f6f11d449f2c79b41. The build artifact was used because direct GitHub cloning is unavailable in the current build environment. An offline local launcher invoked its native CBlockHeader::ComputeHash() and GetHash() directly, replacing only the entry to the test executable's main function for this process; the hashing code was not patched. Native ABI offsets were confirmed from the release executable's symbol table and disassembly. No wallet, daemon or peer connection was used.

| Check | Result |
| --- | --- |
| Original genesis native GhostRider positive control | Pass (000b0c615390bab1a05b70eb8f2a2295ad4d04727455a318bc933b8eaba095ec) |
| Independent serialization compared with inherited block ID and Merkle | Pass |
| Native GhostRider search at 0x20001fff | Pass, nonce 4365 |
| Winning hash repeated in a separate process | Pass |
| Independent unsigned target comparison | Pass |
| Native GetHash vs independent Python block ID | Pass |
| Altered nonce 4364 | Rejected by target comparison |
| Zero-value OP_RETURN output / no spendable genesis | Pass by construction and independent serialization |
| Newly added native C++ regression tests and full node build | Pending; not run on the complete branch |

## Reproduce the structure

From repository root, Python 3 requires only its standard library:

```bash
python3 contrib/austrabyte/genesis_candidate.py
```

This constructs the pinned nonce 4365 block, checks the old and new serialization and prints its data in JSON. It deliberately does not claim to calculate GhostRider; compare the serialized data against the pinned verified record. Use `--nonce N` to inspect a different candidate.

## Native verification and optional re-mining

Build the existing native unit-test binary using the repository's usual build system. See the upstream documentation and build workflow for dependencies. The following commands are for a configured source checkout with compiled tests:

```bash
src/test/test_yerbas --run_test=austrabyte_genesis_tests/zero_premine_and_independent_serialization
src/test/test_yerbas --run_test=austrabyte_genesis_tests/verified_development_genesis
AUSTRABYTE_MINE_GENESIS=1 src/test/test_yerbas \
  --run_test=austrabyte_genesis_tests/mine_development_genesis --log_level=message
```

The new fixed-proof test uses the branch's own native CBlockHeader::ComputeHash() and CheckProofOfWork() with the inherited compatible PoW limit. It checks the original genesis, the new pinned nonce, exact block ID, Merkle root, proof, unspendable output and a known invalid neighboring nonce. The optional search starts at zero and tries up to 100,000 nonces using the actual native GhostRider implementation. These tests have been added to the build manifest but have not been compiled or executed against the modified branch here. Re-run on all supported architectures before release.

## Before enabling a network

Do not replace the existing Yerbas genesis or start a daemon from this branch expecting it to be STSBIT. Next implement a separate development network identity, including independent magic bytes, ports, data directories, seeds, checkpoints, address formats, and administrative keys. Integrate STSBIT monetary consensus and real coinbase validation, then exercise multi-node isolation, actual mining and transfers. The pinned development genesis is an offline verified artifact, not an active network or a public launch.

# AustraByte rebranding migration

This is a staged source and build migration on `new-coin`, based on the verified private development runtime at build #40. It is not a search-and-replace of consensus-critical data. Preserve all existing copyright/third-party notices, accurate historical upstream references and the pinned development genesis bytes. The original upstream README and repository history remain historical evidence.

## Stage 1 — internal build identity

Rename internal project static libraries and their Automake target variables:
`libaustrabyte_server.a`, `libaustrabyte_common.a`,
`libaustrabyte_consensus.a`, `libaustrabyte_cli.a`,
`libaustrabyte_util.a`, `libaustrabyte_wallet.a`,
`libaustrabyte_zmq.a`, `crypto/libaustrabyte_crypto_base.a`
and optional SIMD archives, `qt/libaustrabyteqt.a`.
All existing library source lists and linker relationships are preserved.
The headless gate checks the required outputs and all previously required native/runtime tests. Optional Qt/ZMQ/SIMD configurations still need their own coverage.

The build gate produces a branch-wide text and filename inventory using `python3 ci/audit_austrabyte_branding.py`. It scans tracked regular UTF-8/UTF-16/UTF-32 text files, lists old product/ticker matches by file and line numbers, and reports binary, unknown-encoding, nonregular and LFS entries for manual review. Notice-line classification is a heuristic, never permission to delete or relabel authorship. The inventory intentionally reports historical references and its own matching patterns. It does not scan ignored generated files or inspect artwork visually; a successful inventory marker does not mean the migration is finished.

## Remaining stages

1. Rename test/benchmark executables, test harness filenames and includes, and update all test entry points and CI scripts consistently.
2. Migrate package/build identifiers, config header names and generated-file references. Review the public shared consensus ABI and its symbols separately; avoid silent binary-incompatible substitution.
3. Separate or retire the inherited network entry points before assigning production AustraByte binary names. The existing private `austrabyted` and `austrabyte-cli` are not aliases for inherited executables. Keep public runtime disabled.
4. Migrate configuration/data-directory names, user-facing logs/RPC strings, translation resources, UI assets, icons, installer and package metadata. Verify actual binary images separately. Do not silently access or migrate existing upstream wallets/configuration.
5. Review every remaining tracked match and path against a narrow explicit list of copyright, provenance/history and immutable consensus-data exceptions. Add a final zero-unapproved-reference gate and separately verify generated output and GUI/package builds.
6. Repository rename to `STS-Mining/austrabyte` is last, after reviewing branch isolation, existing repository consumers, CI links and remotes. This stage leaves the current repo and main unchanged.

Rebranding alone must not alter network magic, genesis, chain selection, monetary rules, transaction validity, reward schedule or smartnode collateral. Never give inherited public-network binaries AustraByte names just to satisfy a text search. Miningcore integration and public testnet remain later gated work.

# AustraByte persistent candidate state (stage 5)

## Baseline

[Build 48925460855](https://github.com/STS-Mining/yerbas/actions/runs/48925460855) at bd62332a6c2617ba6f9dce3dde0f29d7c22d68d1 passed 54 required native cases, 10,491 assertions and the complete 381-case native invocation in 3m01s. Both caches restored, 98.9% compiler hits. The changed revision adds three mandatory cases, for 57 total; these tests have not yet run natively.

## Storage and recovery

The new offline Persistence namespace records a canonical full deterministic Smartnode list per validated candidate block in the separate versioned abyte_state_v1 namespace. Each record binds the block and parent hashes, height, cumulative registration count, first payment height, paid node ID, previous record digest and sorted serialized native nodes. The envelope checksum detects accidental corruption. The companion reward record and separate active tip marker are staged within the same existing EvoDB transaction. The only implicit list/history is the exact pinned development genesis; an explicit genesis initialization sets the tip marker. Missing records never mean an empty list.

Before calling the native list insertion method, decoding checks unique node IDs, internal IDs, collateral outpoints, owner/operator keys and service properties, state heights, collateral tier, payout shape, operator status and reward history. It rejects incorrect record version, checksum, trailing bytes and noncanonical order or encoding. ReadState checks the immediate parent digest and history extension. AuditAncestry walks back to genesis and checks the whole stored sequence; it is intended for a future startup audit, not automatically run on every block. This is local consistency checking, not cryptographic proof of valid block ancestry. A party that can arbitrarily rewrite the local database and recompute all digests is outside the protection of a checksum.

StageCandidate loads the stored active parent, verifies parent coins and derives the child list using the existing candidate payment/registration/management transition. It verifies surviving collateral against the supplied post-block view, requires a caller attestation of full block validation, and refuses conflicting previously recorded children. justCheck never writes. StageDisconnect requires the current recorded tip and authenticated restored parent UTXOs; it moves the marker back without discarding competing branch records. Reconnection must reproduce the retained record byte-for-byte. Caller must hold chain locks and open a transaction, and roll it back on any failed or exceptional operation. No automatic live call site has been added.

CEvoDB gains an explicit-path constructor so regression tests can close and reopen an actual isolated LevelDB directory. The existing constructor delegates to the same inherited path behavior. The database changes are atomic within EvoDB, not across the separate coins/block databases. A clean close/reopen test is not a sudden power-loss or crash recovery test. Full UTXO undo, flush coordination, recovery after interrupted writes, pruning and actual reindex integration remain outstanding.

For this development stage, full snapshots are chosen for simple auditable recovery; disk growth is proportional to block count times node count. Compact diffs/checkpoints and retention policy must be designed before large-scale deployment. The local checksum and parent linkage do not authenticate caller-supplied coins or replace full proof-of-work, script, fee, special-transaction and block validation. Tests use synthetic funding/ancestry, never a real active network.

## Mandatory native tests

- Genesis initialization, validation attestation, just-check isolation, failed candidate, current transaction rollback and committed list/history/tip consistency.
- Real on-disk LevelDB close/reopen with nonempty registered list, matching collateral, branch disconnect/sibling selection/reconnect, rollback and deterministic retained records.
- Missing state or reward record, checksum corruption, malformed version or trailing payload, missing deeper ancestry, and rejection of inconsistent disconnect.

No monetary parameters or live network selection have changed. Next: connect the candidate storage and validation to a separately isolated development runtime; review test-only fund pinning and full block/UTXO validation, then test real connection/disconnection and restart/reindex. No public launch authorization.

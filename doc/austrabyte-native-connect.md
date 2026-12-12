# AustraByte isolated native block connection (stage 6)

## Baseline

[Build 48926076330](https://github.com/STS-Mining/yerbas/actions/runs/48926076330) at 91fdc551f71098f36a352525e8ce37dbd99d983d passed 57 required native cases / 10,604 assertions and the 384-case full native invocation. It completed in 8m55s with 85.68% compiler cache hits. The changed revision adds three required cases (60 total), plus a separate real first-block mining smoke test. Neither the new tests nor the new mined candidate have yet been verified by CI.

## Isolated connector

Development::Connect in consensus/austrabyte_native_connect.h uses the exact pinned offline development parameters (only the fixture fund redeem script is supplied separately), stored parent state and the parent UTXO cache. It prepares a private UTXO overlay, checks expected block difficulty, header identity and ancestry, version and time (median time past and a two-hour maximum future allowance), and directly computes GhostRider proof of work without relying on a cached hash. Initialize verifies the pinned zero-premine genesis and requires an isolated genesis-bound coin view and valid test-only fund.

The body preparer checks supported native transaction types, size, duplicate transaction IDs, merkle root/mutation, coinbase shape and mandatory outputs, finality, native amount/fee conservation, fifty-block maturity, BIP68 relative lock arithmetic, native script verification (P2SH, DER, CLTV, CSV and NULLDUMMY), sigops, duplicate unspent output collisions, and sequential spends. The explicit current development restriction excludes asset scripts/opcodes, including in P2SH redeem scripts, and unsupported special types. It uses the inherited transaction checks and actual native UTXO overlay rather than global AddCoins. With no asset cache, SpendCoin no longer queries legacy active network asset deployment. Ordinary fee totals come from actual inputs rather than claimed miner rewards. The exact coinbase, provider registrations/updates and child state are subsequently checked by the persistent candidate stage. Burn outputs are not entered into the UTXO set.

The body-only preparer is not a block acceptance path: it does not prove PoW, exact rewards or provider authorization. Only Connect combines these checks and stages list/history/tip. It does not select a daemon network, start peers, advertise blocks, expose RPC, or mutate the global active chain. The caller must own a complete trusted parent index/UTXO view, locks and open EvoDB transaction; roll back on failure, and coordinate flushing the overlay and DB commit. There is no crash-atomic cross-database commit or full block undo/reindex integration. A full production consensus review (including inherited script semantics and size/version/policy choices) is still needed.

## Regression and real proof smoke

The three required tests check actual compact-independent ECDSA transaction signatures with a signed P2PK spend and same-block child spend, exact computed fees, parent isolation, invalid signature/missing/double/overspending inputs, fifty-block maturity, height/time relative locks, finality, asset output/redeem exclusion and malformed merkle root. The genesis/header test verifies exact genesis and rejects wrong difficulty, old/future times and a real invalid GhostRider proof without advancing state.

For this stage, the CI gate also explicitly invokes first_real_ghostrider_block_smoke once after the ordinary suites. A deterministic coinbase uses three well-known **insecure public fixture keys** for the 2-of-3 fund and an OP_TRUE miner script. Never use these destinations on a public or real-value chain. It searches at most 32,768 nonces using actual GhostRider at the exact development difficulty (not an easy-difficulty override), then validates just-check and staged connection, UTXO balances, burn omission and stored state ancestry. The log records the verified nonce, block hash, proof and serialized block only after success. A failure or absent success marker fails the gate. Normal suite invocations skip the search; the workflow opts in via AUSTRA_FIRST_BLOCK_SMOKE=1. This may temporarily lengthen the build. Once the actual proof is captured, pin it in a fixture and remove repeated searching. No private key is requested or stored.

## Remaining work

No selectable runtime, public genesis, actual approved development fund script, wallet/RPC signing domain, block database/UTXO undo integration, peer isolation, assets, operator splits or ChainLocks/InstantSend are enabled. The test uses real proof of work but is an isolated disposable fixture, not a launched chain. The next step after a successful smoke is to pin the fixture and integrate a separately isolated development runtime with validated chainstate lifecycle and explicit startup guards. No changes to agreed monetary parameters.


## Persistent development undo

The offline connector now writes versioned `abyte_undo_v1` records keyed by
block ID, in the same EvoDB transaction as reward and smartnode state. The
payload binds the block, parent and spent coin metadata; a checksum and
canonical decoding detect accidental corruption. Historical records are
immutable on reconnect, and just-check does not write them. An old isolated
database with state but no undo record must be rebuilt from validated blocks.
Branch switching can load undo from the local database without a cached undo
object. This is not peer-authenticated data and must not be accepted from
the network.

The restart regression reopens both LevelDB stores and uses existing known
offline block/index fixtures, rejects missing or corrupt undo, rolls back
an abandoned switch, and commits a higher-work branch. The body-only test
exercises the codec for nonempty signed transaction undo. The MAX_SIZE
record bound is a development storage limit requiring review for worst-case
blocks before production use. Block/index persistence, general restart
reconstruction, durable crash-atomic coordination between the coin and EvoDB
stores, and actual daemon operation remain outstanding. The existing runtime
activation guard remains unchanged.


## Persistent block records and reconstructed indexes

The development connector stages complete canonical block bytes and height
in versioned `abyte_block_v1` records in the same EvoDB transaction as
undo, smartnode and reward state. Just-check writes nothing. Historical
blocks remain immutable, and an older isolated database missing these
records must be rebuilt. No production block-file offsets are created.

The bounded `LoadStoredHistory` helper follows a local block ID back to
the pinned development genesis and reconstructs owning block/index objects
for the path. It checks encoding, checksums, ancestry, heights, expected
difficulty, real GhostRider proof, undo and reward history, and recomputes
chainwork and transaction counts. `LoadActiveHistory` also requires the
coin and EvoDB tips to agree and verifies the active smartnode collateral
view. The startup budget includes genesis. This audit trusts previously
validated local state and does not yet perform a complete UTXO replay.
It is not a scalable production block index, crash-recovery engine or
selectable daemon network.

The new required test closes both databases and destroys all original
block/index fixtures, reconstructs both current and historical paths,
rejects missing/corrupt/misbound records and mismatched tips, and stages
a disconnect using the reconstructed data. No monetary or network
parameters are changed.


## Bounded committed-history replay and coin recovery

The isolated `PrepareRecovery` helper uses the last committed EvoDB
tip, not the possibly interrupted coin database, as its recovery point.
It loads the stored active path, independently revalidates every block
from genesis in fresh in-memory stores, and compares the derived state
and undo digests with the stored records. It compares the complete
rebuilt UTXO set against the existing DB (including amounts, scripts,
heights and coinbase flags), including when tip markers agree. A missing
or inconsistent source record or exceeded block budget fails closed.

`WriteRecoveryToFreshCoins` copies a successfully prepared view into an
empty caller-owned isolated coin database and checks the resulting coin
set. It refuses to overwrite a populated database. The original stores
are not modified. Discard the scratch database after any failed write;
the operation does not rename or promote directories. Use only with
exclusive access and a committed EvoDB snapshot. This is a bounded
development replay using in-memory stores, not a scalable mainnet
reindex or a guarantee of power-loss durability.

The required regression models coin state ahead of the committed tip,
an interrupted coin batch marker, coin state behind the committed tip,
and incorrect UTXOs at a matching tip. It reopens the recovered stores,
checks exact rewards and rejects missing history without exposing a
partial recovered result. It simulates interrupted writes rather than
killing a process. Atomic directory publication, fsync ordering and
recovery of damaged committed block storage still require runtime
integration. No change to the development network activation guard or
any agreed consensus parameters.


## Isolated startup chainstate selection

`OpenRecoveredChainstate` opens the numbered `abyte-coins-N` generation
selected by the committed local EvoDB marker `abyte_active_coin_generation_v1`
(default zero). It requires a committed EvoDB and an existing, exclusively
owned isolated root. The caller must hold the root's process lock for the
lifetime of all stores; the helper itself is not a process-lock implementation
or a selectable daemon. It never resolves a default datadir.

Each startup replays committed blocks and checks the complete selected coin
set. If replacement is required, allocate a new directory, skipping existing
abandoned generations, write and sync the recovered coins, close and reopen
the database, and verify it before synchronously publishing the new marker.
No old or abandoned generation is deleted or overwritten. A missing selected
generation can be reconstructed from valid committed history; an unreadable
or invalid committed state fails closed. Selection is not based on the
highest directory number.

The required regression tests initial open, clean reopen, same-tip
corruption, an unpublished scratch directory, insufficient replay budget,
uncommitted state rejection, verified selection across restarts, and a missing
selected generation. Directory metadata fsync ordering, actual process-kill
and power-loss testing, process locking and daemon integration remain open.
The existing network activation guard is unchanged.


## Standalone private Linux development process

The Linux build now includes non-installed `src/austrabyted` and
`src/austrabyte-cli` programs. They do not invoke the inherited node or
HTTP JSON-RPC startup, load a wallet or config, start P2P, or enable mining.
A private Unix-domain socket accepts only a small allowlist of local
status and stop commands. The directory and socket are accessible only
to the owning user; the daemon holds a process lock for its lifetime.
The initial implementation is bounded to 256 stored blocks including
genesis and uses the existing **insecure public development fixture
fund keys**, never for real-value funds.

After a successful build, create a NEW directory (mode 0700) with a
short absolute canonical path, then initialise and run in the foreground:

```sh
mkdir -m 700 /tmp/abyte-my-dev
src/austrabyted -datadir=/tmp/abyte-my-dev -init
src/austrabyted -datadir=/tmp/abyte-my-dev
```

From another terminal:

```sh
src/austrabyte-cli -datadir=/tmp/abyte-my-dev getblockchaininfo
src/austrabyte-cli -datadir=/tmp/abyte-my-dev getblockcount
src/austrabyte-cli -datadir=/tmp/abyte-my-dev getbestblockhash
src/austrabyte-cli -datadir=/tmp/abyte-my-dev stop
src/austrabyted -datadir=/tmp/abyte-my-dev -check
```

### Development directory and configuration identity

The suggested persistent development directory on Linux is
`$HOME/.austrabyte-development`. This is a naming convention, **not a
default**. For a new private development instance, explicitly create a
directory and pass its canonical path:

```sh
devdir="$(realpath "$HOME")/.austrabyte-development"
mkdir -m 700 "$devdir"
src/austrabyted -datadir="$devdir" -init
src/austrabyted -datadir="$devdir"
# From a second terminal, set devdir again before using it.
```

The local CLI requires the same explicit `-datadir`. Existing marked
AustraByte development directories at other valid paths remain supported.
Neither program reads a configuration file or accepts `-conf`; neither
`austrabyte.conf` nor `yerbas.conf` is created or read. Configure the
supported development options explicitly on the command line. Do not
copy an inherited config or wallet into a development directory.

The identity marker, process lock, local socket, EvoDB, numbered coin
generations and encrypted development wallet already use the distinct
`abyte-` prefix. Their on-disk names and formats are intentionally
unchanged to preserve existing development state. The native directory
regression uses a disposable simulated home, proves the absence of a
default or configuration fallback, verifies the private file namespace
and checks that a foreign directory and its contents remain untouched.

Do not use any existing Yerbas or other wallet/coin data directory.
The runtime refuses unmarked directories on normal startup and
nonempty directories on initialization (except its own lock file).
An interrupted first initialization is not overwritten automatically.
Startup verifies committed history and can select a recovered
chainstate generation while retaining earlier generations.
The process smoke test uses temporary private paths, checks both
binaries, duplicate-process locking, command refusal, restart and
clean stop. No external interfaces, HTTP RPC, block submission or
network selection are exposed. The legacy `RUNTIME_ENABLED` guard
remains false. The standalone CLI does not yet expose the existing
legacy smartnode collateral preview RPC. Actual process crash/power-loss
durability, full RPC/P2P, wallet and mining integration remain future
work. This is not a public network or launch artifact.


## Explicit private multi-process synchronisation

The Linux development daemon now accepts canonical hex blocks via
`submitblock HEX` (active-tip extensions only), exports its bounded active
chain via `getchain`, and explicitly pulls another same-user local process's
chain using:

```sh
src/austrabyte-cli -datadir=/tmp/abyte-node-a syncfrom /tmp/abyte-node-b
```

Both nodes must be separately initialized and running. Communication stays
on their protected Unix-domain sockets; no hostname, TCP port, automatic
discovery, public network, block-template mining or wallet is enabled.
The sender exports only versioned block bytes with the development identity
and genesis ID, never a trusted database or chainwork. The receiver finds the
common ancestor, checks difficulty/PoW, and fully validates a higher-work
branch through the existing checked connector. Equal/lower work retains the
local tip (its body is not necessarily validated). State is committed before
the coin DB, so startup replay remains the recovery path on an interrupted
publication. A publication error stops the serving loop.

The temporary development transport caps a block at 32 KiB of serialized
bytes, the sum of chain hex at 1 MiB, and history at 256 blocks including
genesis. These are resource limits, not public consensus rules. Explicit
pulls are synchronous and bounded by local socket timeouts; simultaneous
pulls may fail and need retrying. The integration test seeds two separate
processes with previously verified development-only blocks, tests equal work,
invalid input and higher-work reorganisation, and reopens both databases.
The public runtime guard, all agreed coin specifications, and the insecure
development-only fund fixture are unchanged.


## Explicit loopback TCP peer transport

The private Linux development runtime optionally listens on 127.0.0.1
and pulls a bounded chain snapshot from one explicitly configured
loopback port once per second. Networking is disabled by default.
The listener accepts only the versioned read-only peer export request,
not local administrative commands. It binds the numeric IPv4 loopback
address and never resolves hostnames or accepts a configurable bind
address. The Unix socket remains the CLI control channel.

For two separately initialized private development directories:

```sh
src/austrabyted -datadir=/tmp/abyte-node-b -peerlisten=17420
src/austrabyted -datadir=/tmp/abyte-node-a -peerport=17420
src/austrabyte-cli -datadir=/tmp/abyte-node-a getpeerinfo
```

A listen port of zero selects an available local port, reported by
`getpeerinfo`. Explicit ports are 1024-65535. The peer identity and
genesis, framing, byte budgets and candidate proof/consensus checks are
required before a higher-work branch is accepted. Equal/lower work
does not replace the existing tip. Socket operations have a single
two-second deadline per connection. Unavailable or incompatible peers
are retried and reported via success/failure counters and last error.
The TCP worker serves an immutable serialized snapshot; only the main
thread can change the active chain and databases.

The integration test rejects nonnumeric address/port options, rejects
a wrong-genesis response, tests TCP administrative command refusal,
automatic competing-branch convergence, peer disconnect/restart and
independent disk replay. This is a local test transport, not authenticated
networking: other local users may read the development chain if enabled.
Do not expose or forward this port. Full P2P handshakes, header-first
incremental sync, discovery, peer management, production resource limits,
wallets, mining and public network activation remain outstanding.
The existing bounded development transport and consensus settings are
unchanged.


## Incremental loopback peer protocol v2

This update replaces the previous TCP whole-chain request with a bounded
block locator (up to 256 canonical block IDs, newest to genesis) and a
response containing protocol version, chain identity, genesis, common
ancestor, tip, and only the block suffix after that ancestor. The receiver
requires the ancestor in its current validated path, independently checks
the suffix's encoding, linkage and tip, and passes the reconstructed
candidate through the existing best-work connector. A fully synchronized
node receives no block bodies. No remote height, work, UTXO state or undo
is trusted. This is suffix-based synchronization, not a header-first public
P2P implementation. Both TCP peers must run protocol v2; the old TCP
request is rejected. Private Unix-socket getchain/syncfrom remain unchanged.

Repeat -peerport up to four times to configure independent local peers:

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -peerport=17420 -peerport=17421
src/austrabyte-cli -datadir=/tmp/abyte-node-a getpeerinfo
```

Attempts rotate round-robin, with one bounded connection attempt followed
by a one-second interval. Duplicate ports, the node's own port, and excess
peers are refused. getpeerinfo includes per-peer success/failure totals,
last error, common ancestor, last received block count, and cumulative
accepted-response block and hex-byte counts (these are not total wire
traffic, nor a claim that equal-work candidate bodies were validated).
Counters are in-memory only. The TCP worker still serves immutable
snapshots and cannot dispatch control commands or write chain state.

The integration test checks exact suffix contents and zero-block replies
at equal tip, malformed locators, obsolete protocol refusal, and a third
node catching up despite an incompatible configured peer. All current
development size limits, loopback-only restrictions, fixture fund and
consensus parameters are unchanged. General header-first synchronization,
persistent peer management, discovery and public networking are not yet
implemented.


## Header-first loopback protocol v3 and saved peers

TCP development peers now exchange a v3 getheaders locator response,
containing only the missing 80-byte headers. The receiver reconstructs
temporary indexes against its validated local ancestor, checks exact
development difficulty, time, GhostRider proof and computed chainwork.
Only a strictly better header chain triggers a separate getblocks request
bound to that exact ancestor and tip. The sender rejects a stale tip; the
receiver requires each body to match its previously verified header and
then independently validates the complete branch before committing.
Header verification alone does not activate a block or alter UTXOs.
No body download is made for equal/lower work or rejected headers.
Counters include verified headers and body request attempts. A body
response can fail despite valid proof, and retries use fresh headers.
Both TCP nodes must use v3; Unix control compatibility is unchanged.

Optional persistent peer configuration is deliberately opt-in:

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -persistpeers -peerport=17420
src/austrabyte-cli -datadir=/tmp/abyte-node-a addpeer 17421
src/austrabyte-cli -datadir=/tmp/abyte-node-a removepeer 17420
src/austrabyte-cli -datadir=/tmp/abyte-node-a getpeerinfo
```

On a later startup, -persistpeers without explicit ports reloads the
saved list; explicit ports replace it after successful listener setup.
Normal startup without that flag does not activate saved peers.
Only local protected CLI commands can add/remove saved ports, with
the existing four-peer, uniqueness and self-port limits. A synchronous
local EvoDB configuration key stores the list, not consensus data.
Counters reset on restart; saved listener ports, discovery and dynamic
remote peer negotiation are not implemented. Removing the last peer
persists an empty list. No public network or wallet/mining is enabled.

The gate tests competing equal-work headers without body requests,
malformed headers, mismatched claimed tips, a body whose header differs
from its verified header, a tampered body with a valid header, genuine
higher-work sync, saved peer add/remove/reload and opt-in isolation.
The loopback-only restriction, bounded development chain, test fund,
and all agreed monetary parameters remain unchanged.


## Loopback protocol v4: compatibility handshake and controlled discovery

Each outbound sync attempt first negotiates a hello with the exact pinned
genesis, protocol 4, echoed random challenge, process instance ID, listening
port, and required headers-v1 and blocks-v1 capabilities. Subsequent header
and body requests include the negotiated instance ID, and responses must
match it. If a peer restarts between exchanges, retry from a new hello.
This is compatibility negotiation and process binding, not authenticated
identity: another local process can claim these values.

Use -discoverpeers to opt in to advertising configured local ports that
have completed a successful handshake and sync check, and learning peer
hints from compatible peers after successful sync. The optional
peer-hints-v1 capability announces support. Hints are bounded to 16
volatile candidates; they must be unique numeric ports and cannot be
self or already configured. getpeerinfo reports their source and
unverified status, plus per-peer negotiated capabilities and handshake
counts. Discovery does not scan, automatically dial, or persist hints.
Approve a candidate explicitly with addpeer PORT in -persistpeers mode
(or an explicit -peerport at startup). Removing a configured source
also removes hints attributed to it. No listener is enabled by
-discoverpeers alone. Saved configured peers keep their existing opt-in
behavior. Both TCP nodes must use v4.

The build gate tests missing capabilities, challenge and genesis
mismatch, instance mismatch, malformed hints, old-protocol rejection,
and three real processes discovering and explicitly approving a peer.
All previous header/body/reorganisation and persistence checks remain.
No external addresses, public seed servers, real-value funds, public
network activation or consensus changes are introduced.


## Bounded ordinary-transaction development mempool

The independent node now maintains an in-memory pending pool. Local
sendrawtransaction HEX accepts canonical serialized ordinary transactions;
getrawmempool returns pending transaction IDs, and getmempoolinfo reports
counts, bytes, atomic-unit fees and the checked chain tip. The shared
CheckSpendInputs helper retains the isolated block connector's input,
amount, maturity, relative-lock and script checks; the fee sum check
remains in the connector. The pool uses private overlays only and never
writes confirmed coins or reward state. Pending parents can fund children
in insertion order, and first accepted spend wins (no replacement).
The pool revalidates on any committed chain change, dropping confirmed
entries, conflicts, newly invalid spends and their dependent children.
It does not resurrect disconnected block transactions.

Temporary policy: 64 transactions, 16 KiB per transaction, 128 KiB total.
Zero fees are permitted by this local test policy; no production relay
fee policy, package selection, expiry or persistent pool is implemented.
Provider/asset and coinbase transactions are refused at admission. Normal
block validation remains authoritative; pool admission is not a promise
that a transaction can be mined in a particular block. The new pool does
not invoke the inherited global-chain mempool. No transaction relay,
wallet, signing service, mining template, or new network capability
is enabled in this change. All agreed consensus settings are unchanged.

The required native case uses synthetic mature funding to check signed
spends, dependent transactions, fees, maturity, locks, invalid scripts,
double spends, confirmation, conflicting branch revalidation and capacity.
A process test exercises canonical CLI rejection, an immature actual
first-block reward, missing inputs, and pool status after chain changes
and restart. Positive mature transaction admission through the running
daemon and multi-node transaction relay require a later verified longer
development chain fixture.


## Optional loopback transaction relay

The existing protocol v4 now has an optional tx-pull-v1 capability
enabled by -relaytx. With both nodes opting in, a configured peer is
polled for a bounded, ordered pending transaction snapshot only after
successful header/block synchronization and an exact match with the
local committed tip. The request binds to the negotiated server instance
and tip; a changed tip or restarted peer fails that request. The TCP
listener remains read-only and can never submit transactions or execute
CLI commands. A node republishes its own admitted pending transactions,
including those accepted from peers. Without -relaytx, no pending
transactions are advertised or pulled. Older v4 peers without this
capability still synchronize blocks.

Each snapshot is capped at 64 transactions, 16 KiB per transaction
and 128 KiB total decoded bytes. The receiver decodes the complete
canonical packet before importing. Duplicate IDs within a packet,
bad encodings, wrong identity/tip and excessive sizes reject the whole
packet. The local pool independently revalidates the ordered entries:
known/confirmed IDs are skipped, conflicting or invalid spends are
rejected, and valid independent transactions can still be admitted.
First accepted spend wins; unresolvable children are not retained as
orphans. Repeated polls may retry them. The import reconstructs a private
view and does not modify confirmed coins or reward state.
getpeerinfo reports relay polls, failures, accepted/known/rejected counts
and the last relay error separately from block synchronization; these
counters are in-memory only. Counts are successful decoded/imported
packets, not total bytes on the wire. getmempoolinfo reports the local
opt-in setting. No new protocol version is required.

Native regressions test independent synthetic UTXO views, signed
transactions and dependencies, first-spend conflict handling, repeat
imports, malformed batches and confirmation. Process regressions test
actual empty pool pulls between two nodes at the same valid height,
opt-out and capability absence, malformed and invalid-spend responses,
and rejection at a different peer tip. A successful mature spend
between two running processes still needs a longer verified development
chain fixture. There is no injected funding or lowered maturity rule.
This is a bounded local polling relay, not inventory-based public
gossip, transaction storage, wallet signing or production P2P.
Networking stays loopback-only and all agreed consensus parameters and
the public runtime guard are unchanged.


## Persistent development mempool

The standalone daemon now saves pending transactions by default under a
versioned local EvoDB key. The record contains only a source tip and
canonical transaction encodings in dependency order, protected by a
checksum. Resource budgets, version, exact framing and unique IDs are
checked before import. Fees, signatures' validation status and confirmed
coin state are not restored from metadata. Startup waits for committed
chainstate recovery and independently rechecks every saved transaction
at the current tip, discarding confirmed or invalid entries and updating
the saved snapshot. The checksum detects corruption; it is not an
authentication mechanism.

Local and peer admission stage changes in a copied pool and synchronously
save them before publishing them in memory or acknowledging acceptance.
Following a committed chain update the pool is revalidated and saved
before further service; a persistence failure stops the serving loop.
No consensus record or confirmed UTXO is written by the mempool save.
A crash between the chain and pool updates may leave a stale pool record,
which is deliberately revalidated on startup. We do not claim atomicity
across separate chainstate stores or guarantee storage-device durability.

getmempoolinfo reports persistence and startup_restore counters (record
found, stale tip, restored, already confirmed and rejected). Corrupt saved
records fail startup without silently erasing the data. The explicit
-nopersistmempool option runs with a fresh volatile pool and does not
read, write or delete the saved key. On a later normal startup, still
valid older saved transactions can reappear; this option is not a
permanent discard command. It is accepted only for foreground operation.
-init and -check retain their chainstate-only behavior.

Native tests reopen a real disposable LevelDB with signed synthetic
mature transactions, verify dependencies, fees and rejection of bad
checksums, versions and trailing data, and test restoration against
changed confirmation, conflict and maturity contexts. Process tests
exercise empty snapshots, normal restarts, an opt-out chain advance,
stale-tip normalization and abrupt termination followed by recovery.
A populated daemon pool surviving restart still requires a longer
verified development chain fixture. Wallet, mining and public networking
remain disabled; consensus parameters are unchanged.


## Offline encrypted development wallet foundation

The independent Linux binary supports offline wallet operations only
when the node is stopped. They require a previously initialized private
AustraByte development datadir and hold its exclusive root lock. They do
not open the chainstate databases, invoke inherited wallet initialization,
or expose key operations through TCP or the local control socket.

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -walletcreate
src/austrabyted -datadir=/tmp/abyte-node-a -walletnewaddress
src/austrabyted -datadir=/tmp/abyte-node-a -walletinfo
mkdir -m 700 /tmp/abyte-wallet-backups
src/austrabyted -datadir=/tmp/abyte-node-a -walletbackup=/tmp/abyte-wallet-backups/first.dat
src/austrabyted -datadir=/tmp/abyte-node-a -walletverifybackup=/tmp/abyte-wallet-backups/first.dat
# Restore into a separately initialized development directory with no wallet:
src/austrabyted -datadir=/tmp/abyte-node-b -walletrestore=/tmp/abyte-wallet-backups/first.dat
```

Each command reads a passphrase from stdin, with terminal echo disabled
for interactive input. Creation requires confirmation. Use a strong,
unique passphrase (12-1024 bytes); never pass it as a command-line
argument or put it in shell history. Forgotten passphrases cannot be
recovered by these commands. Public addresses use the explicit
development P2PKH prefix 23, not global legacy Params(). New compressed
secp256k1 keys use the inherited strong OS/PRNG entropy path. Private
keys are encrypted at rest, never printed or exported as plaintext.

The separate abyte-wallet-v1.dat record binds the version and pinned
development genesis as authenticated metadata. It uses PBKDF2-HMAC-SHA256
with 600,000 iterations, random 32-byte salt and AES-256-GCM with a fresh
12-byte nonce and 16-byte authentication tag, via OpenSSL EVP.
Plaintext key material uses secure allocator containers. The process
disables core dumps/ordinary ptrace access during wallet operations.
This does not protect against a compromised OS, privileged processes,
or all forms of memory leakage. The format is a new development format,
not compatible with Yerbas wallet.dat, BIP39 or HD seed wallets.

Writes use mode-0600 temporary files, fsync, atomic rename, and directory
fsync. New wallet/backup publication requires Linux renameat2 support
and refuses overwrite; private backup directories are mode 0700.
Backups are encrypted snapshots verified by authenticating the record
and deriving the contained addresses. Restore refuses existing wallet
paths. This is a non-HD, independently generated key store limited to
64 keys; MAKE A NEW BACKUP AFTER EACH NEW ADDRESS. Prefer a separate
protected storage device to a backup beside the original. Actual
device-level power-loss durability and a production security audit are
not yet established.

Native tests cover address identity, randomized authenticated encryption,
key round-trip, wrong passwords, tampered records and key limits. The
process gate covers creation, new addresses, repeat unlock, backup
verification and restore, unsafe files, no-overwrite behavior, refusal
while the node runs, and preservation of the separate chainstate.
The daemon still reports online wallet_enabled=false. Balance tracking,
coin selection, transaction signing, HD/seed recovery, passphrase
rotation, online wallet RPC, graphical wallets, and public activation
remain outstanding. All agreed consensus settings are unchanged.


## Offline development wallet balances

Stop the local node and use:

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -walletbalance
```

The command requires the encrypted wallet passphrase and exclusive
datadir lock. It derives only exact compressed single-key P2PKH and
P2PK ownership scripts, then releases the decrypted keys before
replaying the authoritative committed block history into a new
in-memory coin database with the existing native recovery checks.
No new coin generation is published, and neither wallet contents
nor saved mempool records are changed. LevelDB opening can still
perform normal file housekeeping; this is a logically read-only
wallet/chainstate query, not a filesystem read-only mount.

The confirmed total includes all owned unspent confirmed outputs,
including immature coinbase and registered collateral. Maturity is
tested at the next candidate height with the explicit 50-block rule.
Mature confirmed includes funds reserved by the revalidated saved
pool and collateral still present in the verified smartnode list.
Available confirmed excludes both, subtracting their intersection
only once. It does not include unconfirmed incoming/change.

Saved pending transactions are independently decoded and revalidated
against the replayed active tip. Invalid/confirmed entries are
discarded only in the temporary pool, never written back. A corrupt
saved record fails the query rather than silently treating it as
empty. Snapshot existence, stale tip, restored/confirmed/rejected
counts, block height and hash are reported. With no snapshot, the
pending fields describe an empty saved pool, not a live peer network.
An opt-out foreground run can leave an older snapshot.

Pending incoming and outgoing are sums of positive and negative
per-transaction changes to wallet-owned funds, not counterparty
payments; outgoing includes fees/change effects and mixed-input
transactions cannot establish counterparty attribution. Reserved
confirmed is the gross value of confirmed wallet UTXOs consumed by
valid saved pending transactions. Pending unspent counts only the
terminal owned outputs (including change), so dependent transactions
do not double count change. The signed pending net equals incoming
minus outgoing, and projected total equals confirmed minus reserved
plus pending unspent. Projected total is conditional, not a confirmed
or available balance. Values are exact integer atoms plus fixed
eight-decimal ABYTE strings.

Native tests use synthetic mature signed inputs to exercise P2PK/P2PKH
ownership, maturity boundaries, locked/reserved overlap, pending
parent/child accounting, mixed incoming/outgoing, stale snapshot
revalidation and unchanged saved records. Real offline process tests
check zero owned balances at genesis and after valid foreign rewards,
wrong-password/lock refusal, stale snapshot handling, in-memory replay
with a missing selected coin generation, and preservation of the
wallet and saved pool. Nonzero funded wallet balances on a longer
running development chain remain to be tested. No signing/spending
RPC, seed wallet, production audit or public network activation.
Consensus and reward settings are unchanged.


## Offline development transaction creation and signing

The stopped development node can construct one signed ordinary native
transaction without submitting or broadcasting it:

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -walletsign=DEVELOPMENT_ADDRESS,1.25000000
```

Replace DEVELOPMENT_ADDRESS with an actual canonical AustraByte
development P2PKH address. The amount is positive ABYTE with at most
eight decimal places, parsed exactly to atoms. The passphrase is read
through the existing private input mechanism, never argv. The command
requires the same private datadir identity/exclusive lock and verified
committed history replay as the balance command. Saved pending
transactions are revalidated in memory. Only mature, confirmed P2PK
or P2PKH outputs owned by the wallet are considered. Registered
smartnode collateral and confirmed outputs consumed by revalidated
saved pending transactions are excluded; pending change is not selected.

Selection is deterministic, largest amounts first, ties by outpoint,
up to 32 inputs; only the best bounded candidates are retained.
The temporary wallet fee policy uses the approved profile minimum
relay fee of 0.01 ABYTE per 1000 bytes, applied to a conservative
upper bound of 80 + 150 * input_count bytes, rounded up to atoms.
The fee is fixed before signing and the actual encoded size checked
against that bound. The conservative estimate can overpay compared
to the actual serialized size; there is no dynamic fee estimation.
The recipient gets the exact requested amount, any positive change
goes to the first already backed-up wallet key's P2PKH address.
No dust is donated and no new key is generated. This change-address
reuse is a temporary privacy limitation; dust/standardness policy
and HD change derivation are still outstanding.

All inputs are signed with SIGHASH_ALL, compressed pubkeys where
required, and the exact serialized signed transaction is decoded and
validated by the native admission path in a disposable copy of the
revalidated pool. The checked fee must match the computed fee.
The result includes transaction ID, signed hex, selected input IDs,
recipient/change, exact amounts, fee, active tip and saved snapshot
status. No mempool publication, UTXO mutation, wallet mutation,
automatic broadcast or persistent input reservation occurs.
Signed hex authorizes a spend of the selected development outputs;
handle it carefully. Repeated signing may select the same inputs.
A saved snapshot is not a live network pool. Revalidate before any
explicit later local-only submission. There is no online wallet RPC,
public network, or real-value spending support.

Native tests use disposable synthetic mature signed inputs to verify
both script types, deterministic selection/tie order, exclusion of
immature/locked/reserved/foreign outputs, fees, exact change, no-change,
invalid addresses/amounts, independent validation, input limit and
unchanged pool/coins. Process tests check refusal without mature
owned funds, password and datadir lock, strict command arguments,
and unchanged saved wallet/pool on an actual validated development
chain. Positive funded process signing remains outstanding until
a longer real-development-PoW funding fixture exists. No consensus
or reward rules are changed.


## Private read-only wallet RPC

The first online wallet integration is opt-in and watch-only. Start
the private foreground development daemon with its existing initialized
datadir and encrypted wallet:

```sh
src/austrabyted -datadir=/tmp/abyte-node-a -walletreadonly
# From another terminal, same OS user:
src/austrabyte-cli -datadir=/tmp/abyte-node-a getwalletinfo
src/austrabyte-cli -datadir=/tmp/abyte-node-a getbalance
```

The daemon prompts for the existing wallet passphrase before opening
the committed databases or listening sockets. It authenticates the
encrypted record under the exclusive datadir lock, derives the public
ownership scripts and address metadata, and destroys the password and
decrypted keys before entering foreground service. No passphrase or
private key is sent through RPC, stored in plaintext, supplied through
argv, or kept as an unlocked online wallet. The process disables
dumps while handling the secret. This is not protection against a
compromised machine or the same OS user.

Both read-only commands return the same structured wallet overview,
including all addresses and exact atomic/decimal balances. The
calculation uses the currently validated active coin database,
smartnode list and in-memory admitted local mempool, not the saved
startup snapshot. Queries execute on the serialized local control
thread, so they reflect completed chain transitions and pending
admission/revalidation without re-opening or mutating the stores.
The result identifies the active tip, live pending source and whether
mempool persistence is enabled. The existing blockchain info reports
whether read-only wallet access is enabled and keeps spending disabled.

Only the private same-user AF_UNIX control socket accepts these wallet
methods. The separate loopback TCP peer export protocol has no wallet
operations or wallet metadata. By default, wallet methods are denied,
even if the encrypted file exists. The option is not persisted; stop
the process to revoke access. Same-user programs with socket access
can read the wallet overview during this explicitly enabled session.
It is not an HTTP/JSON-RPC server, and there is no online passphrase
unlock, key export, address generation, wallet signing or spending RPC.
Offline wallet commands remain exclusive and require the daemon to stop.
The existing manual local raw transaction admission path is unchanged.

The native wallet balance regression suite continues to validate
positive synthetic balances and pending spends. A new disposable
runtime gate tests opt-in and wrong-password refusal, read-only
addresses, disabled spending, live balances following valid blocks
and a verified stronger-branch switch, nonpersistent mempool mode,
TCP wallet command refusal, and unchanged encrypted wallet contents
after shutdown and restart. Funded live-node RPC testing still needs
a longer valid development funding chain. No public networking or
consensus changes are introduced.

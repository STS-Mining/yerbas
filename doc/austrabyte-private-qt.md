# AustraByte private development Qt frontend

The private Linux Qt application uses the independently validated AustraByte
development node through its same-user UNIX control socket. It does not
initialize the inherited application, open an upstream wallet, load inherited
Qt settings, handle payment URIs, or select a public coin network. This
revision requires its own successful native, runtime and Qt build evidence.

## Build and launch

The optional CI configuration uses Debian 13 with system Qt 6.8 or newer,
the existing pinned non-Qt dependencies, wallet support and all tests:

```bash
AUSTRA_QT_MODE=system BUILD_JOBS=2 bash ci/austrabyte-build.sh
```

Use a clean dedicated checkout and the development prerequisites listed in
the workflow. This does not describe an Ubuntu system-Qt build, static Qt
release, Windows wallet or macOS wallet. Those need their own coverage.

After starting the private node as described in
[the native runtime guide](austrabyte-native-connect.md), select its existing
explicit canonical mode-0700 development directory:

```bash
src/qt/austrabyte-qt -datadir=/absolute/private/development-directory
```

There is no default directory, supported configuration file, directory
creation, wallet migration or automatic node startup. The node must already
authenticate its wallet at startup with `-walletreadonly` to expose balances.
The GUI does not receive a passphrase or load private keys. Without that
node option, the GUI still displays chain, pool and peer information and
clearly marks wallet access as disabled. Existing offline CLI wallet
operations remain in the native guide.

## Views and consistency

| View | Data |
| --- | --- |
| Overview | Private chain height and best block, pending count, loopback peer count, selected directory |
| Wallet | Exact eight-decimal ABYTE balances, immature rewards, collateral and reservations, pending effects, owned development addresses |
| Peers | Configured loopback ports, synchronization counters and errors |
| Transactions | IDs in the validated private transaction pool; this is not full historical wallet activity |

The new read-only `getdashboardinfo` command assembles all four views on the
node's foreground thread. The wallet view, if enabled, comes from its live
authenticated watch-only state and validated chain/pool context. It is not
an offline saved balance. No key, wallet, chain, peer or transaction write is
performed by this command. Peer TCP export does not expose it.

The asynchronous Qt adapter checks the private directory/identity, socket
ownership, server UID, pinned development genesis, application, ticker,
disabled public/spending/mining flags and matching chain/pool/wallet tips.
It enforces the existing response size bound and an absolute three-second
deadline, including trickled responses. Refreshes cannot overlap. Amounts
remain exact decimal strings; Qt performs no floating-point money arithmetic.
Failures clear displayed balances, addresses and tables. Status messages use
plain text. An initialized node that is temporarily stopped can reconnect on
a later refresh without opening or migrating any wallet.

## Artwork and linked isolation

The private application embeds only its own emerald-and-gold transparent
AustraByte artwork. Its header and window icon are checked in a rendered Qt
test. It does not link the inherited Qt archive, wallet models, application
initializer or inherited artwork resources. CI checks the actual executable's
symbols in addition to checking runtime behavior. Inherited compatibility
applications and artwork retain their identity and copyright/provenance.

## Verification requirements

Retain every native and private-runtime gate. Add strict JSON duplicate-field
checks and runtime tests of the coherent dashboard at restart/reorg heights,
with wallet access enabled and disabled, plus rejection over peer TCP.
The private Qt suite starts a disposable authenticated node, checks the exact
live snapshot, renders the wallet, verifies its encrypted file is unchanged,
and checks stale-value clearing after node shutdown. It also rejects foreign
directories, chain/privilege mismatches, invalid amounts and tips, broken or
oversized framing, incomplete replies, timeouts, overlapping requests and
implicit/configuration paths. Every method must appear in a passing JUnit
report. The screenshot uses disposable development data only.

This read-only private frontend does not add online signing, payments,
mining controls, asset operations, smartnode management or public activation.
Its actual compiled behavior and source archive require verification for
each changed revision; earlier results do not establish that it passes.

## Reviewed visual checkpoint

[Build #54](https://github.com/STS-Mining/yerbas/actions/runs/48992382651),
commit `f3dd1efd2e4e058d115ad3a85a7eb202de1f2162`, passed all eight Qt
suites / 46 cases and the native/private runtime gates. The renderer loads
real fonts and requires letter/digit glyph support. The downloaded screenshot
was visually reviewed for legible text, exact eight-decimal ABYTE values,
original artwork and preserved attribution. It contains a disposable empty
development wallet, not user funds or credentials.

![Private read-only wallet rendered by build 54](screenshots/austrabyte-private-wallet.png)

# Approved release-platform scope

Steve requested the complete original release asset set on 13 December 2026.
The exact target filenames are recorded in `austrabyte-release-targets.json`.
The inherited workflow confirms that its x86 labels represent x86-64.

| System | Architecture | Binary archive |
| --- | --- | --- |
| Debian 13 | x86-64 | tar.gz |
| macOS 15 | Intel x86-64 | tar.gz |
| Ubuntu 22.04 | ARM64 and x86-64 | one tar.gz per architecture |
| Ubuntu 24.04 | ARM64 and x86-64 | one tar.gz per architecture |
| Ubuntu 26.04 | x86-64 | tar.gz |
| Windows | x86-64 | zip |

Also require the build-notices ZIP, build-provenance JSON, SHA256SUMS and
both GitHub source archives. This is a target contract, not a claim that
these private-backend packages already exist or pass. Existing inherited
packages are not renamed to satisfy the list.

Each target must build the actual private daemon, CLI and Qt frontend,
execute the native, private-runtime and Qt requirements on a matching OS
and architecture, and test the extracted package on that platform.
Windows cross-compilation alone is insufficient: execute its tests on Windows.
Retain licensing notices, version/revision identity, hashes and provenance.

Build/test artifacts stay private-development scoped. Public release
publication and public network activation remain separate approval gates.
Keep main unchanged and perform the repository rename last.

Implementation order: introduce and test the POSIX transport adapter on
Linux and macOS; port the remaining macOS wallet/file operations; implement
Windows owner-authenticated IPC, secure file publication and passphrase
handling; extend native Linux/ARM64 build coverage; integrate and verify
all eight complete GUI packages and release metadata. Preserve every
existing test requirement and approved consensus parameter throughout.

The first adapter commit preserves Linux socket/accept flags and peer UID
checks. Darwin uses kernel getpeereid and SO_NOSIGPIPE; the standalone
transport test exercises real local IPC on both systems. This does not yet
make the complete backend portable: wallet/file protection remains Linux-only.

API references: Apple OSS Libc gen/FreeBSD/getpeereid.3 and XNU bsd/sys/socket.h.

The first standalone Linux transport job passed. The first macOS job compiled
but failed at runtime with EINVAL. Accept any successful nonnegative fcntl
result (POSIX uses -1 for errors) and include descriptor-stage diagnostics in
the test. A fresh macOS result is required; no macOS package is claimed.

The syscall trace isolated the Darwin failure to resetting SO_NOSIGPIPE on
an accepted socket after the child had closed. XNU uipc_socket2.c inherits
SOF_NOSIGPIPE from the listener. Verify that listener protection before
accepting and keep the inherited flag without resetting it. The conformance
test now rejects unprotected listeners and actually sends to a closed child
with SIGPIPE at its default disposition. No signal protection is disabled.

## Wallet-file port gate

The next adapter uses Linux renameat2(RENAME_NOREPLACE) and Darwin
renamex_np(RENAME_EXCL), preserving atomic rejection of existing files and
symlinks. Secret-bearing processes retain Linux PR_SET_DUMPABLE=0; Darwin
requires both a zero hard/soft core limit and PT_DENY_ATTACH. There is no
silent fallback when a protection operation fails. The temporary descriptor
must remain private and close-on-exec, and file/directory synchronization
remain mandatory. Direct filesystem/protection tests run on Linux and macOS,
while every existing native, wallet, runtime and Qt requirement stays enabled.
The full macOS backend and release package still need separate verification.

## Source-rebuild cache working directories

Use exclusively created, mode-0700 build directories at stable profile-specific
paths under canonical /tmp. This preserves compiler working-directory identity
for ccache while still extracting, configuring, building and testing a fresh
source tree every time. Existing directories or symlinks cause failure without
alteration. Remove the owned tree on success or exception. No final binary or
configured build tree is cached. Source compilation now logs its own cache
statistics; warm performance requires a subsequent successful run.

## Native macOS backend verification

After both kernel-primitive tests pass, the new Intel macOS 15 job builds the
actual private daemon/CLI with pinned native dependencies, wallet, benchmark
and test support. It requires the complete native report, fund/genesis checks,
every Linux-required private runtime marker, a real first-block smoke check,
UniValue generator equality, branding/source-archive checks, and a second
build/test from the actual source archive. Only disposable private nodes run.
No macOS GUI release or portable package is claimed by this backend-only gate.

Reference for working-directory-sensitive compiler caching:
https://ccache.dev/manual/latest.html#_configuration_options (hash_dir).

## Windows local transport gate (first isolated milestone)

The full Intel macOS backend gate remains deferred after build #65 because
required Intel dependency archives returned HTTP 404; the macOS POSIX tests
remain required. Build #66 passed the four enabled jobs.

The Windows x64 gate compiles a standalone named-pipe adapter using the
native Windows MSVC toolchain, and runs it with disposable non-secret data.
The pipe name is local-only and application-specific, the kernel object
has an explicit current-user owner and one-user DACL, remote clients are
rejected, handles are non-inheritable, and a second server instance fails.
The client validates the pipe owner and DACL before writing a handshake.
The server checks the client's token SID using identification-only
impersonation, reverts immediately, and rejects failure and anonymous
identities before acknowledging. Tests exercise a real same-user child
process, invalid paths, a different expected SID, broad/default DACLs,
duplicate instances, anonymous peers and closed-peer writes.

This is an isolated native conformance gate, not Windows daemon, CLI, Qt
or wallet support. The test-only synchronous I/O has a job timeout; bounded
runtime I/O, integration with the actual private backend, true separate
Windows-account denial tests, secure wallet publication, and passphrase
handling must still be implemented and verified before exposing wallet data.
No production call sites or consensus parameters change here. The Windows
job must actually pass before recording even the transport as verified.

API references: Microsoft Win32 Named Pipe Security and Access Rights,
CreateNamedPipeW, GetSecurityInfo, ImpersonateNamedPipeClient,
OpenThreadToken and RevertToSelf documentation.

## Windows isolated file publication gate

Build #75 verified native Windows x64 named-pipe tests and the pinned
sccache wrapper: one cold compile, one repeat cache hit, and a successful
cache upload. The other platform jobs remain paused until the complete
Windows package is verified; the full macOS backend is deferred separately.

The next Windows conformance test creates disposable records on local NTFS.
It sets an explicit owner-only, protected DACL at creation, validates the
handle's owner, ACL, inheritance flags, file type and link count, rejects
alternate streams and reparse points, and creates temporary files using
CREATE_NEW with no sharing. The file handle is flushed and renamed with
SetFileInformationByHandle(FileRenameInfo), ReplaceIfExists=false.
Existing records and link destinations must remain untouched. Failed
publications are discarded by handle, and the native test also rejects
a deliberately broad DACL. The test requires actual symlink and hard-link
fixtures, not skipped assertions. Both Windows tests are compiled with
sccache and linked and executed on every run.

This is a standalone file primitive gate, not integrated wallet support.
The checked directory must be held by a non-delete-sharing handle. Full
production directory ancestry and lock validation, authenticated atomic
replacement, directory-entry durability/crash recovery, passphrase and
process protection, separate-account denial tests and actual backend
integration remain required. FlushFileBuffers before rename does not
prove that directory metadata is durable after power loss. No wallet
secrets are used or cached in these tests.

API references: Microsoft Win32 FILE_RENAME_INFO, SetFileInformationByHandle,
CreateFileW, GetSecurityInfo, GetFileInformationByHandle and
FlushFileBuffers documentation.

## Windows isolated console input gate

Build #76 passed the Windows transport and file-publication tests, restored
the compiler cache saved by #75, and recorded two hits and one miss
(66.67%). The Windows-only CI configuration remains in effect.

The next isolated gate introduces a non-inheritable native console-input
guard and bounded, non-copyable, explicitly wiped secret buffers. It disables
echo, line processing and processed input, reads Unicode key events, converts
to UTF-8 without a lossy code-page conversion, and enforces the existing
12-1024-byte, no-control-character password policy. It rejects invalid
handles and redirected input, supports backspace, recognizes cancellation
events, and uses a bounded wait. Normal completion, input errors, cancellation
and timeout restore the original console mode; pending input is discarded
before echo is restored. The caller must be the console's only input reader.

The native test launches a disposable child with a separate real Windows
console and queues synthetic input events. It tests normal and Unicode
input, backspace, short and oversized values, cancellation, invalid UTF-16,
control characters, timeout, wiped output, invalid/redirected handles and
restoration on destruction. No real credentials appear on argv, in the
environment, in files, on the console, or in cached objects.

This is not production wallet passphrase support. The guard alone does not
guarantee restoration on process termination, console-close or Ctrl+Break,
or protect against other processes with console access. Process dump
protection, locked-memory integration with SecureString, console-control
event lifecycle handling, any approved noninteractive input path, and full
private wallet integration must be verified separately before secrets are
handled. POSIX input, consensus and the wallet format are unchanged.

API references: Microsoft Win32 GetConsoleMode, SetConsoleMode,
ReadConsoleInputW, WriteConsoleInputW, WideCharToMultiByte and
SecureZeroMemory documentation.

## Windows locked secret-memory gate

Build #77 passed the hidden Unicode console input and previous native
Windows tests. The compiler cache was restored and saved with three hits
and one miss (75 percent). Other platform runners remain paused.

The next gate allocates dedicated bounded read/write pages using VirtualAlloc,
requires VirtualLock and successful Windows Error Reporting memory-exclusion
registration before accepting a secret, and wipes the whole allocation
before unregistering, unlocking and freeing it. Missing APIs or failed
protection cause refusal rather than fallback to ordinary memory. A failed
exclusion removal retains the wiped page to avoid reusing a registered
address. The native tests check real committed and locked working-set pages,
clear/release behavior and invalid allocation sizes. The isolated console
fixture now stores UTF-8 output, UTF-16 accumulation and input records in
these protected allocations, and reruns all existing input assertions.

These protections reduce paging and applicable WER report exposure only.
They do not disable arbitrary full process dumps, protect compiler/register
temporaries or OS console buffers, secure other wallet allocations, or
prevent privileged inspection. Production SecureString/key protection,
process-wide dump policy, console-close/control handling, secure wallet
replacement and backend integration remain outstanding. Tests use synthetic
data only; no private wallet data or secrets enter the CI cache.

API references: Microsoft Win32 VirtualAlloc, VirtualLock, VirtualUnlock,
SecureZeroMemory, QueryWorkingSetEx, WerRegisterExcludedMemoryBlock and
WerUnregisterExcludedMemoryBlock documentation.

## Windows exclusive development-directory lock gate

Build #78 passed native transport, private file, hidden console and locked
memory/WER-registration tests. It restored the previous cache and recorded
three compiler hits and one miss (75 percent).

The next Windows file fixture uses the same reserved lock filename as POSIX,
abyte-development.lock. AcquireRootLock opens or creates a private, empty,
single-link, non-reparse file in the checked directory, exclusively and
without handle inheritance. A held handle is the lock; no lock file is
truncated, deleted or replaced to take ownership. An existing unsafe,
nonempty, broadly accessible or linked lock fails closed. The lock name
is reserved from ordinary record reading and publication. Releasing the
handle leaves a persistent file so subsequent processes can acquire the
same file. The test uses a separate native child process to verify
exclusion, successful acquisition after release, and reuse of file identity.
The test alone removes its disposable fixture files at completion.

This is not an integrated daemon or wallet lock. The caller must retain
the validated private directory handle throughout use. Full canonical
ancestry and development identity validation, coordinated wallet
replacement and crash recovery, process-wide protections, console-control
handling and actual backend call sites still require verification.
No changes to POSIX lock behavior, consensus, networking or wallet format.
Windows-only CI and persistent compiler caching remain in effect.

API references: Microsoft Win32 CreateFileW sharing modes,
GetFileInformationByHandle, GetFileSizeEx and CreateProcessW documentation.

## Windows checked development-root and identity gate

Build #79 passed the native exclusive lock and previous Windows gates;
the compiler cache recorded three hits and one miss (75 percent).

The next isolated gate pins each existing absolute local directory
component using non-delete-sharing handles, rejects ambiguous paths,
reparse points and noncanonical paths, and requires an owner-only
local NTFS leaf. The session holds the validated directory chain and
exclusive root lock. It rechecks directory identity and accepts only
the same exact private development marker used on POSIX. Explicit
initialization refuses an existing marker or any unrelated content,
and publishes a new flushed marker without overwrite. Missing,
unrecognized and inaccessible markers remain distinct outcomes.

The native fixtures verify explicit initialization, persistent identity,
duplicate-session refusal, foreign marker preservation, nonempty-root
refusal, hard/symbolic-linked markers, reparse-point ancestors and leaves,
and broadly accessible roots. No actual daemon, wallet, public network,
chain parameters or POSIX behavior changes in this gate.

This remains a private conformance test, not integrated backend support.
The marker is not proof of consensus or a security boundary against a
hostile owning account/administrator. Rechecks and non-delete-sharing
handles do not substitute for handle-relative namespace operations if
an untrusted process can mutate the ancestors. Authenticated wallet
replacement, directory-entry crash recovery, process/console lifecycle
protection, bounded IPC, separate-account tests and actual daemon, CLI
and Qt integration still require verification. The other platform
runners remain paused until the full Windows package is verified.

## Combined native Windows development build

Build #80 passed the standalone MSVC transport, checked-root/identity,
file, console and locked-memory gates (three cache hits and one miss).
At Steve's request, the remaining Windows stages are now one combined
candidate build, not a separate push for each isolated feature.

The existing MSVC gates remain mandatory. On that same Windows 2022 x64
worker, a separate native MSYS2 UCRT64 MinGW toolchain builds the actual
private daemon, CLI, Qt, benchmark and test executables. It uses the
existing pinned non-Qt dependency recipes, native MSYS2 Qt 6.8+ and
CMake, records exact toolchain package versions, and caches dependency
archives and compiler objects separately from MSVC. No other OS runner
is enabled. The complete native suite, all fourteen required suites,
private runtime markers, wallet and Qt tests, actual first-block smoke,
branding and source-archive gates remain required. The tests use Windows
ACL and authenticated named-pipe fixtures instead of POSIX-only
permissions/socket assumptions.

The candidate backend uses checked private NTFS roots and root locks,
authenticated bounded named-pipe control, native loopback Winsock, the
existing encrypted wallet format and signing/consensus code, and a
worker-thread Qt adapter using the same private control protocol.
Private wallet memory requires VirtualLock and WER exclusions and the
process requests WER no-heap reporting; protection failure fails closed.
An explicitly inherited stdin pipe supports supervised synthetic tests
and automation. Windows primary replacement revalidates authenticated
ciphertext under the root lock, flushes the new record, performs a
same-volume rename and verifies the resulting bytes.

The candidate ZIP uses the approved Windows asset name and contains the
three private programs and resolved native DLLs/plugins. Extract it and
exercise a disposable encrypted wallet, local daemon, CLI dashboard and
GUI launch with build-toolchain PATH removed. Generate notices, provenance
and SHA256SUMS after extraction succeeds, and independently rebuild and
retest the actual source archive. Upload diagnostics, not release
binaries, wallet state or cache contents.

This is an unverified integration candidate until native Windows gates
actually pass. WER settings do not prevent every full process dump or
privileged inspection. Same-account hostile ancestor mutation, arbitrary
process/console termination, separate-account denial and power-loss
directory-entry recovery need further security validation. Native MSYS2
package versions are recorded but not yet frozen as a release toolchain
lockfile. Neither public network activation nor public releases are
authorized. Keep all other runners paused pending full Windows validation.

### Combined Windows build #81 dependency correction

Build #81 (49078075499) passed the mandatory MSVC transport, file,
console and memory fixtures, compiler-cache gate and UCRT64/Qt setup.
The pinned Boost 1.92.0 archive was downloaded and verified, and its
B2 build engine compiled with GCC 16.2.0. However, native B2 rejected
the bare g++ command in user-config.jam before building the libraries.
The actual private binaries and subsequent tests were not reached.

The Windows-native Boost recipe now uses explicit UCRT64 .exe paths,
converted with cygpath, for the compiler, archive and resource tools,
and Windows-formatted include/library/staging paths. The generated Jam
configuration and compiler version are printed for diagnosis. Non-native
and existing Linux/macOS/cross-compiler recipes retain their previous
commands. All versions, source checksums, full Windows test/package
gates, caches and paused platform runners are retained. Native success
still requires the next CI run; no release or network activation occurs.

### Combined Windows build #82 — pinned static GMP and partial cache

Build #82 (49079781617) passed every standalone Windows gate with 100%
MSVC compiler cache hits. Boost 1.92.0 and GMP 6.3.0 built and were
cached locally, but the Chia BLS/RELIC configure output explicitly
selected the MSYS2 UCRT64 system libgmp.a. Its objects referenced
__imp___gmpn_* DLL imports and the static test/benchmark links failed.
The actual daemon, CLI, Qt and package gates were not reached.

The native-only BLS recipe now probes the pinned static GMP header and
archive, sets native Windows prefix, include and library search paths
and restricts CMake dependency searches to that prefix. Both historical
GMP find modules can clear their cached paths, so setting the cached
variables alone is not sufficient. Verify the final CMakeCache.txt
paths before building and preserve all BLS tests and benchmarks. Other
platform recipes, dependency versions, checksums and consensus behavior
remain unchanged. Native Windows verification is required.

When a dependency build fails later in the sequence, the Windows
workflow can retain a partial cache of complete locally checksum-verified
dependency archives and downloaded sources. The existing depends recipe
still rechecks its expected archive identities and pinned source hashes.
The partial key is separate from the complete dependency cache key;
no configured work directory, test state or wallet data is saved.
Remove older duplicate cache generations in GitHub Actions as necessary.
All other platform runners remain paused.

### Combined Windows build #83 — RELIC compiler include correction

Build #83 (49082443719) passed the existing native Windows primitives
with 100% MSVC cache hits and built Boost, OpenSSL, libevent, ZeroMQ
and GMP. Both CMake GMP searches and the static GMP probe selected
the pinned dependency, but the RELIC objects still referenced
__imp___gmpn_* imports. Its configure output shows that the historical
RELIC build rewrites CMAKE_C_FLAGS without the pinned include option.
The native recipe now explicitly carries that include in COMP while
preserving RELIC's existing optimization flags, verifies the final
generated RELIC C_FLAGS, enables verbose native compilation diagnostics,
and checks the completed RELIC archive for unexpected GMP DLL imports.
The underlying cryptographic algorithm, symbol namespace, dependency
versions and source checksums are unchanged. No tests are skipped.

The partial dependency archive verifier also failed without a useful
diagnostic in #83. Accept both standard GNU sha256sum text- and
binary-mode markers, validate the exact archive basename, recheck its
bytes, and print each checked archive or specific failure. A new
native run must establish that partial caching succeeds. Build #83
did not save a partial dependency cache. All non-Windows runners
remain paused. No full application or release validation is claimed.

### Combined Windows build #84 — native Qt executable discovery

Build #84 (49087600446) passed the standalone native Windows fixtures
with 100% MSVC cache hits, confirmed pinned static GMP and absence of
RELIC GMP DLL imports, and successfully built all ten native dependency
packages. The complete dependency cache was saved. Autoconf then found
all six required dynamic Qt modules at the required version, but
failed at "checking for moc ... no" / "MOC not found". No actual
application compilation was reached; a MinGW object-cache upload had
no files because the configure step stopped before compilation.

For the next native candidate, discover the required Qt executable
paths from the installed UCRT64 Qt base/tools package inventories.
Verify their versions against Qt6Core, export the actual executable
paths (MOC, UIC, RCC, LRELEASE and LUPDATE) in the parent configure
shell, and set the explicit Qt libexec/bin search directories using
MSYS-compatible paths. Print the discovered versions and paths before
configure. The same helper applies to the source-archive rebuild.
The dependency recipes, dependency cache identity, toolchain selection,
existing native tests, full Windows build/package gates and disabled
non-Windows runners remain unchanged. The next build must verify
discovery, application compilation and runtime behavior.

### Combined Windows build #85 — optional translation-update tool

Build #85 (49091310517) restored the exact complete native dependency
cache from #84, passed dependency verification and all standalone
MSVC fixtures (100% compiler-cache hits), and found four required Qt
6.12.1 executables: moc, uic, rcc and lrelease. The optional lupdate
executable returned nonzero with no diagnostic output during its
version probe. The previous preflight erroneously required it before
starting configure. No full application compilation was reached.

Match the existing BITCOIN_QT_CONFIGURE policy: all four required
tools must start and match Qt6Core. Attempt lupdate discovery and
version verification, logging its exit status if it fails. If it
is unavailable, retain an explicit warning, leave LUPDATE empty and
cache that optional result for AC_PATH_PROGS so configure cannot
rediscover the unusable executable. lupdate is needed only for the
explicit translation-source regeneration target; lrelease remains
required and translation compilation is unchanged. This does not
claim that lupdate itself has been repaired. Both normal and source
archive builds use the corrected policy.

No dependency recipes, cache identities, tests, consensus settings,
networking, application sources, or other platform runner conditions
are changed. Native Windows CI must still verify actual configure,
application compilation, full tests and packaging.

### Combined Windows build #86 — native runtime integration correction

Build #86 (49091668981) compiled and linked the actual Windows x64
private daemon, CLI, Qt wallet, native tests and benchmarks. All 14
dedicated native suites, the full native suite, the first GhostRider
block, standard Qt tests, source distribution and its archive
verification passed. Private loopback synchronization, dashboard RPC,
identity, header-first validation, persistent peers, mempool and relay
markers passed. The full MinGW compiler cache was saved. Wallet creation
failed closed before reading the passphrase: the former combined
initialization check did not identify which Windows API or quota check
failed. The private Qt fixture also failed during initialization; an
uncaught fixture exception prevented a useful Qt test diagnostic.
The Python source-directory self-test used a POSIX mode assertion on
Windows. The private branding audit rejected a newly added legacy name
in a source comment.

This candidate establishes and reads back the private WER no-heap
policy using a real process query handle. If the initial reporting
flags are unavailable, it sets the explicit policy and requires a
successful readback. It logs the precise failed operation and status
without printing secrets. If a restricted working-set quota prevents
the requested increase, smaller 64 KiB arenas are permitted only when
the existing quota can accommodate them and the actual allocator
successfully locks and registers the memory with WER. A protected
allocation probe and locked-byte check must pass before any wallet
operation. Unprotected allocation remains forbidden; neither a failed
probe nor a preinitialized secure pool is treated as success. The exact
cause of the former generic startup error remains unconfirmed until
the new diagnostics execute on Windows.

The source-directory self-test now checks a protected owner-only NTFS
DACL on Windows. The fixture creates directories exclusively with
the security descriptor at creation time, preserving rejection of
existing directories and symbolic links. POSIX retains its mode-0700
assertion. The Qt fixture reports initialization and early daemon
exit errors through the test framework instead of an uncaught exception.
The new legacy branding comment is reworded; reviewed upstream
attribution and consensus fixtures are unchanged.

All previous tests, dependency recipes, cache identities, full native
runtime and packaging gates remain enabled. Windows-only CI continues;
this is a test candidate, not a release. Native wallet, Qt, ZIP
verification and independent source rebuild still need to pass.

### Combined Windows build #87 — protect existing secure arenas and verify binary ACLs

Build #87 (49095211594) compiled all native programs in about four
minutes, with 635/638 cacheable compiler calls hitting (99.53%).
The complete dependency cache, full native suite, all fourteen
dedicated suites, first-block smoke, standard Qt tests, private
branding audit and source archive passed. Wallet startup failed closed
because static initialization had already allocated secure arenas.
The Windows source-directory self-test rejected the valid local
administrator SID when Windows rendered it as the SDDL alias LA.

Before reading wallet input, protect all existing arenas under the
pool mutex using successful VirtualLock and WER exclusion registration.
Preserve live allocations. Track successful registrations for cleanup,
including partial promotion, and update locked-byte accounting only
when all existing regions have been protected. Working set headroom
includes existing arena sizes. Require the original WER policy
readback and actual protected allocation probe; new arenas also
require both protections. Failure still prevents wallet startup.
This does not establish security of arbitrary pre-startup allocations
or immunity from full process dumps.

The Python ACL fixture now checks actual binary owner and ACE SIDs,
a protected valid DACL, exactly one non-inherited allow ACE, and the
exact FILE_ALL_ACCESS mask. Explicitly reject an added broad ACE and
restore the disposable directory afterward. Echo the private Qt test
log so native GUI launcher output cannot obscure diagnostic failures.

Keep the full Windows suite, dependency and compiler caches, consensus
settings and all non-Windows pauses unchanged. The allocator header
change can invalidate cached objects. Wallet/Qt integration, ZIP
verification and source rebuild still need native CI verification.

### Combined Windows build #89 — complete source distribution

Build #89 (49101083324) passed actual native Windows compilation,
all checkout tests, private wallet and Qt integration, native ZIP
creation, extracted package runtime verification, notices, provenance
and checksums. The extracted source archive also compiled and passed
its native and runtime tests, but two Python checks failed: the
development fund and genesis serialization sources were absent from
the archive. All four tracked contrib/austrabyte files are now explicit
Automake distribution inputs and mandatory byte-checked archive members.
Regression tests reject each missing or stale contribution file before
the independent compilation begins.

The checkout compiler cache hit rate was 637/638 (99.84%); the archive
rebuild reached only 35/638 (5.49%). Preserve the exact #89 extraction
path across future Windows runs to give compatible cached objects a
stable directory identity. The directory must be created exclusively,
the archive must be freshly extracted, Git remains disabled for the
source rebuild, and the full independent compilation and test gates
remain required. No pre-existing source tree or test results are reused.
The next native run must establish actual cache reuse and source test
success. No dependency recipes, consensus settings, public-network
restrictions, or other platform runner conditions change.

## Parallel eight-target native validation

Following the successful Intel backend and headless archive gates (#99 and
#100), run all eight target candidates concurrently in the private
development workflow. The five Ubuntu jobs use their matching native
x86-64 or ARM64 runners. Ubuntu 22.04 and 24.04 build pinned native Qt
from the existing checked source recipes; Ubuntu 26.04 and Debian 13
use compatible system Qt. Windows retains its full native ZIP gate.
The Intel macOS job now also builds the pinned native Qt stack, requires
the standard and private Qt suites, checks frontend isolation, and
independently rebuilds the source archive with Qt enabled. Its existing
headless archive extraction gate remains mandatory.

Scope caches by platform, native toolchain and dependency recipe. Preserve
all private runtime tests, source rebuilds, checksum validation and
licensing. The Linux development archive checks the native ELF architecture
and records a SHA-256 receipt. The matrix does not cancel sibling jobs on
failure. Only evidence is uploaded, not a public release.

This is parallel candidate validation, not completed release publication.
MacOS GUI deployment/relocated app verification and final target-named
archives, aggregate notices, provenance, checksums and final integrated
release verification still require completion. No public network
activation is authorized.

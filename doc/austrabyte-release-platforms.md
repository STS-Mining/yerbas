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

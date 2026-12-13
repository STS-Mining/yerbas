// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_PRIVATE_FILE_H
#define AUSTRABYTE_PRIVATE_FILE_H
#if defined(_WIN32)
#include "support/lockedpool.h"
namespace AustrabytePrivateFile {
// This is a WER/locked-memory policy, not a guarantee against arbitrary dumps.
inline int DisableDumps() { return LockedPoolManager::RequirePrivateWindowsMemory() ? 0 : -1; }
}
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#if defined(__linux__)
#include <linux/fs.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#elif defined(__APPLE__)
#include <sys/ptrace.h>
#include <sys/resource.h>
#else
#error Unsupported private wallet file platform
#endif

namespace AustrabytePrivateFile {
inline int DisableDumps()
{
#if defined(__linux__)
    return ::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#else
    struct rlimit limit{0, 0};
    if (::setrlimit(RLIMIT_CORE, &limit) != 0) return -1;
    return ::ptrace(PT_DENY_ATTACH, 0, nullptr, 0);
#endif
}

inline int CreateTemporary(char* pattern)
{
#if defined(__linux__)
    return ::mkostemp(pattern, O_CLOEXEC);
#else
    // As with sockets, the private process does not fork/exec here.
    const int fd = ::mkstemp(pattern);
    if (fd < 0) return fd;
    const int flags = ::fcntl(fd, F_GETFD);
    if (flags >= 0 && ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) != -1) return fd;
    const int saved = errno;
    ::close(fd);
    ::unlink(pattern);
    errno = saved;
    return -1;
#endif
}

inline int PublishNew(const char* temporary, const char* destination)
{
#if defined(__linux__)
    return ::syscall(SYS_renameat2, AT_FDCWD, temporary, AT_FDCWD, destination, RENAME_NOREPLACE);
#else
    return ::renamex_np(temporary, destination, RENAME_EXCL);
#endif
}
}
#endif // platform
#endif

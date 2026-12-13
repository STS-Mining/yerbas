// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_POSIX_H
#define AUSTRABYTE_POSIX_H
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(AUSTRABYTE_POSIX_DIAGNOSTICS)
#include <cstdio>
#endif

// Local transport primitives only; no chain selection or public endpoints.
namespace AustrabytePosix {
inline bool OwningPeer(int fd)
{
#if defined(__linux__)
    struct ucred peer{};
    socklen_t length = sizeof(peer);
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) == 0 &&
        length == sizeof(peer) && peer.uid == ::geteuid();
#elif defined(__APPLE__)
    uid_t user{};
    gid_t group{};
    return ::getpeereid(fd, &user, &group) == 0 && user == ::geteuid();
#else
#error Unsupported private POSIX transport platform
#endif
}

inline int Trace(int result, const char* operation)
{
#if defined(AUSTRABYTE_POSIX_DIAGNOSTICS)
    const int saved = errno;
    std::fprintf(stderr, "POSIX %s result=%d errno=%d\n", operation, result, saved);
    errno = saved;
#else
    (void)operation;
#endif
    return result;
}

inline int Configure(int fd, bool nonblocking, bool inheritedSignalProtection = false)
{
    if (fd < 0) return fd;
    const int flags = Trace(::fcntl(fd, F_GETFD), "get descriptor flags");
    bool valid = flags >= 0 && Trace(::fcntl(fd, F_SETFD, flags | FD_CLOEXEC), "set close-on-exec") != -1;
    if (valid && nonblocking) {
        const int status = Trace(::fcntl(fd, F_GETFL), "get status flags");
        valid = status >= 0 && Trace(::fcntl(fd, F_SETFL, status | O_NONBLOCK), "set nonblocking") != -1;
    }
#if defined(__APPLE__)
    int enabled = 1;
    if (valid && !inheritedSignalProtection)
        valid = Trace(::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)), "disable SIGPIPE") == 0;
#else
    (void)inheritedSignalProtection;
#endif
    if (valid) return fd;
    const int saved = errno;
    ::close(fd);
    errno = saved;
    return -1;
}

inline int Socket(int family, bool nonblocking = false)
{
#if defined(__linux__)
    return ::socket(family, SOCK_STREAM | SOCK_CLOEXEC | (nonblocking ? SOCK_NONBLOCK : 0), 0);
#else
    // The private processes do not fork/exec while creating these sockets.
    // Configure before making the descriptor available to any caller.
    return Configure(::socket(family, SOCK_STREAM, 0), nonblocking);
#endif
}

inline int Accept(int listener, sockaddr* address = nullptr, socklen_t* size = nullptr, bool nonblocking = false)
{
#if defined(__linux__)
    return ::accept4(listener, address, size, SOCK_CLOEXEC | (nonblocking ? SOCK_NONBLOCK : 0));
#else
    // XNU inherits SO_NOSIGPIPE from the listener. Reapplying socket
    // options after a peer has already closed can fail with EINVAL.
    int enabled = 0;
    socklen_t length = sizeof(enabled);
    if (::getsockopt(listener, SOL_SOCKET, SO_NOSIGPIPE, &enabled, &length) != 0) return -1;
    if (length != sizeof(enabled) || !enabled) { errno = EINVAL; return -1; }
    return Configure(Trace(::accept(listener, address, size), "accept"), nonblocking, true);
#endif
}

inline ssize_t Send(int fd, const void* data, size_t size)
{
#if defined(__linux__)
    return ::send(fd, data, size, MSG_NOSIGNAL);
#else
    return ::send(fd, data, size, 0); // SO_NOSIGPIPE is required by Configure.
#endif
}
}
#endif

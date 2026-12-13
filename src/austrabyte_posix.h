// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_POSIX_H
#define AUSTRABYTE_POSIX_H
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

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

inline int Configure(int fd, bool nonblocking)
{
    if (fd < 0) return fd;
    const int flags = ::fcntl(fd, F_GETFD);
    bool valid = flags >= 0 && ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) != -1;
    if (valid && nonblocking) {
        const int status = ::fcntl(fd, F_GETFL);
        valid = status >= 0 && ::fcntl(fd, F_SETFL, status | O_NONBLOCK) != -1;
    }
#if defined(__APPLE__)
    int enabled = 1;
    if (valid) valid = ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0;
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
    return Configure(::accept(listener, address, size), nonblocking);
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

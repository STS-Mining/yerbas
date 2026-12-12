// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_LOCAL_CONTROL_H
#define AUSTRABYTE_LOCAL_CONTROL_H

// Linux-only private development control channel. No TCP listener,
// inherited configuration, wallet, network-selection or mining interface.
#include "fs.h"

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace AustrabyteLocal {
// Display identity only; never use it as a chain or transport identifier.
constexpr char APPLICATION[] = "AustraByte Development";
constexpr char IDENTITY[] = "AustraByte isolated development v1\n";
constexpr char IDENTITY_FILE[] = "abyte-development.identity";
constexpr char LOCK_FILE[] = "abyte-development.lock";
constexpr char SOCKET_FILE[] = "abyte-control.sock";
// Explicit development transport limits, not public consensus limits.
constexpr size_t MAX_BLOCK_HEX = 65536;
constexpr size_t MAX_CHAIN_HEX = 1024 * 1024;
constexpr size_t MAX_REQUEST = MAX_BLOCK_HEX + 256;
constexpr size_t MAX_RESPONSE = MAX_CHAIN_HEX + 8192;

class FD {
    int fd{-1};
public:
    explicit FD(int value = -1) : fd(value) {}
    ~FD() { if (fd >= 0) ::close(fd); }
    FD(const FD&) = delete;
    FD& operator=(const FD&) = delete;
    int Get() const { return fd; }
    void Reset(int value) {
        if (fd >= 0) ::close(fd);
        fd = value;
    }
};

inline std::runtime_error SystemError(const char* operation)
{
    const int code = errno;
    return std::runtime_error(std::string(operation) + ": " + std::strerror(code));
}

inline void CheckPrivateFile(int fd)
{
    struct stat st{};
    if (::fstat(fd, &st) != 0) throw SystemError("stat private file");
    if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() ||
        st.st_nlink != 1 || (st.st_mode & 0077))
        throw std::runtime_error("Unsafe development identity or lock file");
}

inline sockaddr_un SocketAddress(const fs::path& root)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto path = (root / SOCKET_FILE).string();
    if (path.size() >= sizeof(address.sun_path))
        throw std::runtime_error("Development datadir path is too long for local control socket");
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    return address;
}

inline fs::path CheckRoot(const std::string& name)
{
    const fs::path root(name);
    // Require the caller to create and explicitly name a private directory.
    // Do not follow symlinks or silently normalize an ambiguous path.
    if (name.empty() || !root.is_absolute() || fs::canonical(root) != root)
        throw std::runtime_error("Use an existing absolute canonical development datadir");
    struct stat st{};
    if (::lstat(root.c_str(), &st) != 0) throw SystemError("stat development datadir");
    if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() ||
        (st.st_mode & 0077) || (st.st_mode & 0700) != 0700)
        throw std::runtime_error("Development datadir must be owned by this user and mode 0700");
    SocketAddress(root);
    return root;
}

inline bool HasIdentity(const fs::path& root)
{
    FD marker(::open((root / IDENTITY_FILE).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (marker.Get() < 0) {
        if (errno == ENOENT) return false;
        throw SystemError("open development identity");
    }
    CheckPrivateFile(marker.Get());
    std::string content;
    char buffer[sizeof(IDENTITY)];
    for (;;) {
        const auto n = ::read(marker.Get(), buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) throw SystemError("read development identity");
        if (n == 0) break;
        content.append(buffer, static_cast<size_t>(n));
        if (content.size() >= sizeof(IDENTITY))
            throw std::runtime_error("Unrecognized development identity");
    }
    if (content != IDENTITY) throw std::runtime_error("Unrecognized development identity");
    return true;
}

inline void RequireEmptyForInit(const fs::path& root)
{
    // A failed or interrupted init must be inspected explicitly, not
    // overwritten. Only our lock file may already exist.
    for (fs::directory_iterator it(root), end; it != end; ++it) {
        if (it->path().filename() != LOCK_FILE)
            throw std::runtime_error("Initialisation requires a new empty development datadir");
    }
}

inline void WriteIdentity(const fs::path& root)
{
    FD marker(::open((root / IDENTITY_FILE).c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (marker.Get() < 0) throw SystemError("create development identity");
    size_t sent = 0;
    while (sent < sizeof(IDENTITY) - 1) {
        const auto n = ::write(marker.Get(), IDENTITY + sent, sizeof(IDENTITY) - 1 - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw SystemError("write development identity");
        sent += static_cast<size_t>(n);
    }
    if (::fsync(marker.Get()) != 0) throw SystemError("sync development identity");
}

class RootLock {
    FD lock;
public:
    explicit RootLock(const fs::path& root) {
        lock.Reset(::open((root / LOCK_FILE).c_str(),
            O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
        if (lock.Get() < 0) throw SystemError("open development lock");
        CheckPrivateFile(lock.Get());
        if (::flock(lock.Get(), LOCK_EX | LOCK_NB) != 0)
            throw std::runtime_error("Development datadir already in use or cannot be locked");
    }
};

inline void CheckSocketPath(const fs::path& root, bool removeStale)
{
    const auto path = root / SOCKET_FILE;
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) {
        if (errno == ENOENT && removeStale) return;
        throw SystemError("stat development control socket");
    }
    if (!S_ISSOCK(st.st_mode) || st.st_uid != ::geteuid())
        throw std::runtime_error("Unsafe development control socket path");
    if (removeStale && ::unlink(path.c_str()) != 0)
        throw SystemError("remove stale development control socket");
}

inline void SetSocketTimeouts(int fd, int seconds = 3)
{
    timeval timeout{seconds, 0};
    if (::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)))
        throw SystemError("set development control timeout");
}

// Connect only to a same-user, explicitly initialized local development
// root. There is no hostname, TCP, port or inherited RPC fallback.
inline void ConnectControl(const fs::path& root, FD& fd, int timeout = 3)
{
    if (!HasIdentity(root)) throw std::runtime_error("Not an AustraByte development datadir");
    CheckSocketPath(root, false);
    fd.Reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (fd.Get() < 0) throw SystemError("create development control client");
    SetSocketTimeouts(fd.Get(), timeout);
    const auto address = SocketAddress(root);
    if (::connect(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        throw SystemError("connect to development node");
    ucred peer{};
    socklen_t length = sizeof(peer);
    if (::getsockopt(fd.Get(), SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 ||
        length != sizeof(peer) || peer.uid != ::geteuid())
        throw std::runtime_error("Development control server is not the owning user");
}

inline void SendAll(int fd, const std::string& message)
{
    size_t sent = 0;
    while (sent < message.size()) {
        const auto n = ::send(fd, message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw SystemError("send development control message");
        sent += static_cast<size_t>(n);
    }
}

inline std::string ReadLine(int fd, size_t maximum)
{
    std::string line;
    char buffer[256];
    while (line.size() <= maximum) {
        const auto n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("Incomplete development control message");
        line.append(buffer, static_cast<size_t>(n));
        const auto end = line.find('\n');
        if (end != std::string::npos) {
            if (end > maximum || end + 1 != line.size())
                throw std::runtime_error("Invalid development control message framing");
            return line.substr(0, end);
        }
    }
    throw std::runtime_error("Development control message exceeds limit");
}

} // namespace AustrabyteLocal
#endif // AUSTRABYTE_LOCAL_CONTROL_H

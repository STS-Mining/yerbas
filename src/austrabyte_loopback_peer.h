// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_LOOPBACK_PEER_H
#define AUSTRABYTE_LOOPBACK_PEER_H

// Bounded, read-only Linux loopback peer transport. Not the public P2P
// protocol, not authenticated RPC, and never a configurable bind address.
#include "austrabyte_local_control.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <netinet/in.h>
#include <poll.h>

namespace AustrabyteLoopback {
namespace L = AustrabyteLocal;
using Clock = std::chrono::steady_clock;
constexpr char REQUEST[] = "abyte-dev-v1 getchain\n";
constexpr int IO_SECONDS = 2;

inline int ParsePort(const std::string& text, bool allowZero)
{
    if (text.empty() || text.size() > 5)
        throw std::runtime_error("Development peer port must be numeric");
    int port = 0;
    for (const char c : text) {
        if (c < '0' || c > '9')
            throw std::runtime_error("Development peer port must be numeric");
        port = port * 10 + (c - '0');
    }
    if ((allowZero && port == 0) || (port >= 1024 && port <= 65535)) return port;
    throw std::runtime_error("Development peer port must be 1024-65535 (or 0 for automatic listen port)");
}

inline sockaddr_in Address(int port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

// One absolute deadline across each connection, not a renewable timeout
// per byte. All sockets are nonblocking, including connect and accept.
inline void Wait(int fd, short events, Clock::time_point deadline)
{
    for (;;) {
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero())
            throw std::runtime_error("Development peer deadline exceeded");
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
        pollfd ready{fd, events, 0};
        const int result = ::poll(&ready, 1, static_cast<int>(milliseconds + 1));
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) throw L::SystemError("poll development peer");
        if (!result) continue;
        if (ready.revents & POLLNVAL)
            throw std::runtime_error("Development peer socket invalid");
        return; // The subsequent socket operation handles error/hangup/EOF.
    }
}

inline void Send(int fd, const std::string& message, Clock::time_point deadline)
{
    size_t offset = 0;
    while (offset < message.size()) {
        Wait(fd, POLLOUT, deadline);
        const auto count = ::send(fd, message.data() + offset, message.size() - offset, MSG_NOSIGNAL);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (count <= 0) throw L::SystemError("send development peer message");
        offset += static_cast<size_t>(count);
    }
    if (::shutdown(fd, SHUT_WR) != 0) throw L::SystemError("finish development peer message");
}

// Exactly one newline-terminated message followed by write-side EOF.
// Reject trailing or oversized data before passing it to the decoder.
inline std::string Receive(int fd, size_t maximum, Clock::time_point deadline)
{
    std::string message;
    char buffer[4096];
    for (;;) {
        Wait(fd, POLLIN, deadline);
        const auto count = ::recv(fd, buffer, sizeof(buffer), 0);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (count < 0) throw L::SystemError("receive development peer message");
        if (count == 0) break;
        if (static_cast<size_t>(count) > maximum - message.size())
            throw std::runtime_error("Development peer message exceeds limit");
        message.append(buffer, static_cast<size_t>(count));
    }
    if (message.empty() || message.back() != '\n' ||
        message.find('\n') != message.size() - 1 ||
        message.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid development peer framing");
    return message;
}

inline std::string Fetch(int port)
{
    if (port < 1024 || port > 65535) throw std::runtime_error("Invalid development peer port");
    L::FD fd(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (fd.Get() < 0) throw L::SystemError("create development peer socket");
    const auto deadline = Clock::now() + std::chrono::seconds(IO_SECONDS);
    const auto address = Address(port);
    if (::connect(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        if (errno != EINPROGRESS) throw L::SystemError("connect development peer");
        Wait(fd.Get(), POLLOUT, deadline);
        int error = 0;
        socklen_t size = sizeof(error);
        if (::getsockopt(fd.Get(), SOL_SOCKET, SO_ERROR, &error, &size) != 0)
            throw L::SystemError("check development peer connection");
        if (error) {
            errno = error;
            throw L::SystemError("connect development peer");
        }
    }
    Send(fd.Get(), REQUEST, deadline);
    return Receive(fd.Get(), L::MAX_RESPONSE, deadline);
}

// Serve immutable serialized snapshots on a separate thread. This thread
// never reads node databases, validates blocks, or runs CLI commands.
class Server {
    L::FD fd;
    std::mutex mutex;
    std::string snapshot;
    std::atomic<bool> done{false};
    std::atomic<bool> healthy{true};
    std::thread worker;
    int port{-1};

    void Run()
    {
        while (!done.load()) {
            pollfd ready{fd.Get(), POLLIN, 0};
            const int count = ::poll(&ready, 1, 100);
            if (count < 0 && errno == EINTR) continue;
            if (count < 0 || (count && !(ready.revents & POLLIN))) {
                healthy.store(false);
                return;
            }
            if (!count) continue;
            sockaddr_in peer{};
            socklen_t size = sizeof(peer);
            L::FD client(::accept4(fd.Get(), reinterpret_cast<sockaddr*>(&peer),
                                   &size, SOCK_NONBLOCK | SOCK_CLOEXEC));
            if (client.Get() < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                healthy.store(false);
                return;
            }
            try {
                if (size != sizeof(peer) || peer.sin_family != AF_INET ||
                    peer.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
                    continue;
                const auto deadline = Clock::now() + std::chrono::seconds(IO_SECONDS);
                if (Receive(client.Get(), 128, deadline) != REQUEST) {
                    Send(client.Get(), "{\"error\":\"unsupported development peer request\"}\n", deadline);
                    continue;
                }
                std::string reply;
                {
                    std::lock_guard<std::mutex> guard(mutex);
                    reply = snapshot;
                }
                Send(client.Get(), reply, deadline);
            } catch (const std::exception&) {
                // A malformed or stalled peer cannot mutate chain state.
            }
        }
    }

public:
    Server(int listenPort, std::string initial) : snapshot(std::move(initial))
    {
        fd.Reset(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        if (fd.Get() < 0) throw L::SystemError("create development peer listener");
        int reuse = 1;
        if (::setsockopt(fd.Get(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0)
            throw L::SystemError("set development peer listener option");
        auto address = Address(listenPort);
        if (::bind(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
            ::listen(fd.Get(), 8) != 0)
            throw L::SystemError("bind development loopback peer listener");
        socklen_t size = sizeof(address);
        if (::getsockname(fd.Get(), reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
            size != sizeof(address) || address.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
            throw std::runtime_error("Development listener address verification failed");
        port = ntohs(address.sin_port);
        worker = std::thread(&Server::Run, this);
    }

    ~Server()
    {
        done.store(true);
        if (worker.joinable()) worker.join();
    }

    int Port() const { return port; }
    bool Healthy() const { return healthy.load(); }

    void Publish(std::string value)
    {
        if (value.size() > L::MAX_RESPONSE)
            throw std::runtime_error("Development peer snapshot exceeds limit");
        std::lock_guard<std::mutex> guard(mutex);
        snapshot = std::move(value);
    }
};

} // namespace AustrabyteLoopback
#endif // AUSTRABYTE_LOOPBACK_PEER_H

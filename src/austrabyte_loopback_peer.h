// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_LOOPBACK_PEER_H
#define AUSTRABYTE_LOOPBACK_PEER_H

// Bounded, read-only Linux loopback peer transport. Not the public P2P
// protocol, not authenticated RPC, and never a configurable bind address.
#include "austrabyte_local_control.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <set>
#include <sstream>
#include <vector>
#include <univalue.h>
#include <chrono>
#include <mutex>
#include <thread>
#include <netinet/in.h>
#include <poll.h>

namespace AustrabyteLoopback {
namespace L = AustrabyteLocal;
using Clock = std::chrono::steady_clock;
constexpr int PROTOCOL = 4;
constexpr char HELLO_PREFIX[] = "abyte-dev-v4 hello ";
constexpr char REQUEST_PREFIX[] = "abyte-dev-v4 getheaders ";
constexpr char BLOCK_REQUEST_PREFIX[] = "abyte-dev-v4 getblocks ";
constexpr char HEADERS_CAP[] = "headers-v1";
constexpr char BLOCKS_CAP[] = "blocks-v1";
constexpr char HINTS_CAP[] = "peer-hints-v1";
// Optional backwards-compatible capability; protocol v4 chain sync
// remains available when either node does not enable transaction relay.
constexpr char RELAY_CAP[] = "tx-pull-v1";
constexpr char RELAY_PREFIX[] = "abyte-dev-v4 gettransactions ";
constexpr size_t MAX_RELAY_TXS = 64;
constexpr size_t MAX_RELAY_TX_HEX = 2 * 16 * 1024;
constexpr size_t MAX_RELAY_HEX = 2 * 128 * 1024;
constexpr size_t MAX_RELAY_RESPONSE = MAX_RELAY_HEX + 8192;
constexpr size_t MAX_HELLO_RESPONSE = 4096;
constexpr size_t MAX_HINTS = 16;
constexpr size_t HEADER_HEX_SIZE = 160;
constexpr size_t MAX_LOCATOR_HASHES = 256;
constexpr size_t MAX_LOCATOR_REQUEST = 65 * MAX_LOCATOR_HASHES + 256;
constexpr size_t MAX_PEERS = 4;
constexpr size_t MAX_HEADER_RESPONSE = MAX_LOCATOR_HASHES * (HEADER_HEX_SIZE + 3) + 4096;
constexpr int IO_SECONDS = 2;

inline bool CanonicalHash(const std::string& value)
{
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

inline std::string MakeHello(const std::string& genesis, const std::string& challenge)
{
    if (!CanonicalHash(genesis) || !CanonicalHash(challenge))
        throw std::runtime_error("Development hello encoding invalid");
    return std::string(HELLO_PREFIX) + genesis + " " + challenge + "\n";
}

inline std::string MakeRequest(const std::string& instance, const std::vector<std::string>& locator)
{
    if (!CanonicalHash(instance) || locator.empty() || locator.size() > MAX_LOCATOR_HASHES)
        throw std::runtime_error("Development locator size invalid");
    std::set<std::string> seen;
    std::string request = std::string(REQUEST_PREFIX) + instance + " ";
    for (size_t i = 0; i < locator.size(); ++i) {
        if (!CanonicalHash(locator[i]) || !seen.insert(locator[i]).second)
            throw std::runtime_error("Development locator hash invalid or repeated");
        if (i) request += ' ';
        request += locator[i];
    }
    return request + "\n";
}

inline std::vector<std::string> ParseLocator(const std::string& request, const std::string& instance)
{
    const std::string prefix = std::string(REQUEST_PREFIX) + instance + " ";
    if (request.size() > MAX_LOCATOR_REQUEST ||
        request.compare(0, prefix.size(), prefix) != 0)
        throw std::runtime_error("Unsupported development peer request");
    std::istringstream input(request.substr(prefix.size()));
    std::vector<std::string> locator;
    std::string hash;
    while (input >> hash) {
        if (locator.size() >= MAX_LOCATOR_HASHES)
            throw std::runtime_error("Development locator exceeds limit");
        locator.push_back(hash);
    }
    if (MakeRequest(instance, locator) != request)
        throw std::runtime_error("Noncanonical development locator");
    return locator;
}

inline std::string MakeBlockRequest(const std::string& instance, const std::string& ancestor, const std::string& tip)
{
    if (!CanonicalHash(instance) || !CanonicalHash(ancestor) || !CanonicalHash(tip) || ancestor == tip)
        throw std::runtime_error("Development block request range invalid");
    return std::string(BLOCK_REQUEST_PREFIX) + instance + " " + ancestor + " " + tip + "\n";
}

inline std::string MakeRelayRequest(const std::string& instance, const std::string& tip)
{
    if (!CanonicalHash(instance) || !CanonicalHash(tip))
        throw std::runtime_error("Development relay request identity invalid");
    return std::string(RELAY_PREFIX) + instance + " " + tip + "\n";
}

// Immutable active-path snapshot. Hashes include genesis; serialized
// headers and blocks exclude genesis. Only the main thread constructs it.
struct Snapshot {
    std::string chain;
    std::string instance;
    int listenPort{-1};
    bool discovery{false};
    bool relay{false};
    std::vector<std::string> transactions;
    std::vector<int> hints;
    std::vector<std::string> hashes;
    std::vector<std::string> headers;
    std::vector<std::string> blocks;

    std::string Reply(const std::string& request) const
    {
        if (hashes.empty() || hashes.size() > MAX_LOCATOR_HASHES ||
            headers.size() + 1 != hashes.size() || blocks.size() != headers.size())
            throw std::runtime_error("Development peer snapshot invalid");
        if (!CanonicalHash(instance) || listenPort < 1024 || listenPort > 65535)
            throw std::runtime_error("Development peer instance invalid");
        if (request.compare(0, sizeof(HELLO_PREFIX) - 1, HELLO_PREFIX) == 0) {
            std::istringstream input(request.substr(sizeof(HELLO_PREFIX) - 1));
            std::string genesis, challenge;
            if (!(input >> genesis >> challenge) || MakeHello(genesis, challenge) != request ||
                genesis != hashes.front())
                throw std::runtime_error("Development hello identity or genesis mismatch");
            UniValue result(UniValue::VOBJ), caps(UniValue::VARR), ports(UniValue::VARR);
            caps.push_back(HEADERS_CAP);
            caps.push_back(BLOCKS_CAP);
            if (relay) caps.push_back(RELAY_CAP);
            if (discovery) {
                caps.push_back(HINTS_CAP);
                for (const int hint : hints) ports.push_back(UniValue(hint));
            }
            result.push_back(Pair("protocol", PROTOCOL));
            result.push_back(Pair("chain", chain));
            result.push_back(Pair("genesis", hashes.front()));
            result.push_back(Pair("challenge", challenge));
            result.push_back(Pair("instance", instance));
            result.push_back(Pair("listen_port", listenPort));
            result.push_back(Pair("capabilities", caps));
            result.push_back(Pair("peer_hints", ports));
            UniValue reply(UniValue::VOBJ);
            reply.push_back(Pair("result", result));
            return reply.write() + "\n";
        }
        if (request.compare(0, sizeof(RELAY_PREFIX) - 1, RELAY_PREFIX) == 0) {
            // Export a read-only pending snapshot, never accept remote
            // submissions or advertise transactions across different tips.
            if (!relay || request != MakeRelayRequest(instance, hashes.back()))
                throw std::runtime_error("Development relay disabled or tip/instance changed");
            if (transactions.size() > MAX_RELAY_TXS)
                throw std::runtime_error("Development relay snapshot count invalid");
            UniValue result(UniValue::VOBJ), txs(UniValue::VARR);
            size_t total = 0;
            for (const auto& hex : transactions) {
                if (hex.empty() || hex.size() % 2 || hex.size() > MAX_RELAY_TX_HEX ||
                    hex.size() > MAX_RELAY_HEX - total)
                    throw std::runtime_error("Development relay snapshot budget invalid");
                total += hex.size();
                txs.push_back(hex);
            }
            result.push_back(Pair("protocol", PROTOCOL));
            result.push_back(Pair("instance", instance));
            result.push_back(Pair("chain", chain));
            result.push_back(Pair("genesis", hashes.front()));
            result.push_back(Pair("ancestor", hashes.back()));
            result.push_back(Pair("tip", hashes.back()));
            result.push_back(Pair("transactions", txs));
            UniValue reply(UniValue::VOBJ);
            reply.push_back(Pair("result", result));
            auto encoded = reply.write() + "\n";
            if (encoded.size() > MAX_RELAY_RESPONSE)
                throw std::runtime_error("Development relay response exceeds limit");
            return encoded;
        }
        size_t common;
        const bool bodies = request.compare(0, sizeof(BLOCK_REQUEST_PREFIX) - 1, BLOCK_REQUEST_PREFIX) == 0;
        if (bodies) {
            // Pin the body response to the exact active tip advertised
            // during the header exchange. A changed tip requires retry.
            std::istringstream input(request.substr(sizeof(BLOCK_REQUEST_PREFIX) - 1));
            std::string token, ancestor, tip;
            if (!(input >> token >> ancestor >> tip) || token != instance ||
                MakeBlockRequest(instance, ancestor, tip) != request || tip != hashes.back())
                throw std::runtime_error("Development peer block range changed or invalid");
            const auto it = std::find(hashes.begin(), hashes.end(), ancestor);
            if (it == hashes.end() || it + 1 == hashes.end())
                throw std::runtime_error("Development peer block ancestor unknown");
            common = static_cast<size_t>(it - hashes.begin());
        } else {
            const auto locator = ParseLocator(request, instance);
            if (locator.back() != hashes.front())
                throw std::runtime_error("Development peer identity or genesis mismatch");
            const std::set<std::string> known(locator.begin(), locator.end());
            common = hashes.size() - 1;
            while (common && !known.count(hashes[common])) --common;
        }
        UniValue result(UniValue::VOBJ), suffix(UniValue::VARR);
        size_t total = 0;
        for (size_t i = common; i < blocks.size(); ++i) {
            const auto& hex = bodies ? blocks[i] : headers[i];
            if ((bodies ? hex.size() > L::MAX_BLOCK_HEX : hex.size() != HEADER_HEX_SIZE) ||
                hex.size() > L::MAX_CHAIN_HEX - total)
                throw std::runtime_error("Development peer suffix exceeds budget");
            total += hex.size();
            suffix.push_back(hex);
        }
        result.push_back(Pair("protocol", PROTOCOL));
        result.push_back(Pair("instance", instance));
        result.push_back(Pair("chain", chain));
        result.push_back(Pair("genesis", hashes.front()));
        result.push_back(Pair("ancestor", hashes[common]));
        result.push_back(Pair("tip", hashes.back()));
        result.push_back(Pair(bodies ? "blocks" : "headers", suffix));
        UniValue reply(UniValue::VOBJ);
        reply.push_back(Pair("result", result));
        auto encoded = reply.write() + "\n";
        if (encoded.size() > (bodies ? L::MAX_RESPONSE : MAX_HEADER_RESPONSE))
            throw std::runtime_error("Development peer response exceeds limit");
        return encoded;
    }
};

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

inline std::string Fetch(int port, const std::string& request, size_t maxResponse)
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
    Send(fd.Get(), request, deadline);
    return Receive(fd.Get(), maxResponse, deadline);
}

// Serve immutable serialized snapshots on a separate thread. This thread
// never reads node databases, validates blocks, or runs CLI commands.
class Server {
    L::FD fd;
    std::mutex mutex;
    std::shared_ptr<const Snapshot> snapshot;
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
                const auto request = Receive(client.Get(), MAX_LOCATOR_REQUEST, deadline);
                std::shared_ptr<const Snapshot> current;
                {
                    std::lock_guard<std::mutex> guard(mutex);
                    current = snapshot;
                }
                std::string reply;
                try {
                    reply = current->Reply(request);
                } catch (const std::exception& e) {
                    UniValue error(UniValue::VOBJ);
                    error.push_back(Pair("error", std::string(e.what())));
                    reply = error.write() + "\n";
                }
                Send(client.Get(), reply, deadline);
            } catch (const std::exception&) {
                // A malformed or stalled peer cannot mutate chain state.
            }
        }
    }

public:
    Server(int listenPort, Snapshot initial)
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
        initial.listenPort = port;
        snapshot = std::make_shared<const Snapshot>(std::move(initial));
        worker = std::thread(&Server::Run, this);
    }

    ~Server()
    {
        done.store(true);
        if (worker.joinable()) worker.join();
    }

    int Port() const { return port; }
    bool Healthy() const { return healthy.load(); }

    void Publish(Snapshot value)
    {
        value.listenPort = port;
        auto next = std::make_shared<const Snapshot>(std::move(value));
        std::lock_guard<std::mutex> guard(mutex);
        snapshot = std::move(next);
    }
};

} // namespace AustrabyteLoopback
#endif // AUSTRABYTE_LOOPBACK_PEER_H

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
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <poll.h>
#endif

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

#if defined(_WIN32)
using SocketType = SOCKET;
using PollDescriptor = WSAPOLLFD;
using AddressSize = int;
constexpr SocketType INVALID_PEER_SOCKET = INVALID_SOCKET;
inline bool InterruptedSocket() { return ::WSAGetLastError() == WSAEINTR; }
inline bool RetrySocket() { const int e = ::WSAGetLastError(); return e == WSAEINTR || e == WSAEWOULDBLOCK; }
inline bool PendingSocket() { return ::WSAGetLastError() == WSAEWOULDBLOCK; }
inline int PollSocket(PollDescriptor* p, int timeout) { return ::WSAPoll(p, 1, timeout); }
inline std::runtime_error PeerError(const char* what) {
    return std::runtime_error(std::string(what) + ": Winsock error " + std::to_string(::WSAGetLastError()));
}
class SocketFD {
    SocketType socket_ = INVALID_SOCKET;
public:
    explicit SocketFD(SocketType s = INVALID_SOCKET) : socket_(s) {}
    ~SocketFD() { Reset(INVALID_SOCKET); }
    SocketFD(const SocketFD&) = delete;
    SocketFD& operator=(const SocketFD&) = delete;
    SocketType Get() const { return socket_; }
    void Reset(SocketType s) { if (socket_ != INVALID_SOCKET) ::closesocket(socket_); socket_ = s; }
};
inline SocketType PrepareSocket(SocketType s)
{
    if (s == INVALID_SOCKET) return s;
    u_long nonblocking = 1;
    if (!::SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0) ||
        ::ioctlsocket(s, FIONBIO, &nonblocking)) {
        const int error = ::WSAGetLastError();
        ::closesocket(s);
        ::WSASetLastError(error ? error : WSAEACCES);
        return INVALID_SOCKET;
    }
    return s;
}
inline SocketType NewSocket()
{
    static const bool initialized = [] {
        WSADATA data{};
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!initialized) throw std::runtime_error("Winsock startup failed");
    return PrepareSocket(::WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
        WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT));
}
inline SocketType AcceptSocket(SocketType s, sockaddr* address, AddressSize* size)
{ return PrepareSocket(::accept(s, address, size)); }
inline int SendSocket(SocketType s, const char* data, size_t n)
{ return ::send(s, data, static_cast<int>(n), 0); }
inline int ReceiveSocket(SocketType s, char* data, size_t n)
{ return ::recv(s, data, static_cast<int>(n), 0); }
inline int FinishSocket(SocketType s) { return ::shutdown(s, SD_SEND); }
inline int CheckSocket(SocketType s, int* error, AddressSize* length)
{ return ::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(error), length); }
inline void SetSocketError(int error) { ::WSASetLastError(error); }
inline int ListenOption(SocketType s)
{
    int enabled = 1;
    return ::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
        reinterpret_cast<const char*>(&enabled), sizeof(enabled));
}
#else
using SocketType = int;
using PollDescriptor = pollfd;
using AddressSize = socklen_t;
constexpr SocketType INVALID_PEER_SOCKET = -1;
inline bool InterruptedSocket() { return errno == EINTR; }
inline bool RetrySocket() { return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK; }
inline bool PendingSocket() { return errno == EINPROGRESS; }
inline int PollSocket(PollDescriptor* p, int timeout) { return ::poll(p, 1, timeout); }
inline std::runtime_error PeerError(const char* what) { return L::SystemError(what); }
using SocketFD = L::FD;
inline SocketType NewSocket() { return AustrabytePosix::Socket(AF_INET, true); }
inline SocketType AcceptSocket(SocketType s, sockaddr* address, AddressSize* size)
{ return AustrabytePosix::Accept(s, address, size, true); }
inline auto SendSocket(SocketType s, const char* data, size_t n)
{ return AustrabytePosix::Send(s, data, n); }
inline auto ReceiveSocket(SocketType s, char* data, size_t n)
{ return ::recv(s, data, n, 0); }
inline int FinishSocket(SocketType s) { return ::shutdown(s, SHUT_WR); }
inline int CheckSocket(SocketType s, int* error, AddressSize* length)
{ return ::getsockopt(s, SOL_SOCKET, SO_ERROR, error, length); }
inline void SetSocketError(int error) { errno = error; }
inline int ListenOption(SocketType s)
{
    int reuse = 1;
    return ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
}
#endif

// One absolute deadline across each connection, not a renewable timeout
// per byte. All sockets are nonblocking, including connect and accept.
inline void Wait(SocketType fd, short events, Clock::time_point deadline)
{
    for (;;) {
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero())
            throw std::runtime_error("Development peer deadline exceeded");
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
        PollDescriptor ready{fd, events, 0};
        const int result = PollSocket(&ready, static_cast<int>(milliseconds + 1));
        if (result < 0 && InterruptedSocket()) continue;
        if (result < 0) throw PeerError("poll development peer");
        if (!result) continue;
        if (ready.revents & POLLNVAL)
            throw std::runtime_error("Development peer socket invalid");
        return; // The subsequent socket operation handles error/hangup/EOF.
    }
}

inline void Send(SocketType fd, const std::string& message, Clock::time_point deadline)
{
    size_t offset = 0;
    while (offset < message.size()) {
        Wait(fd, POLLOUT, deadline);
        const auto count = SendSocket(fd, message.data() + offset, message.size() - offset);
        if (count < 0 && (RetrySocket())) continue;
        if (count <= 0) throw PeerError("send development peer message");
        offset += static_cast<size_t>(count);
    }
    if (FinishSocket(fd) != 0) throw PeerError("finish development peer message");
}

// Exactly one newline-terminated message followed by write-side EOF.
// Reject trailing or oversized data before passing it to the decoder.
inline std::string Receive(SocketType fd, size_t maximum, Clock::time_point deadline)
{
    std::string message;
    char buffer[4096];
    for (;;) {
        Wait(fd, POLLIN, deadline);
        const auto count = ReceiveSocket(fd, buffer, sizeof(buffer));
        if (count < 0 && (RetrySocket())) continue;
        if (count < 0) throw PeerError("receive development peer message");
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
    SocketFD fd(NewSocket());
    if (fd.Get() == INVALID_PEER_SOCKET) throw PeerError("create development peer socket");
    const auto deadline = Clock::now() + std::chrono::seconds(IO_SECONDS);
    const auto address = Address(port);
    if (::connect(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        if (!PendingSocket()) throw PeerError("connect development peer");
        Wait(fd.Get(), POLLOUT, deadline);
        int error = 0;
        AddressSize size = sizeof(error);
        if (CheckSocket(fd.Get(), &error, &size) != 0)
            throw PeerError("check development peer connection");
        if (error) {
            SetSocketError(error);
            throw PeerError("connect development peer");
        }
    }
    Send(fd.Get(), request, deadline);
    return Receive(fd.Get(), maxResponse, deadline);
}

// Serve immutable serialized snapshots on a separate thread. This thread
// never reads node databases, validates blocks, or runs CLI commands.
class Server {
    SocketFD fd;
    std::mutex mutex;
    std::shared_ptr<const Snapshot> snapshot;
    std::atomic<bool> done{false};
    std::atomic<bool> healthy{true};
    std::thread worker;
    int port{-1};

    void Run()
    {
        while (!done.load()) {
            PollDescriptor ready{fd.Get(), POLLIN, 0};
            const int count = PollSocket(&ready, 100);
            if (count < 0 && InterruptedSocket()) continue;
            if (count < 0 || (count && !(ready.revents & POLLIN))) {
                healthy.store(false);
                return;
            }
            if (!count) continue;
            sockaddr_in peer{};
            AddressSize size = sizeof(peer);
            SocketFD client(AcceptSocket(fd.Get(), reinterpret_cast<sockaddr*>(&peer), &size));
            if (client.Get() == INVALID_PEER_SOCKET) {
                if (RetrySocket()) continue;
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
        fd.Reset(NewSocket());
        if (fd.Get() == INVALID_PEER_SOCKET) throw PeerError("create development peer listener");
        if (ListenOption(fd.Get()) != 0)
            throw PeerError("set development peer listener option");
        auto address = Address(listenPort);
        if (::bind(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
            ::listen(fd.Get(), 8) != 0)
            throw PeerError("bind development loopback peer listener");
        AddressSize size = sizeof(address);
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

// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_LOCAL_CONTROL_H
#define AUSTRABYTE_WINDOWS_LOCAL_CONTROL_H

// Native Windows candidate for the private development runtime. The same
// owner-only named pipe and checked NTFS root primitives are used here.
#include <winsock2.h>
#include "austrabyte_windows_private_file.h"
#include "fs.h"
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <stdexcept>
#include <string>

namespace AustrabyteLocal {
namespace W = AustrabyteWindows;
namespace F = AustrabyteWindowsFile;
constexpr char APPLICATION[] = "AustraByte Development";
constexpr char IDENTITY[] = "AustraByte isolated development v1\n";
constexpr char IDENTITY_FILE[] = "abyte-development.identity";
constexpr char LOCK_FILE[] = "abyte-development.lock";
constexpr size_t MAX_BLOCK_HEX = 65536;
constexpr size_t MAX_CHAIN_HEX = 1024 * 1024;
constexpr size_t MAX_REQUEST = MAX_BLOCK_HEX + 256;
constexpr size_t MAX_RESPONSE = MAX_CHAIN_HEX + 8192;

inline std::runtime_error SystemError(const char* operation)
{
    return std::runtime_error(std::string(operation) + ": Win32 error " +
        std::to_string(::GetLastError()));
}

inline std::wstring WindowsPath(const fs::path& path)
{
    auto name = path.wstring();
    std::replace(name.begin(), name.end(), L'/', L'\\');
    return name;
}

inline fs::path CheckRoot(const std::string& name)
{
    const fs::path root(name);
    F::CheckedDirectory directory(WindowsPath(root));
    if (!directory.Ready())
        throw std::runtime_error("Use an existing absolute canonical owner-only NTFS development datadir");
    return fs::path(F::DirectoryPath(directory.Get()).substr(4));
}

inline bool HasIdentity(const fs::path& root)
{
    F::CheckedDirectory directory(WindowsPath(root));
    const auto state = F::ReadIdentity(directory.Get());
    if (state == F::IdentityState::Invalid) throw std::runtime_error("Unrecognized development identity");
    return state == F::IdentityState::Valid;
}

inline void RequireEmptyForInit(const fs::path& root)
{
    F::CheckedDirectory directory(WindowsPath(root));
    if (!directory.Ready() || !F::EmptyExceptLock(directory.Get(), false))
        throw std::runtime_error("Initialisation requires a new empty development datadir");
}

inline void WriteIdentity(const fs::path& root)
{
    F::CheckedDirectory directory(WindowsPath(root));
    auto file = F::CreateTemporary(directory.Get(), L"abyte-temp-identity");
    if (!file) throw SystemError("create development identity temporary");
    constexpr DWORD length = static_cast<DWORD>(sizeof(IDENTITY) - 1);
    DWORD written = 0;
    if (!::WriteFile(file.Get(), IDENTITY, length, &written, nullptr) || written != length ||
        !F::PublishNew(directory.Get(), file.Get(), F::IDENTITY_FILE)) {
        F::Discard(file.Get());
        throw SystemError("publish development identity");
    }
}

class RootLock {
    F::CheckedDirectory directory_;
    W::Handle lock_;
public:
    explicit RootLock(const fs::path& root)
        : directory_(WindowsPath(root)), lock_(F::AcquireRootLock(directory_.Get()))
    {
        if (!lock_) throw std::runtime_error("Development datadir already in use or cannot be locked");
    }
};

// Derive a stable local endpoint from the checked NTFS file identity, not
// an arbitrary user-controlled pipe path or a case-sensitive spelling.
inline std::wstring PipeSuffix(const fs::path& root)
{
    F::CheckedDirectory directory(WindowsPath(root));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!directory.Ready() || !::GetFileInformationByHandle(directory.Get(), &info))
        throw SystemError("read development directory identity");
    wchar_t text[25]{};
    const auto written = std::swprintf(text, 25, L"%08lx%08lx%08lx",
        static_cast<unsigned long>(info.dwVolumeSerialNumber),
        static_cast<unsigned long>(info.nFileIndexHigh),
        static_cast<unsigned long>(info.nFileIndexLow));
    if (written != 24) throw std::runtime_error("Invalid development endpoint identity");
    return text;
}

inline DWORD Remaining(ULONGLONG until)
{
    const auto now = ::GetTickCount64();
    return now >= until ? 0 : static_cast<DWORD>(std::min<ULONGLONG>(until - now, 0xfffffffeULL));
}

// Cancel and reap every timed-out overlapped operation before its event or
// buffer goes out of scope. Never fall back to unbounded synchronous I/O.
inline bool Complete(HANDLE pipe, OVERLAPPED& operation, ULONGLONG until, DWORD& count)
{
    if (::WaitForSingleObject(operation.hEvent, Remaining(until)) == WAIT_OBJECT_0)
        return ::GetOverlappedResult(pipe, &operation, &count, FALSE) != FALSE;
    ::CancelIoEx(pipe, &operation);
    ::GetOverlappedResult(pipe, &operation, &count, TRUE);
    return false;
}

inline bool Transfer(HANDLE pipe, void* bytes, DWORD length, bool write,
    ULONGLONG until, DWORD& count)
{
    if (Remaining(until) == 0) return false;
    W::Handle event(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event) return false;
    OVERLAPPED operation{};
    operation.hEvent = event.Get();
    const BOOL result = write ? ::WriteFile(pipe, bytes, length, &count, &operation) :
        ::ReadFile(pipe, bytes, length, &count, &operation);
    if (result) return true;
    if (::GetLastError() != ERROR_IO_PENDING) return false;
    return Complete(pipe, operation, until, count);
}

inline bool Byte(HANDLE pipe, char& byte, bool write, ULONGLONG until)
{
    DWORD count = 0;
    return Transfer(pipe, &byte, 1, write, until, count) && count == 1;
}

struct Connection {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    ULONGLONG until = 0;
    bool server = false;
};

class FD {
    Connection value_;
public:
    FD() = default;
    FD(HANDLE pipe, ULONGLONG until, bool server)
    {
        value_.pipe = pipe;
        value_.until = until;
        value_.server = server;
    }
    FD(FD&& other) noexcept : value_(other.value_) { other.value_.pipe = INVALID_HANDLE_VALUE; }
    FD(const FD&) = delete;
    FD& operator=(const FD&) = delete;
    ~FD() { Reset(INVALID_HANDLE_VALUE, 0); }
    void Reset(HANDLE pipe, ULONGLONG until)
    {
        if (*this) {
            if (value_.server) ::DisconnectNamedPipe(value_.pipe);
            else ::CloseHandle(value_.pipe);
        }
        value_.pipe = pipe;
        value_.until = until;
        value_.server = false;
    }
    explicit operator bool() const { return value_.pipe && value_.pipe != INVALID_HANDLE_VALUE; }
    Connection& Get() { return value_; }
};

class Listener {
    W::Handle pipe_;
public:
    explicit Listener(const fs::path& root) : pipe_(W::CreatePrivate(PipeSuffix(root), true))
    {
        if (!pipe_) throw SystemError("create authenticated development control pipe");
    }
    FD Accept(DWORD milliseconds)
    {
        W::Handle event(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event) throw SystemError("create development accept event");
        OVERLAPPED operation{};
        operation.hEvent = event.Get();
        if (!::ConnectNamedPipe(pipe_.Get(), &operation)) {
            const DWORD error = ::GetLastError();
            if (error != ERROR_PIPE_CONNECTED) {
                if (error != ERROR_IO_PENDING) {
                    ::DisconnectNamedPipe(pipe_.Get());
                    return FD();
                }
                DWORD count = 0;
                if (!Complete(pipe_.Get(), operation, ::GetTickCount64() + milliseconds, count)) {
                    ::DisconnectNamedPipe(pipe_.Get());
                    return FD();
                }
            }
        }
        FD connection(pipe_.Get(), ::GetTickCount64() + 3000, true);
        char hello = 0;
        if (!Byte(pipe_.Get(), hello, false, connection.Get().until) || hello != 'A' ||
            !W::AuthenticateOwner(pipe_.Get())) return FD();
        char ack = 'K';
        if (!Byte(pipe_.Get(), ack, true, connection.Get().until)) return FD();
        return connection;
    }
};

inline void ConnectControl(const fs::path& root, FD& fd, int seconds = 3)
{
    if (!HasIdentity(root)) throw std::runtime_error("Not an AustraByte development datadir");
    const auto suffix = PipeSuffix(root);
    const auto path = W::Endpoint(suffix);
    const auto until = ::GetTickCount64() + static_cast<ULONGLONG>(seconds) * 1000;
    for (;;) {
        auto pipe = W::OpenOwnerPipe(suffix, true);
        if (pipe) {
            HANDLE duplicate = INVALID_HANDLE_VALUE;
            if (!::DuplicateHandle(::GetCurrentProcess(), pipe.Get(), ::GetCurrentProcess(),
                &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) throw SystemError("duplicate control handle");
            fd.Reset(duplicate, until);
            char hello = 'A', ack = 0;
            if (!Byte(duplicate, hello, true, until) || !Byte(duplicate, ack, false, until) || ack != 'K')
                throw std::runtime_error("Development control authentication failed");
            return;
        }
        if (::GetLastError() != ERROR_PIPE_BUSY || !Remaining(until) ||
            !::WaitNamedPipeW(path.c_str(), Remaining(until)))
            throw std::runtime_error("Development control pipe unavailable or not owned by this user");
    }
}

inline void SendAll(Connection& connection, const std::string& message)
{
    size_t sent = 0;
    while (sent < message.size()) {
        DWORD count = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(4096, message.size() - sent));
        if (!Transfer(connection.pipe, const_cast<char*>(message.data() + sent), chunk,
            true, connection.until, count) || count == 0)
            throw SystemError("send development control message");
        sent += count;
    }
    // Acknowledge receipt before disconnecting the single server instance;
    // FlushFileBuffers on a pipe could otherwise wait indefinitely.
    if (connection.server) {
        char ack = 0;
        if (!Byte(connection.pipe, ack, false, connection.until) || ack != 'R')
            throw std::runtime_error("Development control response not acknowledged");
    }
}

inline std::string ReadLine(Connection& connection, size_t maximum)
{
    std::string line;
    char buffer[256];
    while (line.size() <= maximum) {
        DWORD count = 0;
        if (!Transfer(connection.pipe, buffer, sizeof(buffer), false, connection.until, count) || !count)
            throw std::runtime_error("Incomplete development control message");
        line.append(buffer, count);
        const auto end = line.find('\n');
        if (end != std::string::npos) {
            DWORD pending = 0;
            if (end > maximum || end + 1 != line.size() ||
                line.find('\0') != std::string::npos ||
                !::PeekNamedPipe(connection.pipe, nullptr, 0, nullptr, &pending, nullptr) || pending)
                throw std::runtime_error("Invalid development control message framing");
            if (!connection.server) {
                char ack = 'R';
                if (!Byte(connection.pipe, ack, true, connection.until))
                    throw SystemError("acknowledge development control response");
            }
            return line.substr(0, end);
        }
    }
    throw std::runtime_error("Development control message exceeds limit");
}
}
#endif

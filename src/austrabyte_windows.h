// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_H
#define AUSTRABYTE_WINDOWS_H

#ifndef _WIN32
#error Windows private transport requires Windows
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

// Standalone development transport primitives. Not connected to the wallet,
// daemon, public networking, or any command parser. Synchronous operations
// are for the native conformance test; bounded I/O is required for integration.
namespace AustrabyteWindows {
class Handle {
    HANDLE value_;
public:
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE) noexcept : value_(value) {}
    ~Handle() { if (*this) ::CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(other.value_) { other.value_ = INVALID_HANDLE_VALUE; }
    Handle& operator=(Handle&&) = delete;
    explicit operator bool() const noexcept { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE Get() const noexcept { return value_; }
};

struct LocalDeleter {
    void operator()(void* p) const noexcept { if (p) ::LocalFree(static_cast<HLOCAL>(p)); }
};
using LocalMemory = std::unique_ptr<void, LocalDeleter>;
using Sid = std::vector<unsigned char>;

inline Sid TokenSid(HANDLE token)
{
    DWORD length = 0;
    if (::GetTokenInformation(token, TokenUser, nullptr, 0, &length) ||
        ::GetLastError() != ERROR_INSUFFICIENT_BUFFER || length == 0) return {};
    std::vector<unsigned char> buffer(length);
    if (!::GetTokenInformation(token, TokenUser, buffer.data(), length, &length)) return {};
    const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
    if (!::IsValidSid(user->User.Sid)) return {};
    const DWORD size = ::GetLengthSid(user->User.Sid);
    Sid sid(size);
    if (size == 0 || !::CopySid(size, sid.data(), user->User.Sid)) return {};
    return sid;
}

inline Sid ProcessSid()
{
    HANDLE raw = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    Handle token(raw);
    return TokenSid(token.Get());
}

inline bool Matches(PSID value, const Sid& expected)
{
    // All expected SIDs are obtained from Windows or constructed in the test.
    return value && !expected.empty() && ::IsValidSid(value) &&
        ::IsValidSid(const_cast<unsigned char*>(expected.data())) &&
        ::EqualSid(value, const_cast<unsigned char*>(expected.data())) != FALSE;
}

inline std::wstring Endpoint(const std::wstring& suffix)
{
    // Accept only a local, application-specific name. Never accept UNC hosts,
    // arbitrary pipe paths, or data-directory strings as a pipe endpoint.
    if (suffix.empty() || suffix.size() > 80 ||
        suffix.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::wstring::npos)
        return {};
    return L"\\\\.\\pipe\\AustraByte-private-" + suffix;
}

inline bool OwnerOnly(HANDLE pipe, const Sid& expected)
{
    if (expected.empty() || !pipe || pipe == INVALID_HANDLE_VALUE ||
        ::GetFileType(pipe) != FILE_TYPE_PIPE) return false;
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD error = ::GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &descriptor);
    LocalMemory storage(descriptor);
    if (error != ERROR_SUCCESS || !descriptor || !Matches(owner, expected) ||
        !acl || !::IsValidAcl(acl)) return false;
    ACL_SIZE_INFORMATION size{};
    if (!::GetAclInformation(acl, &size, static_cast<DWORD>(sizeof(size)), AclSizeInformation) ||
        size.AceCount != 1) return false;
    void* raw = nullptr;
    if (!::GetAce(acl, 0, &raw) || !raw) return false;
    const auto* ace = static_cast<const ACCESS_ALLOWED_ACE*>(raw);
    return ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
        ace->Header.AceSize >= sizeof(ACCESS_ALLOWED_ACE) &&
        ace->Header.AceFlags == 0 &&
        Matches(const_cast<DWORD*>(&ace->SidStart), expected);
}

inline bool NonInheritable(HANDLE pipe)
{
    DWORD flags = 0;
    return ::GetHandleInformation(pipe, &flags) != FALSE && (flags & HANDLE_FLAG_INHERIT) == 0;
}

inline Handle CreatePrivate(const std::wstring& suffix, bool overlapped = false)
{
    const auto path = Endpoint(suffix);
    const auto owner = ProcessSid();
    if (path.empty() || owner.empty()) return Handle();
    LPWSTR text = nullptr;
    if (!::ConvertSidToStringSidW(const_cast<unsigned char*>(owner.data()), &text)) return Handle();
    LocalMemory sidText(text);
    // Explicit owner and protected one-user DACL, rather than the default
    // named-pipe DACL that grants access to additional principals.
    const std::wstring sddl = std::wstring(L"O:") + text + L"D:P(A;;GA;;;" + text + L")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),
        SDDL_REVISION_1, &descriptor, nullptr)) return Handle();
    LocalMemory security(descriptor);
    SECURITY_ATTRIBUTES attributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)), descriptor, FALSE};
    Handle pipe(::CreateNamedPipeW(path.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | (overlapped ? FILE_FLAG_OVERLAPPED : 0),
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, &attributes));
    if (!pipe || !NonInheritable(pipe.Get()) || !OwnerOnly(pipe.Get(), owner)) return Handle();
    return pipe;
}

inline Handle OpenOwnerPipe(const std::wstring& suffix, bool overlapped = false)
{
    const auto path = Endpoint(suffix);
    const auto owner = ProcessSid();
    if (path.empty() || owner.empty()) return Handle();
    // Identification only: a server cannot use this handle to impersonate
    // the client for filesystem or other privileged operations.
    Handle pipe(::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL,
        0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION |
            (overlapped ? FILE_FLAG_OVERLAPPED : 0), nullptr));
    if (!pipe || !NonInheritable(pipe.Get()) || !OwnerOnly(pipe.Get(), owner)) return Handle();
    return pipe;
}

inline bool ReadByte(HANDLE pipe, char& value)
{
    DWORD count = 0;
    return ::ReadFile(pipe, &value, 1, &count, nullptr) != FALSE && count == 1;
}

inline bool WriteByte(HANDLE pipe, char value)
{
    DWORD count = 0;
    return ::WriteFile(pipe, &value, 1, &count, nullptr) != FALSE && count == 1;
}

inline bool AuthenticateOwner(HANDLE pipe)
{
    const auto owner = ProcessSid();
    if (owner.empty() || !::ImpersonateNamedPipeClient(pipe)) return false;
    HANDLE raw = nullptr;
    const BOOL opened = ::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &raw);
    // Revert even when opening the token failed; never continue under an
    // unidentified client's context. No allocations while impersonating.
    if (!::RevertToSelf()) std::abort();
    Handle client(raw);
    if (!opened || !client) return false;
    const auto sid = TokenSid(client.Get());
    if (sid.empty() || !Matches(const_cast<unsigned char*>(sid.data()), owner)) return false;

    return true;
}

// Read the non-secret handshake before inspecting the client's kernel token.
// No command, wallet data or passphrase may be read or executed here.
inline bool AcceptOwner(HANDLE pipe)
{
    const auto owner = ProcessSid();
    if (!OwnerOnly(pipe, owner) || !NonInheritable(pipe)) return false;
    if (!::ConnectNamedPipe(pipe, nullptr) && ::GetLastError() != ERROR_PIPE_CONNECTED) return false;
    char hello = 0;
    if (!ReadByte(pipe, hello) || hello != 'A') return false;
    return AuthenticateOwner(pipe) && WriteByte(pipe, 'K');
}


inline Handle ConnectOwner(const std::wstring& suffix)
{
    auto pipe = OpenOwnerPipe(suffix);
    char ack = 0;
    if (!pipe || !WriteByte(pipe.Get(), 'A') || !ReadByte(pipe.Get(), ack) || ack != 'K')
        return Handle();
    return pipe;
}
}
#endif

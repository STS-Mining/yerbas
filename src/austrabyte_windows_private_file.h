// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_PRIVATE_FILE_H
#define AUSTRABYTE_WINDOWS_PRIVATE_FILE_H

#include "austrabyte_windows.h"
#include <cstddef>
#include <cstring>
#include <utility>
#include <initializer_list>

// Isolated Windows file primitives, not a production wallet implementation.
// Callers must retain a validated, non-delete-sharing private directory
// handle. Checked development-root and identity primitives are also below.
// Authenticated record replacement, crash recovery and process protection
// remain separate gates.
// Do not handle wallet secrets until those gates are implemented.
namespace AustrabyteWindowsFile {
namespace W = AustrabyteWindows;
constexpr wchar_t LOCK_FILE[] = L"abyte-development.lock";

inline W::LocalMemory PrivateDescriptor()
{
    const auto owner = W::ProcessSid();
    if (owner.empty()) return W::LocalMemory();
    LPWSTR text = nullptr;
    if (!::ConvertSidToStringSidW(const_cast<unsigned char*>(owner.data()), &text))
        return W::LocalMemory();
    W::LocalMemory sid(text);
    const auto sddl = std::wstring(L"O:") + text + L"D:P(A;;FA;;;" + text + L")";
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &raw, nullptr)) return W::LocalMemory();
    return W::LocalMemory(raw);
}

inline bool OwnerOnly(HANDLE handle)
{
    const auto expected = W::ProcessSid();
    if (expected.empty() || !handle || handle == INVALID_HANDLE_VALUE ||
        ::GetFileType(handle) != FILE_TYPE_DISK || !W::NonInheritable(handle))
        return false;
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    const DWORD result = ::GetSecurityInfo(handle, SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        &owner, nullptr, &acl, nullptr, &raw);
    W::LocalMemory descriptor(raw);
    if (result != ERROR_SUCCESS || !descriptor || !W::Matches(owner, expected) ||
        !acl || !::IsValidAcl(acl)) return false;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (!::GetSecurityDescriptorControl(raw, &control, &revision) ||
        !(control & SE_DACL_PROTECTED)) return false;
    ACL_SIZE_INFORMATION size{};
    if (!::GetAclInformation(acl, &size, static_cast<DWORD>(sizeof(size)), AclSizeInformation) ||
        size.AceCount != 1) return false;
    void* rawAce = nullptr;
    if (!::GetAce(acl, 0, &rawAce) || !rawAce) return false;
    const auto* ace = static_cast<const ACCESS_ALLOWED_ACE*>(rawAce);
    return ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
        ace->Header.AceSize >= sizeof(ACCESS_ALLOWED_ACE) &&
        ace->Header.AceFlags == 0 && ace->Mask == FILE_ALL_ACCESS &&
        W::Matches(const_cast<DWORD*>(&ace->SidStart), expected);
}

inline bool SafeObject(HANDLE handle, bool directory)
{
    BY_HANDLE_FILE_INFORMATION info{};
    return OwnerOnly(handle) && ::GetFileInformationByHandle(handle, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == directory &&
        (directory || info.nNumberOfLinks == 1);
}

inline std::wstring FinalPath(HANDLE handle)
{
    std::vector<wchar_t> buffer(32768);
    const DWORD length = ::GetFinalPathNameByHandleW(handle, buffer.data(),
        static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0 || length >= buffer.size()) return {};
    return std::wstring(buffer.data(), length);
}

inline bool SamePath(const std::wstring& a, const std::wstring& b)
{
    return !a.empty() && !b.empty() &&
        ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

inline std::wstring DirectoryPath(HANDLE directory)
{
    if (!SafeObject(directory, true)) return {};
    const auto path = FinalPath(directory);
    // Only local fixed-drive NTFS, never UNC, device, or remote paths.
    if (path.size() < 7 || path.compare(0, 4, L"\\\\?\\") != 0 ||
        path[5] != L':' || path[6] != L'\\' ||
        ::GetDriveTypeW(path.substr(4, 3).c_str()) != DRIVE_FIXED) return {};
    wchar_t filesystem[32]{};
    if (!::GetVolumeInformationByHandleW(directory, nullptr, 0, nullptr, nullptr,
        nullptr, filesystem, static_cast<DWORD>(sizeof(filesystem) / sizeof(wchar_t))) ||
        !SamePath(filesystem, L"NTFS")) return {};
    return path;
}

// Restricted development basenames, not an arbitrary backup-path parser.
// No separators, alternate data streams, device names or trailing dots.
inline bool ValidName(const std::wstring& name)
{
    return name.size() > 6 && name.size() <= 80 &&
        name.compare(0, 6, L"abyte-") == 0 &&
        name.back() != L'.' && name.find(L"..") == std::wstring::npos &&
        name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-_.") == std::wstring::npos;
}
inline bool TempName(const std::wstring& name)
{
    return ValidName(name) && name.size() > 11 && name.compare(0, 11, L"abyte-temp-") == 0;
}

inline std::wstring ChildPath(HANDLE directory, const std::wstring& name)
{
    if (!ValidName(name)) return {};
    const auto parent = DirectoryPath(directory);
    if (parent.empty()) return {};
    return parent + L"\\" + name;
}

// A persistent, empty, owner-only lock file. The exclusive, non-inheritable
// open handle is the lock; the filename is never deleted by acquisition or
// release. A prior process exiting leaves no held lock. No truncation,
// stale-file deletion, alternate name, sharing fallback or waiting.
inline W::Handle AcquireRootLock(HANDLE directory)
{
    const auto path = ChildPath(directory, LOCK_FILE);
    auto descriptor = PrivateDescriptor();
    if (path.empty() || !descriptor) return W::Handle();
    SECURITY_ATTRIBUTES attributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)),
        descriptor.get(), FALSE};
    constexpr DWORD access = GENERIC_READ | GENERIC_WRITE | READ_CONTROL;
    constexpr DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT;
    HANDLE raw = ::CreateFileW(path.c_str(), access, 0, &attributes, CREATE_NEW, flags, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        const DWORD error = ::GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return W::Handle();
        raw = ::CreateFileW(path.c_str(), access, 0, nullptr, OPEN_EXISTING, flags, nullptr);
    }
    W::Handle lock(raw);
    LARGE_INTEGER size{};
    if (!lock || !SafeObject(lock.Get(), false) || !SamePath(FinalPath(lock.Get()), path) ||
        !::GetFileSizeEx(lock.Get(), &size) || size.QuadPart != 0)
        return W::Handle();
    return lock;
}

inline bool Discard(HANDLE temporary)
{
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    return ::SetFileInformationByHandle(temporary, FileDispositionInfo,
        &disposition, static_cast<DWORD>(sizeof(disposition))) != FALSE;
}

// Use CREATE_NEW with the protected DACL at creation time, rather than
// creating a world-accessible file and tightening its ACL afterwards.
inline W::Handle CreateTemporary(HANDLE directory, const std::wstring& name)
{
    if (!TempName(name)) return W::Handle();
    const auto path = ChildPath(directory, name);
    auto descriptor = PrivateDescriptor();
    if (path.empty() || !descriptor) return W::Handle();
    SECURITY_ATTRIBUTES attributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)),
        descriptor.get(), FALSE};
    W::Handle file(::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE | READ_CONTROL,
        0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) return W::Handle();
    if (!SafeObject(file.Get(), false) || !SamePath(FinalPath(file.Get()), path)) {
        // Cleanup is by the newly created handle, never by an untrusted path.
        Discard(file.Get());
        return W::Handle();
    }
    return file;
}

inline W::Handle OpenPrivate(HANDLE directory, const std::wstring& name)
{
    if (name == LOCK_FILE) return W::Handle();
    const auto path = ChildPath(directory, name);
    if (path.empty()) return W::Handle();
    W::Handle file(::CreateFileW(path.c_str(), GENERIC_READ | READ_CONTROL,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file || !SafeObject(file.Get(), false) || !SamePath(FinalPath(file.Get()), path))
        return W::Handle();
    return file;
}

// Flush the contents, then rename the held file handle within the checked
// directory. ReplaceIfExists is deliberately false. No check-then-rename,
// copy fallback or delete of the destination is allowed. A successful
// rename does not itself prove directory-entry durability after power loss.
inline bool PublishNew(HANDLE directory, HANDLE temporary, const std::wstring& destination)
{
    if (!ValidName(destination) || TempName(destination) || destination == LOCK_FILE ||
        !SafeObject(temporary, false))
        return false;
    const auto parent = DirectoryPath(directory);
    if (parent.empty()) return false;
    const auto prefix = parent + L"\\";
    const auto source = FinalPath(temporary);
    if (source.size() <= prefix.size() ||
        !SamePath(source.substr(0, prefix.size()), prefix) ||
        !TempName(source.substr(prefix.size()))) return false;
    if (!::FlushFileBuffers(temporary)) return false;
    const auto target = prefix + destination;
    const auto bytes = target.size() * sizeof(wchar_t);
    std::vector<unsigned char> buffer(sizeof(FILE_RENAME_INFO) + bytes + sizeof(wchar_t), 0);
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    rename->ReplaceIfExists = FALSE;
    rename->RootDirectory = nullptr;
    rename->FileNameLength = static_cast<DWORD>(bytes);
    std::memcpy(rename->FileName, target.data(), bytes);
    return ::SetFileInformationByHandle(temporary, FileRenameInfo,
        rename, static_cast<DWORD>(buffer.size())) != FALSE;
}

// Require ordinary absolute DOS paths, without aliases, relative segments,
// alternate streams, UNC/device namespaces, or ambiguous trailing characters.
// Internal opens use the explicit extended-length local path.
inline bool ValidDirectoryComponent(const std::wstring& part)
{
    if (part.empty() || part.size() > 255 || part.back() == L'.' ||
        part.back() == L' ' || part.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos)
        return false;
    for (const auto c : part)
        if (c < 32 || c == 127) return false;
    const auto stem = part.substr(0, part.find(L'.'));
    for (const wchar_t* reserved : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"})
        if (SamePath(stem, reserved)) return false;
    if (stem.size() == 4 &&
        (SamePath(stem.substr(0, 3), L"COM") || SamePath(stem.substr(0, 3), L"LPT"))) {
        const auto digit = stem[3];
        if ((digit >= L'1' && digit <= L'9') || digit == 0x00b9 ||
            digit == 0x00b2 || digit == 0x00b3) return false;
    }
    return true;
}

inline bool DirectoryMatches(HANDLE directory, const std::wstring& path)
{
    BY_HANDLE_FILE_INFORMATION info{};
    return directory && directory != INVALID_HANDLE_VALUE &&
        W::NonInheritable(directory) && ::GetFileType(directory) == FILE_TYPE_DISK &&
        ::GetFileInformationByHandle(directory, &info) &&
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        SamePath(FinalPath(directory), path);
}

// Pin each existing directory component with a non-delete-sharing handle.
// Ancestors need not be private (e.g. C:\Users); the leaf must be owner-only
// on local fixed NTFS. Recheck the path and attributes before each operation.
// This is not a sandbox against a hostile owning account or administrator.
class CheckedDirectory {
    std::vector<W::Handle> handles_;
    std::vector<std::wstring> paths_;
public:
    explicit CheckedDirectory(const std::wstring& name)
    {
        if (name.size() < 4 || name.size() > 32000 ||
            !((name[0] >= L'A' && name[0] <= L'Z') ||
              (name[0] >= L'a' && name[0] <= L'z')) ||
            name[1] != L':' || name[2] != L'\\' ||
            ::GetDriveTypeW(name.substr(0, 3).c_str()) != DRIVE_FIXED) return;
        std::vector<std::wstring> names;
        std::wstring prefix = L"\\\\?\\" + name.substr(0, 3);
        names.push_back(prefix);
        size_t offset = 3;
        for (;;) {
            const size_t end = name.find(L'\\', offset);
            const auto part = name.substr(offset, end == std::wstring::npos ? end : end - offset);
            if (!ValidDirectoryComponent(part)) return;
            if (prefix.back() != L'\\') prefix += L'\\';
            prefix += part;
            names.push_back(prefix);
            if (end == std::wstring::npos) break;
            offset = end + 1;
        }
        std::vector<W::Handle> opened;
        for (size_t i = 0; i < names.size(); ++i) {
            const bool leaf = i + 1 == names.size();
            const DWORD access = FILE_READ_ATTRIBUTES |
                (leaf ? (FILE_LIST_DIRECTORY | FILE_TRAVERSE | READ_CONTROL) : 0);
            W::Handle handle(::CreateFileW(names[i].c_str(), access,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!handle || !DirectoryMatches(handle.Get(), names[i])) return;
            if (leaf && !SamePath(DirectoryPath(handle.Get()), names[i])) return;
            opened.push_back(std::move(handle));
        }
        handles_.swap(opened);
        paths_.swap(names);
    }
    CheckedDirectory(const CheckedDirectory&) = delete;
    CheckedDirectory& operator=(const CheckedDirectory&) = delete;
    bool Ready() const
    {
        if (handles_.empty() || handles_.size() != paths_.size()) return false;
        for (size_t i = 0; i < handles_.size(); ++i)
            if (!DirectoryMatches(handles_[i].Get(), paths_[i])) return false;
        return SamePath(DirectoryPath(handles_.back().Get()), paths_.back());
    }
    HANDLE Get() const { return Ready() ? handles_.back().Get() : INVALID_HANDLE_VALUE; }
};

constexpr wchar_t IDENTITY_FILE[] = L"abyte-development.identity";
constexpr char IDENTITY[] = "AustraByte isolated development v1\n";
enum class IdentityState { Missing, Valid, Invalid };

// Keep the identity test separate from the lock test. Missing is different
// from inaccessible, malformed, linked, or overlong. No legacy-chain fallback.
inline IdentityState ReadIdentity(HANDLE directory)
{
    const auto path = ChildPath(directory, IDENTITY_FILE);
    if (path.empty()) return IdentityState::Invalid;
    W::Handle file(::CreateFileW(path.c_str(), GENERIC_READ | READ_CONTROL,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file)
        return ::GetLastError() == ERROR_FILE_NOT_FOUND ? IdentityState::Missing : IdentityState::Invalid;
    if (!SafeObject(file.Get(), false) || !SamePath(FinalPath(file.Get()), path))
        return IdentityState::Invalid;
    LARGE_INTEGER size{};
    constexpr DWORD expected = static_cast<DWORD>(sizeof(IDENTITY) - 1);
    if (!::GetFileSizeEx(file.Get(), &size) || size.QuadPart != expected)
        return IdentityState::Invalid;
    char bytes[sizeof(IDENTITY)]{};
    DWORD count = 0;
    if (!::ReadFile(file.Get(), bytes, static_cast<DWORD>(sizeof(bytes)), &count, nullptr) ||
        count != expected || std::memcmp(bytes, IDENTITY, expected) != 0)
        return IdentityState::Invalid;
    return IdentityState::Valid;
}

struct FindGuard {
    HANDLE value;
    ~FindGuard() { if (value != INVALID_HANDLE_VALUE) ::FindClose(value); }
};

inline bool EmptyExceptLock(HANDLE directory, bool requireLock = true)
{
    const auto path = DirectoryPath(directory);
    if (path.empty()) return false;
    WIN32_FIND_DATAW data{};
    FindGuard search{::FindFirstFileW((path + L"\\*").c_str(), &data)};
    if (search.value == INVALID_HANDLE_VALUE)
        return !requireLock && ::GetLastError() == ERROR_FILE_NOT_FOUND;
    bool foundLock = false;
    do {
        const std::wstring name(data.cFileName);
        if (name == L"." || name == L"..") continue;
        if (name != LOCK_FILE || foundLock ||
            (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            return false;
        foundLock = true;
    } while (::FindNextFileW(search.value, &data));
    return (!requireLock || foundLock) && ::GetLastError() == ERROR_NO_MORE_FILES;
}

// The lock and checked ancestor handles live for the entire session.
// Explicit initialization is allowed only for a new directory containing
// its lock and nothing else. Interrupted initialization is not repaired or
// adopted automatically. The identity is a development marker, not proof
// of a chain or authorization to start public networking.
class DevelopmentRoot {
    CheckedDirectory directory_;
    W::Handle lock_;
public:
    explicit DevelopmentRoot(const std::wstring& name)
        : directory_(name), lock_(AcquireRootLock(directory_.Get())) {}
    DevelopmentRoot(const DevelopmentRoot&) = delete;
    DevelopmentRoot& operator=(const DevelopmentRoot&) = delete;
    bool Ready() const { return static_cast<bool>(lock_) && directory_.Ready(); }
    IdentityState Identity() const
    {
        return Ready() ? ReadIdentity(directory_.Get()) : IdentityState::Invalid;
    }
    bool Initialize()
    {
        if (!Ready() || Identity() != IdentityState::Missing ||
            !EmptyExceptLock(directory_.Get())) return false;
        bool published = false;
        {
            auto temporary = CreateTemporary(directory_.Get(), L"abyte-temp-identity");
            if (!temporary) return false;
            constexpr DWORD expected = static_cast<DWORD>(sizeof(IDENTITY) - 1);
            DWORD count = 0;
            if (::WriteFile(temporary.Get(), IDENTITY, expected, &count, nullptr) && count == expected &&
                Ready() && PublishNew(directory_.Get(), temporary.Get(), IDENTITY_FILE))
                published = true;
            if (!published) Discard(temporary.Get());
        }
        return published && Identity() == IdentityState::Valid;
    }
};
}
#endif

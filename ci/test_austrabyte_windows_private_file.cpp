// Distributed under the MIT software license, see COPYING.
#include "austrabyte_windows_private_file.h"
#include <bcrypt.h>
#include <iostream>
#include <stdexcept>

namespace F = AustrabyteWindowsFile;
namespace W = AustrabyteWindows;
static_assert(sizeof(void*) == 8, "Native Windows x64 file gate required");

void Require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(std::string(message) + " (Win32 error " +
        std::to_string(::GetLastError()) + ")");
}

std::wstring UniqueDirectory()
{
    wchar_t root[32768]{};
    const DWORD length = ::GetTempPathW(static_cast<DWORD>(sizeof(root) / sizeof(wchar_t)), root);
    Require(length != 0 && length < sizeof(root) / sizeof(wchar_t), "find test temp directory");
    unsigned char random[16]{};
    Require(::BCryptGenRandom(nullptr, random, static_cast<ULONG>(sizeof(random)),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0, "random test directory name");
    std::wstring path = std::wstring(root, length) + L"abyte-file-";
    const wchar_t hex[] = L"0123456789abcdef";
    for (const auto byte : random) {
        path += hex[byte >> 4];
        path += hex[byte & 15];
    }
    return path;
}

void Write(HANDLE handle, const char* text)
{
    DWORD written = 0;
    const DWORD length = static_cast<DWORD>(std::strlen(text));
    Require(::WriteFile(handle, text, length, &written, nullptr) != FALSE &&
        written == length, "write disposable record");
}

void VerifyRecord(HANDLE directory)
{
    auto file = F::OpenPrivate(directory, L"abyte-wallet.dat");
    Require(static_cast<bool>(file), "open published private record");
    char bytes[16]{};
    DWORD count = 0;
    Require(::ReadFile(file.Get(), bytes, static_cast<DWORD>(sizeof(bytes)), &count, nullptr) != FALSE &&
        count == 6 && std::memcmp(bytes, "record", 6) == 0, "published record changed");
}

W::Handle OpenDirectory(const std::wstring& path)
{
    return W::Handle(::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_TRAVERSE | READ_CONTROL,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
}

int LockChild(const std::wstring& path, bool expected)
{
    auto directory = OpenDirectory(path);
    if (!directory || !F::SamePath(F::DirectoryPath(directory.Get()), path)) return 10;
    auto lock = F::AcquireRootLock(directory.Get());
    if (static_cast<bool>(lock) != expected) return 11;
    return 0;
}

// Start an actual separate same-user process without inheriting the lock
// handle. The child must fail while the parent holds it and succeed once
// the parent releases it. Only the disposable fixture path is passed.
void CheckChildLock(const std::wstring& path, bool expected)
{
    std::vector<wchar_t> module(32768);
    const DWORD length = ::GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    Require(length != 0 && length < module.size(), "resolve file test executable");
    const std::wstring exe(module.data(), length);
    const auto command = L"\"" + exe + L"\" " +
        (expected ? L"--lock-available" : L"--lock-blocked") + L" \"" + path + L"\"";
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = static_cast<DWORD>(sizeof(startup));
    PROCESS_INFORMATION process{};
    Require(::CreateProcessW(exe.c_str(), mutableCommand.data(), nullptr, nullptr,
        FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE,
        "start separate lock fixture process");
    W::Handle child(process.hProcess), thread(process.hThread);
    if (::WaitForSingleObject(child.Get(), 10000) != WAIT_OBJECT_0) {
        ::TerminateProcess(child.Get(), 1);
        ::WaitForSingleObject(child.Get(), 5000);
        throw std::runtime_error("lock fixture process timed out");
    }
    DWORD status = 1;
    Require(::GetExitCodeProcess(child.Get(), &status) != FALSE, "read lock child exit");
    if (status != 0) throw std::runtime_error("lock fixture child failed: " + std::to_string(status));
}

void LockCases(HANDLE directory, const std::wstring& parent)
{
    const auto path = parent + L"\\" + F::LOCK_FILE;
    Require(!F::AcquireRootLock(INVALID_HANDLE_VALUE), "invalid directory accepted for lock");
    BY_HANDLE_FILE_INFORMATION first{};
    {
        auto lock = F::AcquireRootLock(directory);
        Require(static_cast<bool>(lock), "acquire private root lock");
        Require(::GetFileInformationByHandle(lock.Get(), &first) != FALSE,
            "read initial lock file identity");
        Require(!F::AcquireRootLock(directory), "duplicate same-process lock accepted");
        Require(!F::OpenPrivate(directory, F::LOCK_FILE), "lock accepted as wallet record");
        Require(::DeleteFileW(path.c_str()) == FALSE, "held lock could be deleted");
        CheckChildLock(parent, false);
    }
    Require(::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES,
        "release unexpectedly removed persistent lock file");
    CheckChildLock(parent, true);
    {
        auto lock = F::AcquireRootLock(directory);
        Require(static_cast<bool>(lock), "reacquire lock after child exit");
        BY_HANDLE_FILE_INFORMATION next{};
        Require(::GetFileInformationByHandle(lock.Get(), &next) != FALSE &&
            first.dwVolumeSerialNumber == next.dwVolumeSerialNumber &&
            first.nFileIndexHigh == next.nFileIndexHigh &&
            first.nFileIndexLow == next.nFileIndexLow, "lock file was replaced");
        auto temporary = F::CreateTemporary(directory, L"abyte-temp-lock-test");
        Require(static_cast<bool>(temporary), "create lock publication fixture");
        Require(!F::PublishNew(directory, temporary.Get(), F::LOCK_FILE),
            "publication accepted reserved lock name");
        Require(F::Discard(temporary.Get()), "discard lock publication fixture");
    }
    // Only tests clean up the persistent lock after all processes exit.
    Require(::DeleteFileW(path.c_str()) != FALSE, "clean disposable lock fixture");

    // Reject a nonempty pre-existing lock without truncating or deleting it.
    {
        auto temporary = F::CreateTemporary(directory, L"abyte-temp-nonempty");
        Require(static_cast<bool>(temporary), "create nonempty lock fixture");
        Write(temporary.Get(), "unchanged");
        Require(::FlushFileBuffers(temporary.Get()) != FALSE, "flush nonempty fixture");
        // Close before renaming through the native fixture operation below.
    }
    const auto original = parent + L"\\abyte-temp-nonempty";
    Require(::MoveFileExW(original.c_str(), path.c_str(), 0) != FALSE, "install nonempty lock fixture");
    Require(!F::AcquireRootLock(directory), "nonempty lock accepted");
    {
        W::Handle file(::CreateFileW(path.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        char bytes[16]{};
        DWORD read = 0;
        Require(static_cast<bool>(file) && F::SafeObject(file.Get(), false) &&
            ::ReadFile(file.Get(), bytes, static_cast<DWORD>(sizeof(bytes)), &read, nullptr) != FALSE &&
            read == 9 && std::memcmp(bytes, "unchanged", 9) == 0,
            "rejected lock was truncated or changed");
    }
    Require(::DeleteFileW(path.c_str()) != FALSE, "remove nonempty lock fixture");
    {
        auto lock = F::AcquireRootLock(directory);
        Require(static_cast<bool>(lock), "create lock for link fixture");
    }
    const auto alias = parent + L"\\abyte-lock-alias";
    Require(::CreateHardLinkW(alias.c_str(), path.c_str(), nullptr) != FALSE, "create hard-linked lock");
    Require(!F::AcquireRootLock(directory), "hard-linked lock accepted");
    Require(::DeleteFileW(path.c_str()) != FALSE, "remove original linked fixture name");
    BOOL linked = ::CreateSymbolicLinkW(path.c_str(), alias.c_str(),
        SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!linked && ::GetLastError() == ERROR_INVALID_PARAMETER)
        linked = ::CreateSymbolicLinkW(path.c_str(), alias.c_str(), 0);
    Require(linked != FALSE, "create symbolic-link lock fixture");
    Require(!F::AcquireRootLock(directory), "symbolic-link lock accepted");
    Require(::DeleteFileW(path.c_str()) != FALSE && ::DeleteFileW(alias.c_str()) != FALSE,
        "remove disposable lock links");
    std::cout << "AUSTRABYTE_WINDOWS_ROOT_LOCK=1\n";
}

// Fixture-only marker publication with the previously verified primitives.
void PutMarker(HANDLE directory, const char* contents)
{
    auto file = F::CreateTemporary(directory, L"abyte-temp-marker-fixture");
    Require(static_cast<bool>(file), "create marker fixture");
    Write(file.Get(), contents);
    Require(F::PublishNew(directory, file.Get(), F::IDENTITY_FILE), "publish marker fixture");
}

void IdentityCases(HANDLE directory, const std::wstring& parent, SECURITY_ATTRIBUTES& attributes)
{
    const auto path = parent + L"\\identity-root";
    const auto ordinary = path.substr(4);
    Require(::CreateDirectoryW(path.c_str(), &attributes) != FALSE, "create identity root");
    {
        F::CheckedDirectory relative(L"identity-root");
        F::CheckedDirectory prefixed(path);
        F::CheckedDirectory dot(parent.substr(4) + L"\\.\\identity-root");
        F::CheckedDirectory trailing(ordinary + L"\\");
        F::CheckedDirectory stream(ordinary + L":stream");
        F::CheckedDirectory missing(ordinary + L"\\missing");
        Require(!relative.Ready() && !prefixed.Ready() && !dot.Ready() &&
            !trailing.Ready() && !stream.Ready() && !missing.Ready(), "ambiguous directory accepted");
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready(), "open validated private development root");
        Require(root.Identity() == F::IdentityState::Missing, "new root already identified");
        F::DevelopmentRoot duplicate(ordinary);
        Require(!duplicate.Ready(), "second development session accepted");
        Require(root.Initialize() && root.Identity() == F::IdentityState::Valid,
            "explicit identity initialization failed");
        Require(!root.Initialize(), "existing development root reinitialized");
    }
    {
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready() && root.Identity() == F::IdentityState::Valid, "identity not persistent");
        Require(!root.Initialize(), "persistent marker overwritten");
    }
    const auto identity = path + L"\\" + F::IDENTITY_FILE;
    Require(::DeleteFileW(identity.c_str()) != FALSE, "remove disposable valid marker");
    {
        auto leaf = OpenDirectory(path);
        Require(static_cast<bool>(leaf), "open identity fixture directory");
        auto file = F::CreateTemporary(leaf.Get(), L"abyte-temp-unrelated");
        Require(static_cast<bool>(file), "create unrelated record fixture");
        Write(file.Get(), "unrelated");
        Require(F::PublishNew(leaf.Get(), file.Get(), L"abyte-unrelated.dat"), "publish unrelated fixture");
    }
    {
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready() && root.Identity() == F::IdentityState::Missing && !root.Initialize(),
            "nonempty unrelated directory initialized");
    }
    Require(::GetFileAttributesW(identity.c_str()) == INVALID_FILE_ATTRIBUTES &&
        ::GetLastError() == ERROR_FILE_NOT_FOUND, "nonempty init created marker");
    Require(::DeleteFileW((path + L"\\abyte-unrelated.dat").c_str()) != FALSE, "clean unrelated fixture");
    {
        auto leaf = OpenDirectory(path);
        Require(static_cast<bool>(leaf), "open wrong identity fixture directory");
        PutMarker(leaf.Get(), "Yerbas unrelated chain\n");
    }
    {
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready() && root.Identity() == F::IdentityState::Invalid && !root.Initialize(),
            "foreign marker adopted");
    }
    {
        auto leaf = OpenDirectory(path);
        auto marker = F::OpenPrivate(leaf.Get(), F::IDENTITY_FILE);
        char bytes[32]{};
        DWORD count = 0;
        Require(static_cast<bool>(marker) && ::ReadFile(marker.Get(), bytes,
            static_cast<DWORD>(sizeof(bytes)), &count, nullptr) != FALSE &&
            count == 23 && std::memcmp(bytes, "Yerbas unrelated chain\n", 23) == 0,
            "foreign marker modified");
    }
    Require(::DeleteFileW(identity.c_str()) != FALSE, "remove foreign marker");
    {
        auto leaf = OpenDirectory(path);
        PutMarker(leaf.Get(), F::IDENTITY);
    }
    const auto alias = path + L"\\abyte-marker-alias";
    Require(::CreateHardLinkW(alias.c_str(), identity.c_str(), nullptr) != FALSE,
        "create hard-linked identity fixture");
    {
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready() && root.Identity() == F::IdentityState::Invalid && !root.Initialize(),
            "hard-linked identity accepted");
    }
    Require(::DeleteFileW(identity.c_str()) != FALSE, "remove hard-linked marker");
    BOOL linked = ::CreateSymbolicLinkW(identity.c_str(), alias.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!linked && ::GetLastError() == ERROR_INVALID_PARAMETER)
        linked = ::CreateSymbolicLinkW(identity.c_str(), alias.c_str(), 0);
    Require(linked != FALSE, "create symbolic-link identity fixture");
    {
        F::DevelopmentRoot root(ordinary);
        Require(root.Ready() && root.Identity() == F::IdentityState::Invalid && !root.Initialize(),
            "symbolic-link identity accepted");
    }
    Require(::DeleteFileW(identity.c_str()) != FALSE && ::DeleteFileW(alias.c_str()) != FALSE,
        "clean identity link fixtures");

    // Reject a reparse point in either the root or its ancestors.
    const auto nested = path + L"\\nested";
    Require(::CreateDirectoryW(nested.c_str(), &attributes) != FALSE, "create nested directory fixture");
    const auto redirect = parent + L"\\identity-redirect";
    linked = ::CreateSymbolicLinkW(redirect.c_str(), path.c_str(),
        SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!linked && ::GetLastError() == ERROR_INVALID_PARAMETER)
        linked = ::CreateSymbolicLinkW(redirect.c_str(), path.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY);
    Require(linked != FALSE, "create redirected directory fixture");
    {
        F::CheckedDirectory valid(nested.substr(4));
        F::CheckedDirectory leafLink(redirect.substr(4));
        F::CheckedDirectory ancestorLink(redirect.substr(4) + L"\\nested");
        Require(valid.Ready() && !leafLink.Ready() && !ancestorLink.Ready(),
            "directory reparse check failed");
    }
    Require(::RemoveDirectoryW(redirect.c_str()) != FALSE, "remove directory link fixture");
    Require(::RemoveDirectoryW(nested.c_str()) != FALSE, "remove nested directory fixture");
    Require(::DeleteFileW((path + L"\\" + F::LOCK_FILE).c_str()) != FALSE, "remove identity lock fixture");
    Require(::RemoveDirectoryW(path.c_str()) != FALSE, "remove identity fixture root");

    // A leaf created with an explicitly broad DACL cannot become a root.
    const auto broad = parent + L"\\identity-broad";
    const auto owner = W::ProcessSid();
    LPWSTR ownerText = nullptr;
    Require(!owner.empty() && ::ConvertSidToStringSidW(const_cast<unsigned char*>(owner.data()),
        &ownerText) != FALSE, "resolve root ACL fixture owner");
    W::LocalMemory ownerStorage(ownerText);
    const auto sddl = std::wstring(L"O:") + ownerText + L"D:P(A;;FA;;;" + ownerText + L")(A;;FR;;;WD)";
    PSECURITY_DESCRIPTOR raw = nullptr;
    Require(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
        &raw, nullptr) != FALSE, "create broad root security descriptor");
    W::LocalMemory broadDescriptor(raw);
    SECURITY_ATTRIBUTES broadAttributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)), raw, FALSE};
    Require(::CreateDirectoryW(broad.c_str(), &broadAttributes) != FALSE, "create broad root fixture");
    {
        F::CheckedDirectory rejected(broad.substr(4));
        Require(!rejected.Ready(), "broad root accepted");
    }
    Require(::RemoveDirectoryW(broad.c_str()) != FALSE, "remove broad root fixture");
    Require(F::SamePath(F::DirectoryPath(directory), parent), "parent directory changed");
    std::cout << "AUSTRABYTE_WINDOWS_DEVELOPMENT_ROOT=1\n";
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 3 && std::wstring(argv[1]) == L"--lock-available") return LockChild(argv[2], true);
    if (argc == 3 && std::wstring(argv[1]) == L"--lock-blocked") return LockChild(argv[2], false);
    if (argc != 1) return 1;
    std::wstring directoryPath;
    try {
        auto descriptor = F::PrivateDescriptor();
        Require(static_cast<bool>(descriptor), "create owner-only security descriptor");
        SECURITY_ATTRIBUTES attributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)),
            descriptor.get(), FALSE};
        directoryPath = UniqueDirectory();
        Require(::CreateDirectoryW(directoryPath.c_str(), &attributes) != FALSE, "create test directory");
        {
            W::Handle directory(::CreateFileW(directoryPath.c_str(),
                FILE_READ_ATTRIBUTES | FILE_TRAVERSE | READ_CONTROL,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            Require(static_cast<bool>(directory), "open private directory");
            const auto parent = F::DirectoryPath(directory.Get());
            Require(!parent.empty(), "private NTFS directory validation");
            LockCases(directory.Get(), parent);
            IdentityCases(directory.Get(), parent, attributes);
            Require(!F::CreateTemporary(directory.Get(), L"abyte-temp-../escape"), "unsafe basename accepted");
            Require(!F::CreateTemporary(directory.Get(), L"abyte-temp-ads:stream"), "alternate stream accepted");
            Require(!F::OpenPrivate(directory.Get(), L"abyte-wallet.dat"), "missing file accepted");
            {
                auto temporary = F::CreateTemporary(directory.Get(), L"abyte-temp-first");
                Require(static_cast<bool>(temporary), "create private temporary");
                Require(F::SafeObject(temporary.Get(), false), "temporary is not private");
                Require(!F::CreateTemporary(directory.Get(), L"abyte-temp-first"), "existing temp reopened");
                Write(temporary.Get(), "record");
                Require(F::PublishNew(directory.Get(), temporary.Get(), L"abyte-wallet.dat"), "publish new record");
            }
            Require(::GetFileAttributesW((parent + L"\\abyte-temp-first").c_str()) == INVALID_FILE_ATTRIBUTES &&
                ::GetLastError() == ERROR_FILE_NOT_FOUND, "temporary name still present");
            VerifyRecord(directory.Get());

            // No overwrite, including a hard-link or symbolic-link destination.
            {
                auto temporary = F::CreateTemporary(directory.Get(), L"abyte-temp-second");
                Require(static_cast<bool>(temporary), "create second temporary");
                Write(temporary.Get(), "different");
                Require(!F::PublishNew(directory.Get(), temporary.Get(), L"abyte-wallet.dat"),
                    "existing record overwritten");
                VerifyRecord(directory.Get());
                const auto wallet = parent + L"\\abyte-wallet.dat";
                const auto hard = parent + L"\\abyte-hard.dat";
                Require(::CreateHardLinkW(hard.c_str(), wallet.c_str(), nullptr) != FALSE, "create hard-link fixture");
                Require(!F::OpenPrivate(directory.Get(), L"abyte-hard.dat") &&
                    !F::OpenPrivate(directory.Get(), L"abyte-wallet.dat"), "multi-link record accepted");
                Require(!F::PublishNew(directory.Get(), temporary.Get(), L"abyte-hard.dat"),
                    "hard-link destination overwritten");
                Require(::DeleteFileW(hard.c_str()) != FALSE, "remove hard-link fixture");
                VerifyRecord(directory.Get());
                const auto link = parent + L"\\abyte-link.dat";
                BOOL linked = ::CreateSymbolicLinkW(link.c_str(), wallet.c_str(),
                    SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
                if (!linked && ::GetLastError() == ERROR_INVALID_PARAMETER)
                    linked = ::CreateSymbolicLinkW(link.c_str(), wallet.c_str(), 0);
                Require(linked != FALSE, "create symbolic-link fixture");
                Require(!F::OpenPrivate(directory.Get(), L"abyte-link.dat"), "reparse point accepted");
                Require(!F::PublishNew(directory.Get(), temporary.Get(), L"abyte-link.dat"),
                    "symbolic-link destination overwritten");
                Require(::DeleteFileW(link.c_str()) != FALSE, "remove symbolic-link fixture");
                VerifyRecord(directory.Get());
                Require(F::Discard(temporary.Get()), "discard failed publication by handle");
            }
            Require(::GetFileAttributesW((parent + L"\\abyte-temp-second").c_str()) == INVALID_FILE_ATTRIBUTES &&
                ::GetLastError() == ERROR_FILE_NOT_FOUND, "failed publication left temporary record");

            // Explicitly grant Everyone read access in a disposable fixture.
            const auto owner = W::ProcessSid();
            LPWSTR ownerText = nullptr;
            Require(!owner.empty() && ::ConvertSidToStringSidW(const_cast<unsigned char*>(owner.data()),
                &ownerText) != FALSE, "get owner SID for broad ACL fixture");
            W::LocalMemory ownerStorage(ownerText);
            const auto sddl = std::wstring(L"O:") + ownerText + L"D:P(A;;FA;;;" + ownerText + L")(A;;FR;;;WD)";
            PSECURITY_DESCRIPTOR broadRaw = nullptr;
            Require(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                &broadRaw, nullptr) != FALSE, "create broad ACL descriptor");
            W::LocalMemory broadDescriptor(broadRaw);
            SECURITY_ATTRIBUTES broadAttributes{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)), broadRaw, FALSE};
            const auto broadPath = parent + L"\\abyte-broad.dat";
            {
                W::Handle broad(::CreateFileW(broadPath.c_str(), GENERIC_READ | GENERIC_WRITE | READ_CONTROL,
                    0, &broadAttributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
                Require(static_cast<bool>(broad), "create broad ACL fixture");
                Require(!F::SafeObject(broad.Get(), false), "broad ACL accepted");
            }
            Require(!F::OpenPrivate(directory.Get(), L"abyte-broad.dat"), "broad ACL read accepted");
            const auto broadLock = parent + L"\\" + F::LOCK_FILE;
            Require(::MoveFileExW(broadPath.c_str(), broadLock.c_str(), 0) != FALSE,
                "install broad ACL lock fixture");
            Require(!F::AcquireRootLock(directory.Get()), "broad ACL lock accepted");
            Require(::DeleteFileW(broadLock.c_str()) != FALSE, "remove broad ACL lock fixture");
            VerifyRecord(directory.Get());
            Require(::DeleteFileW((parent + L"\\abyte-wallet.dat").c_str()) != FALSE, "remove test record");
        }
        Require(::RemoveDirectoryW(directoryPath.c_str()) != FALSE, "remove test directory");
        std::cout << "AUSTRABYTE_WINDOWS_PRIVATE_FILE=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}

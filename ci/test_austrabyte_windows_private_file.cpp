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

int main()
{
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
            Require(::DeleteFileW(broadPath.c_str()) != FALSE, "remove broad ACL fixture");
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

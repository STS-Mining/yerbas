// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WINDOWS_WALLET_IO_H
#define AUSTRABYTE_WINDOWS_WALLET_IO_H

#include "austrabyte_windows_secret_input.h"
#include <bcrypt.h>
#include <iostream>

namespace AustrabyteWalletFile {
namespace L = AustrabyteLocal;
namespace W = AustrabyteConsensus::DevelopmentWallet;
namespace F = AustrabyteWindowsFile;
namespace H = AustrabyteWindows;
namespace M = AustrabyteWindowsMemory;
namespace S = AustrabyteWindowsSecret;
constexpr char WALLET_FILE[] = "abyte-wallet-v1.dat";

// A console read uses the checked no-echo primitive. An explicitly
// inherited local stdin pipe is also supported for the private test and
// supervised automation interface, never a filename or argv/env secret.
inline SecureString Password(const char* prompt)
{
    SecureString password;
    password.reserve(W::MAX_PASSWORD + 1);
    HANDLE raw = ::GetStdHandle(STD_INPUT_HANDLE);
    HANDLE copy = INVALID_HANDLE_VALUE;
    if (!raw || raw == INVALID_HANDLE_VALUE ||
        !::DuplicateHandle(::GetCurrentProcess(), raw, ::GetCurrentProcess(),
            &copy, 0, FALSE, DUPLICATE_SAME_ACCESS))
        throw std::runtime_error("Wallet passphrase input unavailable");
    H::Handle input(copy);
    DWORD mode = 0;
    if (::GetConsoleMode(input.Get(), &mode)) {
        S::SecretBytes secret;
        S::ConsoleInput console(input.Get());
        if (!secret.Ready() || !console.Active())
            throw std::runtime_error("Cannot protect wallet console");
        std::cerr << prompt << std::flush;
        if (!console.Read(secret)) throw std::runtime_error("Wallet passphrase input incomplete or invalid");
        password.assign(secret.Data(), secret.Size());
        std::cerr << std::endl;
    } else {
        if (::GetFileType(input.Get()) != FILE_TYPE_PIPE)
            throw std::runtime_error("Wallet passphrase requires a console or inherited stdin pipe");
        M::LockedRegion storage(W::MAX_PASSWORD + 2);
        if (!storage.Ready()) throw std::runtime_error("Cannot protect wallet passphrase memory");
        auto* bytes = static_cast<char*>(storage.Data());
        size_t used = 0;
        const auto until = ::GetTickCount64() + 120000ULL;
        for (;;) {
            if (::GetTickCount64() >= until) throw std::runtime_error("Wallet passphrase input timed out");
            DWORD ready = 0;
            if (!::PeekNamedPipe(input.Get(), nullptr, 0, nullptr, &ready, nullptr))
                throw std::runtime_error("Wallet passphrase input incomplete");
            if (!ready) { ::Sleep(5); continue; }
            DWORD count = 0;
            if (!::ReadFile(input.Get(), bytes + used, 1, &count, nullptr) || count != 1)
                throw std::runtime_error("Wallet passphrase input incomplete");
            if (bytes[used] == '\n') break;
            if (++used > W::MAX_PASSWORD + 1)
                throw std::runtime_error("Wallet passphrase exceeds limit");
        }
        if (used && bytes[used - 1] == '\r') --used;
        if (used > W::MAX_PASSWORD) throw std::runtime_error("Wallet passphrase exceeds limit");
        password.assign(bytes, used);
        if (!storage.Close()) throw std::runtime_error("Wallet passphrase memory cleanup failed");
    }
    W::CheckPassword(password);
    return password;
}

inline bool RecordName(const std::wstring& name)
{
    return !name.empty() && name.size() <= 80 && F::ValidDirectoryComponent(name) &&
        name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-_.") == std::wstring::npos &&
        name.find(L"..") == std::wstring::npos && !F::TempName(name) &&
        name != F::LOCK_FILE && name != F::IDENTITY_FILE;
}

inline std::wstring RecordPath(HANDLE directory, const std::wstring& name)
{
    const auto parent = F::DirectoryPath(directory);
    if (parent.empty() || !RecordName(name)) return {};
    return parent + L"\\" + name;
}

inline fs::path CheckBackupPath(const std::string& name)
{
    const fs::path path(name);
    F::CheckedDirectory parent(L::WindowsPath(path.parent_path()));
    if (!path.is_absolute() || !parent.Ready() || !RecordName(path.filename().wstring()))
        throw std::runtime_error("Backup must use an absolute path in an existing canonical private directory");
    return path;
}

inline H::Handle OpenRecord(HANDLE directory, const std::wstring& name)
{
    const auto path = RecordPath(directory, name);
    if (path.empty()) throw std::runtime_error("Invalid private wallet path");
    H::Handle file(::CreateFileW(path.c_str(), GENERIC_READ | READ_CONTROL,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file || !F::SafeObject(file.Get(), false) || !F::SamePath(F::FinalPath(file.Get()), path))
        throw std::runtime_error("Unsafe or unavailable encrypted development wallet");
    return file;
}

inline W::Bytes ReadHandle(HANDLE file)
{
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
        static_cast<unsigned long long>(size.QuadPart) > W::MAX_RECORD_SIZE)
        throw std::runtime_error("Invalid encrypted development wallet record size");
    W::Bytes result(static_cast<size_t>(size.QuadPart));
    DWORD count = 0;
    if (!::ReadFile(file, result.data(), static_cast<DWORD>(result.size()), &count, nullptr) ||
        count != result.size())
        throw std::runtime_error("Incomplete encrypted development wallet record");
    unsigned char extra = 0;
    if (!::ReadFile(file, &extra, 1, &count, nullptr) || count != 0)
        throw std::runtime_error("Encrypted development wallet changed during read");
    return result;
}

inline W::Bytes ReadRecord(const fs::path& path)
{
    F::CheckedDirectory directory(L::WindowsPath(path.parent_path()));
    auto file = OpenRecord(directory.Get(), path.filename().wstring());
    return ReadHandle(file.Get());
}

inline bool PrimaryMissing(const fs::path& path)
{
    F::CheckedDirectory directory(L::WindowsPath(path.parent_path()));
    const auto target = RecordPath(directory.Get(), path.filename().wstring());
    if (target.empty()) throw std::runtime_error("Unsafe development wallet path");
    if (::GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    if (::GetLastError() != ERROR_FILE_NOT_FOUND) throw L::SystemError("check primary wallet path");
    return true;
}

inline std::wstring TemporaryName()
{
    unsigned char random[16]{};
    if (::BCryptGenRandom(nullptr, random, static_cast<ULONG>(sizeof(random)),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("Wallet temporary name generation failed");
    std::wstring name(L"abyte-temp-");
    const wchar_t digits[] = L"0123456789abcdef";
    for (const auto byte : random) {
        name += digits[byte >> 4];
        name += digits[byte & 15];
    }
    return name;
}

// The offline caller holds the exclusive development-root lock. Replacement
// is allowed only for the authenticated prior record, never for a backup.
// Flush the new record, revalidate the old bytes, rename atomically on the
// same NTFS volume and verify the relocated record. The owning account is
// trusted; power-loss durability of the directory entry remains unproven.
inline void Publish(const fs::path& destination, const W::Bytes& record, bool replace,
    const W::Bytes* authenticated = nullptr)
{
    if (record.empty() || record.size() > W::MAX_RECORD_SIZE ||
        (replace && (!authenticated || destination.filename().wstring() != L"abyte-wallet-v1.dat")))
        throw std::runtime_error("Invalid encrypted development wallet write");
    F::CheckedDirectory directory(L::WindowsPath(destination.parent_path()));
    const auto name = destination.filename().wstring();
    const auto path = RecordPath(directory.Get(), name);
    if (path.empty()) throw std::runtime_error("Unsafe encrypted development wallet destination");
    {
        auto file = F::CreateTemporary(directory.Get(), TemporaryName());
        if (!file) throw L::SystemError("create encrypted wallet temporary");
        bool published = false;
        try {
            DWORD written = 0;
            if (!::WriteFile(file.Get(), record.data(), static_cast<DWORD>(record.size()), &written, nullptr) ||
                written != record.size() || !::FlushFileBuffers(file.Get()))
                throw L::SystemError("write and flush encrypted development wallet");
            if (replace) {
                auto prior = OpenRecord(directory.Get(), name);
                if (ReadHandle(prior.Get()) != *authenticated)
                    throw std::runtime_error("Authenticated development wallet changed");
                // Standard Win32 rename requires closing the destination
                // handle. The exclusive root lock serializes our writers.
            }
            if (!directory.Ready() || !F::SafeObject(file.Get(), false))
                throw std::runtime_error("Private wallet publication context changed");
            const size_t bytes = path.size() * sizeof(wchar_t);
            std::vector<unsigned char> buffer(sizeof(FILE_RENAME_INFO) + bytes + sizeof(wchar_t), 0);
            auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
            rename->ReplaceIfExists = replace ? TRUE : FALSE;
            rename->RootDirectory = nullptr;
            rename->FileNameLength = static_cast<DWORD>(bytes);
            std::memcpy(rename->FileName, path.data(), bytes);
            if (!::SetFileInformationByHandle(file.Get(), FileRenameInfo, rename,
                static_cast<DWORD>(buffer.size())))
                throw L::SystemError("publish encrypted development wallet");
            published = true;
        } catch (...) {
            if (!published) F::Discard(file.Get());
            throw;
        }
    }
    if (ReadRecord(destination) != record)
        throw std::runtime_error("Wallet publication occurred but verification failed; inspect before retry");
}
}
#endif

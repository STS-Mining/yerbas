// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_WALLET_FILE_H
#define AUSTRABYTE_WALLET_FILE_H

// Private POSIX offline wallet commands. The caller holds RootLock and has
// validated the explicit development datadir identity. Never run from
// the peer transport or the daemon's local control socket.
#include "austrabyte_local_control.h"
#include "austrabyte_private_file.h"
#include "wallet/austrabyte_development_wallet.h"

#include <univalue.h>
#include <csignal>
#include <iostream>
#if defined(_WIN32)
#include "austrabyte_windows_wallet_io.h"
namespace AustrabyteWalletFile {
#else
#include <termios.h>

namespace AustrabyteWalletFile {
namespace L = AustrabyteLocal;
namespace W = AustrabyteConsensus::DevelopmentWallet;
constexpr char WALLET_FILE[] = "abyte-wallet-v1.dat";

inline volatile std::sig_atomic_t& Interrupted()
{
    static volatile std::sig_atomic_t interrupted = 0;
    return interrupted;
}
inline void Interrupt(int) { Interrupted() = 1; }

// Restore terminal attributes on normal errors and catchable termination
// signals. No password on argv, in environment, JSON or peer messages.
class SecretTerminal {
    struct termios saved{};
    bool changed{false};
    std::vector<int> signals{SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGTSTP};
    std::vector<struct sigaction> previous;
public:
    SecretTerminal()
    {
        Interrupted() = 0;
        if (!::isatty(STDIN_FILENO)) return;
        try {
            for (const int sig : signals) {
                struct sigaction action{}, old{};
                action.sa_handler = sig == SIGTSTP ? SIG_IGN : Interrupt;
                // Darwin exposes sigemptyset as a function-like macro.
                (void)sigemptyset(&action.sa_mask);
                if (::sigaction(sig, &action, &old) != 0)
                    throw L::SystemError("install wallet terminal signal handler");
                previous.push_back(old);
            }
            if (::tcgetattr(STDIN_FILENO, &saved) != 0)
                throw L::SystemError("read wallet terminal attributes");
            auto mode = saved;
            mode.c_lflag &= ~(ECHO | ECHONL);
            if (::tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0)
                throw L::SystemError("disable passphrase echo");
            changed = true;
        } catch (...) {
            Restore();
            throw;
        }
    }
    void Restore() noexcept
    {
        if (changed) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &saved);
            changed = false;
        }
        for (size_t i = previous.size(); i > 0; --i)
            ::sigaction(signals[i - 1], &previous[i - 1], nullptr);
        previous.clear();
    }
    ~SecretTerminal() { Restore(); }
};

inline SecureString Password(const char* prompt)
{
    SecretTerminal terminal;
    const bool tty = ::isatty(STDIN_FILENO);
    if (tty) std::cerr << prompt << std::flush;
    SecureString password;
    password.reserve(W::MAX_PASSWORD + 1);
    for (;;) {
        if (Interrupted()) throw std::runtime_error("Wallet passphrase input interrupted");
        char c = 0;
        const auto n = ::read(STDIN_FILENO, &c, 1);
        if (n < 0 && errno == EINTR) continue;
        if (n != 1 || Interrupted()) {
            memory_cleanse(&c, 1);
            throw std::runtime_error("Wallet passphrase input incomplete");
        }
        if (c == '\n') {
            memory_cleanse(&c, 1);
            break;
        }
        if (password.size() >= W::MAX_PASSWORD) {
            memory_cleanse(&c, 1);
            throw std::runtime_error("Wallet passphrase exceeds limit");
        }
        password.push_back(c);
        memory_cleanse(&c, 1);
    }
    if (tty) std::cerr << std::endl;
    W::CheckPassword(password);
    return password;
}

inline fs::path CheckBackupPath(const std::string& name)
{
    const fs::path path(name);
    if (!path.is_absolute() || path.filename().empty() ||
        path.filename() == "." || path.filename() == ".." ||
        fs::canonical(path.parent_path()) != path.parent_path())
        throw std::runtime_error("Backup must use an absolute path in an existing canonical private directory");
    struct stat st{};
    if (::lstat(path.parent_path().c_str(), &st) != 0)
        throw L::SystemError("stat backup directory");
    if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() ||
        (st.st_mode & 0077) || (st.st_mode & 0700) != 0700)
        throw std::runtime_error("Backup directory must be owned by this user and mode 0700");
    return path;
}

inline W::Bytes ReadRecord(const fs::path& path)
{
    L::FD fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (fd.Get() < 0) throw L::SystemError("open encrypted development wallet");
    L::CheckPrivateFile(fd.Get());
    W::Bytes result;
    unsigned char buffer[512];
    for (;;) {
        const auto n = ::read(fd.Get(), buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) throw L::SystemError("read encrypted development wallet");
        if (!n) break;
        if (static_cast<size_t>(n) > W::MAX_RECORD_SIZE - result.size())
            throw std::runtime_error("Encrypted development wallet record exceeds limit");
        result.insert(result.end(), buffer, buffer + n);
    }
    return result;
}

// Write complete encrypted bytes to a fresh same-directory temporary
// file, fsync, atomically rename and fsync the directory. New wallets
// and backups never overwrite existing paths (including symlinks).
// Require the native atomic no-overwrite operation; no racy fallback.
inline void Publish(const fs::path& destination, const W::Bytes& record, bool replace)
{
    if (record.empty() || record.size() > W::MAX_RECORD_SIZE)
        throw std::runtime_error("Invalid encrypted development wallet write size");
    const auto parent = destination.parent_path();
    L::FD directory(::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.Get() < 0) throw L::SystemError("open wallet destination directory");
    std::string pattern = (parent / ".abyte-wallet-XXXXXX").string();
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back('\0');
    L::FD fd(AustrabytePrivateFile::CreateTemporary(name.data()));
    if (fd.Get() < 0) throw L::SystemError("create encrypted wallet temporary file");
    const std::string temporary(name.data());
    try {
        L::CheckPrivateFile(fd.Get());
        size_t offset = 0;
        while (offset < record.size()) {
            const auto count = ::write(fd.Get(), record.data() + offset, record.size() - offset);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw L::SystemError("write encrypted development wallet");
            offset += static_cast<size_t>(count);
        }
        if (::fsync(fd.Get()) != 0) throw L::SystemError("sync encrypted development wallet");
        if (replace) {
            // The primary record was already authenticated while holding
            // the exclusive node-directory lock. Do not replace a newly
            // introduced unsafe path.
            L::FD prior(::open(destination.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
            if (prior.Get() < 0) throw L::SystemError("reopen primary development wallet");
            L::CheckPrivateFile(prior.Get());
            if (::rename(temporary.c_str(), destination.c_str()) != 0)
                throw L::SystemError("replace encrypted development wallet");
        } else {
            if (AustrabytePrivateFile::PublishNew(temporary.c_str(), destination.c_str()) != 0)
                throw L::SystemError("publish new wallet or backup without overwrite");
        }
        if (::fsync(directory.Get()) != 0)
            throw std::runtime_error("Wallet publication occurred but directory sync failed; inspect destination before retry");
    } catch (...) {
        ::unlink(temporary.c_str());
        throw;
    }
}

#endif // platform-specific file and input operations

inline UniValue Info(const W::Keys& keys, const char* operation)
{
    const auto addresses = W::Addresses(keys);
    UniValue result(UniValue::VOBJ), list(UniValue::VARR);
    result.push_back(Pair("operation", operation));
    result.push_back(Pair("chain", AustrabyteConsensus::Network::DEVELOPMENT_ID));
    result.push_back(Pair("development_only", true));
    result.push_back(Pair("encrypted", true));
    result.push_back(Pair("key_count", static_cast<uint64_t>(addresses.size())));
    result.push_back(Pair("key_limit", static_cast<uint64_t>(W::MAX_KEYS)));
    result.push_back(Pair("kdf", "PBKDF2-HMAC-SHA256"));
    result.push_back(Pair("kdf_rounds", W::KDF_ROUNDS));
    result.push_back(Pair("cipher", "AES-256-GCM"));
    for (const auto& address : addresses) list.push_back(address);
    result.push_back(Pair("addresses", list));
    result.push_back(Pair("latest_address", addresses.back()));
    result.push_back(Pair("spending_enabled", false));
    return result;
}

inline UniValue Run(const fs::path& root, const std::string& mode, const std::string& backupName)
{
    // Restrict process dumps before handling secrets. This is not a
    // substitute for an uncompromised OS, terminal or backup medium.
    if (AustrabytePrivateFile::DisableDumps() != 0)
        throw L::SystemError("disable development wallet process dumps");
    const auto primary = root / WALLET_FILE;
    fs::path backup;
    if (!backupName.empty()) backup = CheckBackupPath(backupName);
    if (mode == "-walletcreate" || mode == "-walletrestore") {
#if defined(_WIN32)
        if (!PrimaryMissing(primary)) throw std::runtime_error("Development wallet already exists; refusing overwrite");
#else
        struct stat st{};
        if (::lstat(primary.c_str(), &st) == 0)
            throw std::runtime_error("Development wallet already exists; refusing overwrite");
        if (errno != ENOENT) throw L::SystemError("check primary wallet path");
#endif
    }
    const auto password = Password("Development wallet passphrase: ");
    if (mode == "-walletcreate") {
        const auto confirm = Password("Confirm passphrase: ");
        if (password != confirm) throw std::runtime_error("Wallet passphrases do not match");
        W::Keys keys;
        W::AddKey(keys);
        const auto record = W::Encrypt(keys, password);
        if (W::Addresses(W::Decrypt(record, password)) != W::Addresses(keys))
            throw std::runtime_error("Development wallet encryption verification failed");
        Publish(primary, record, false);
        return Info(keys, "created");
    }
    if (mode == "-walletverifybackup" || mode == "-walletrestore") {
        const auto record = ReadRecord(backup);
        const auto keys = W::Decrypt(record, password);
        if (mode == "-walletrestore") Publish(primary, record, false);
        return Info(keys, mode == "-walletrestore" ? "restored" : "backup_verified");
    }
    const auto record = ReadRecord(primary);
    auto keys = W::Decrypt(record, password);
    if (mode == "-walletinfo") return Info(keys, "verified");
    if (mode == "-walletbackup") {
        Publish(backup, record, false);
        return Info(keys, "backup_created");
    }
    if (mode == "-walletnewaddress") {
        W::AddKey(keys);
        const auto next = W::Encrypt(keys, password);
        if (W::Addresses(W::Decrypt(next, password)) != W::Addresses(keys))
            throw std::runtime_error("Development wallet encryption verification failed");
#if defined(_WIN32)
        Publish(primary, next, true, &record);
#else
        Publish(primary, next, true);
#endif
        return Info(keys, "address_created");
    }
    throw std::runtime_error("Unsupported offline wallet command");
}

} // namespace AustrabyteWalletFile
#endif // AUSTRABYTE_WALLET_FILE_H

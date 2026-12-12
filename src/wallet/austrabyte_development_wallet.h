// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_WALLET_H
#define AUSTRABYTE_DEVELOPMENT_WALLET_H

// An isolated development keystore, not an inherited Yerbas wallet and
// not suitable for real-value funds. No global Params() address helpers.
#include "base58.h"
#include "consensus/austrabyte_genesis.h"
#include "consensus/austrabyte_network.h"
#include "key.h"
#include "random.h"
#include "support/allocators/secure.h"
#include "utilstrencodings.h"

#include <openssl/evp.h>
#include <algorithm>
#include <memory>
#include <set>
#include <stdexcept>

namespace AustrabyteConsensus {
namespace DevelopmentWallet {

using Bytes = std::vector<unsigned char>;
using Keys = std::vector<CKey>;
constexpr size_t MAX_KEYS = 64;
constexpr size_t MIN_PASSWORD = 12;
constexpr size_t MAX_PASSWORD = 1024;
constexpr int KDF_ROUNDS = 600000;
constexpr size_t SALT_SIZE = 32;
constexpr size_t NONCE_SIZE = 12;
constexpr size_t TAG_SIZE = 16;
constexpr char MAGIC[] = "ABYTEDEVWALLET1";
constexpr size_t HEADER_SIZE = sizeof(MAGIC) - 1 + 32 + SALT_SIZE + NONCE_SIZE;
constexpr size_t MAX_RECORD_SIZE = HEADER_SIZE + 1 + MAX_KEYS * 32 + TAG_SIZE;

inline std::string Address(const CPubKey& pubkey)
{
    if (!pubkey.IsCompressed() || !pubkey.IsFullyValid())
        throw std::runtime_error("Invalid development wallet public key");
    const auto id = pubkey.GetID();
    Bytes payload{Network::PUBKEY_PREFIX};
    payload.insert(payload.end(), id.begin(), id.end());
    return EncodeBase58Check(payload);
}

inline bool IsAddress(const std::string& address)
{
    if (address.size() < 26 || address.size() > 35) return false;
    Bytes raw;
    if (!DecodeBase58(address, raw) || raw.size() != 25 ||
        raw[0] != Network::PUBKEY_PREFIX)
        return false;
    const Bytes payload(raw.begin(), raw.begin() + 21);
    return EncodeBase58Check(payload) == address;
}

inline std::vector<std::string> Addresses(const Keys& keys)
{
    if (keys.empty() || keys.size() > MAX_KEYS)
        throw std::runtime_error("Development wallet key count invalid");
    std::vector<std::string> result;
    std::set<CKeyID> seen;
    for (const auto& key : keys) {
        if (!key.IsValid() || !key.IsCompressed())
            throw std::runtime_error("Invalid development wallet key");
        const auto pub = key.GetPubKey();
        if (!seen.insert(pub.GetID()).second)
            throw std::runtime_error("Duplicate development wallet key");
        result.push_back(Address(pub));
    }
    return result;
}

inline void AddKey(Keys& keys)
{
    if (keys.size() >= MAX_KEYS)
        throw std::runtime_error("Development wallet key limit reached");
    CKey key;
    key.MakeNewKey(true); // inherited strong OS + OpenSSL entropy path
    for (const auto& old : keys)
        if (old.GetPubKey().GetID() == key.GetPubKey().GetID())
            throw std::runtime_error("Generated duplicate wallet key");
    keys.push_back(std::move(key));
}

inline void CheckPassword(const SecureString& password)
{
    if (password.size() < MIN_PASSWORD || password.size() > MAX_PASSWORD ||
        std::any_of(password.begin(), password.end(), [](unsigned char c) {
            return c < 32 || c == 127;
        }))
        throw std::runtime_error("Wallet passphrase must be 12-1024 bytes without control characters");
}

inline Bytes HeaderPrefix()
{
    Bytes prefix(MAGIC, MAGIC + sizeof(MAGIC) - 1);
    const auto genesis = ParseHex(DEVELOPMENT_GENESIS_BLOCK_ID);
    prefix.insert(prefix.end(), genesis.begin(), genesis.end());
    return prefix;
}

inline SecureVector Derive(const SecureString& password, const unsigned char* salt)
{
    CheckPassword(password);
    SecureVector key(32);
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
        salt, SALT_SIZE, KDF_ROUNDS, EVP_sha256(), key.size(), key.data()) != 1)
        throw std::runtime_error("Development wallet key derivation failed");
    return key;
}

// Version 1 record: fixed domain/genesis, random 32-byte salt, random
// 12-byte nonce, encrypted count + 32-byte compressed keys, 16-byte tag.
// The complete header is authenticated AAD. No plaintext keys or
// passphrase are serialized outside secure-memory containers.
inline Bytes Encrypt(const Keys& keys, const SecureString& password)
{
    Addresses(keys); // validity and uniqueness before encryption
    CheckPassword(password);
    SecureVector plain;
    plain.reserve(1 + keys.size() * 32);
    plain.push_back(static_cast<unsigned char>(keys.size()));
    for (const auto& key : keys)
        plain.insert(plain.end(), key.begin(), key.end());

    auto record = HeaderPrefix();
    const auto saltOffset = record.size();
    record.resize(HEADER_SIZE);
    GetStrongRandBytes(record.data() + saltOffset, SALT_SIZE);
    GetStrongRandBytes(record.data() + saltOffset + SALT_SIZE, NONCE_SIZE);
    const auto key = Derive(password, record.data() + saltOffset);
    using Context = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
    Context ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int aad = 0, written = 0, final = 0;
    const auto plainSize = static_cast<int>(plain.size());
    Bytes cipher(plain.size() + 16 + TAG_SIZE);
    if (!ctx ||
        EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, NONCE_SIZE, nullptr) != 1 ||
        EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(),
            record.data() + saltOffset + SALT_SIZE) != 1 ||
        EVP_EncryptUpdate(ctx.get(), nullptr, &aad, record.data(), HEADER_SIZE) != 1 ||
        EVP_EncryptUpdate(ctx.get(), cipher.data(), &written, plain.data(), plainSize) != 1 ||
        EVP_EncryptFinal_ex(ctx.get(), cipher.data() + written, &final) != 1 ||
        written + final != plainSize ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, TAG_SIZE,
            cipher.data() + plainSize) != 1)
        throw std::runtime_error("Development wallet encryption failed");
    cipher.resize(plain.size() + TAG_SIZE);
    record.insert(record.end(), cipher.begin(), cipher.end());
    return record;
}

inline Keys Decrypt(const Bytes& record, const SecureString& password)
{
    const auto prefix = HeaderPrefix();
    if (record.size() < HEADER_SIZE + 33 + TAG_SIZE || record.size() > MAX_RECORD_SIZE ||
        (record.size() - HEADER_SIZE - TAG_SIZE - 1) % 32 != 0 ||
        !std::equal(prefix.begin(), prefix.end(), record.begin()))
        throw std::runtime_error("Invalid development wallet record or network identity");
    const auto cipherSize = static_cast<int>(record.size() - HEADER_SIZE - TAG_SIZE);
    const auto saltOffset = prefix.size();
    const auto key = Derive(password, record.data() + saltOffset);
    SecureVector plain(cipherSize + 16);
    Bytes tag(record.end() - TAG_SIZE, record.end());
    using Context = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
    Context ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int aad = 0, written = 0, final = 0;
    if (!ctx ||
        EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, NONCE_SIZE, nullptr) != 1 ||
        EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(),
            record.data() + saltOffset + SALT_SIZE) != 1 ||
        EVP_DecryptUpdate(ctx.get(), nullptr, &aad, record.data(), HEADER_SIZE) != 1 ||
        EVP_DecryptUpdate(ctx.get(), plain.data(), &written,
            record.data() + HEADER_SIZE, cipherSize) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, TAG_SIZE, tag.data()) != 1 ||
        EVP_DecryptFinal_ex(ctx.get(), plain.data() + written, &final) != 1 ||
        written + final != cipherSize)
        throw std::runtime_error("Wallet authentication failed (incorrect passphrase or damaged record)");
    const size_t count = plain[0];
    if (!count || count > MAX_KEYS || 1 + count * 32 != static_cast<size_t>(cipherSize))
        throw std::runtime_error("Development wallet plaintext format invalid");
    Keys result;
    for (size_t i = 0; i < count; ++i) {
        CKey secret;
        const auto begin = plain.data() + 1 + 32 * i;
        secret.Set(begin, begin + 32, true);
        if (!secret.IsValid())
            throw std::runtime_error("Development wallet contains invalid private key");
        result.push_back(std::move(secret));
    }
    Addresses(result);
    return result;
}

} // namespace DevelopmentWallet
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_DEVELOPMENT_WALLET_H

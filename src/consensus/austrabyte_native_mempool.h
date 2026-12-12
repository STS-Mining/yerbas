// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_MEMPOOL_H
#define AUSTRABYTE_NATIVE_MEMPOOL_H

#include "consensus/austrabyte_native_connect.h"
#include "utilstrencodings.h"

namespace AustrabyteConsensus {
namespace Development {

// Temporary resource policy for the isolated runtime. These limits are
// not consensus rules, fee-market policy or public relay limits.
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_TXS = 64;
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_TX_BYTES = 16 * 1024;
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_BYTES = 128 * 1024;

// The same canonical transaction codec is used by local admission and
// peer relay. No network or database access occurs during decoding.
inline std::string EncodePendingTransaction(const CTransaction& tx)
{
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << tx;
    return HexStr(stream.begin(), stream.end());
}

inline CTransactionRef DecodePendingTransaction(const std::string& hex)
{
    if (hex.empty() || hex.size() > 2 * DEVELOPMENT_MEMPOOL_MAX_TX_BYTES ||
        hex.size() % 2 || !IsHex(hex))
        throw std::runtime_error("Invalid or oversized development transaction encoding");
    CDataStream stream(ParseHex(hex), SER_NETWORK, PROTOCOL_VERSION);
    CMutableTransaction tx;
    stream >> tx;
    const auto result = MakeTransactionRef(tx);
    if (!stream.empty() || EncodePendingTransaction(*result) != hex)
        throw std::runtime_error("Noncanonical development transaction encoding");
    return result;
}

// Decode the entire bounded packet before admitting anything. Malformed
// encodings, repeated IDs and resource overruns reject the entire packet.
inline std::vector<CTransactionRef> DecodeRelayTransactions(const std::vector<std::string>& encoded)
{
    if (encoded.size() > DEVELOPMENT_MEMPOOL_MAX_TXS)
        throw std::runtime_error("Development relay transaction count exceeds limit");
    size_t total = 0;
    std::set<uint256> ids;
    std::vector<CTransactionRef> result;
    for (const auto& hex : encoded) {
        if (hex.size() > 2 * DEVELOPMENT_MEMPOOL_MAX_BYTES - total)
            throw std::runtime_error("Development relay transaction bytes exceed limit");
        total += hex.size();
        auto tx = DecodePendingTransaction(hex);
        if (!ids.insert(tx->GetHash()).second)
            throw std::runtime_error("Development relay duplicate transaction");
        result.push_back(std::move(tx));
    }
    return result;
}

struct RelayImport {
    size_t accepted{0};
    size_t known{0};
    size_t rejected{0};
};

struct PendingTransaction {
    CTransactionRef tx;
    size_t bytes{0};
    CAmount fee{0};
};

class DevelopmentMempool {
    std::vector<PendingTransaction> entries;
    uint256 tip;
    size_t bytes{0};
    CAmount fees{0};

    static bool Context(const Consensus::Params& params, CBlockIndex& parent,
                        const CCoinsView& coins, CValidationState& state)
    {
        if (!Payments::IsProfile(params) || !D::IndexShape(parent) ||
            parent.nHeight == std::numeric_limits<int>::max() ||
            parent.GetBlockHash() != coins.GetBestBlock() || !coins.GetHeadBlocks().empty())
            return state.Error("AustraByte mempool active tip unavailable");
        return true;
    }

    // The only mutable coin view here is a caller-owned temporary overlay.
    // All normal rejection checks precede spending/adding any output.
    static bool Stage(const Consensus::Params& params, CBlockIndex& parent,
                      const CCoinsViewCache& confirmedCoins, CCoinsViewCache& view,
                      const std::set<uint256>& confirmed,
                      const CTransactionRef& tx, std::vector<PendingTransaction>& pending,
                      size_t& totalBytes, CAmount& totalFees, CValidationState& state)
    {
        if (!tx || tx->IsCoinBase() || tx->nType != TRANSACTION_NORMAL ||
            !SupportedTransaction(*tx))
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-transaction-type");
        const auto size = ::GetSerializeSize(*tx, SER_NETWORK, PROTOCOL_VERSION);
        if (size > DEVELOPMENT_MEMPOOL_MAX_TX_BYTES || size > MAX_STANDARD_TX_SIZE ||
            pending.size() >= DEVELOPMENT_MEMPOOL_MAX_TXS ||
            size > DEVELOPMENT_MEMPOOL_MAX_BYTES - totalBytes)
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-limit");
        if (confirmed.count(tx->GetHash()) ||
            std::any_of(pending.begin(), pending.end(),
                [&](const PendingTransaction& item) { return item.tx->GetHash() == tx->GetHash(); }))
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-duplicate");
        CBlockIndex next;
        next.pprev = &parent;
        next.nHeight = parent.nHeight + 1;
        if (!IsFinalTx(*tx, next.nHeight, parent.GetMedianTimePast()))
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-transaction-size-or-finality");
        for (const auto& out : tx->vout)
            if (!NativeScript(out.scriptPubKey))
                return state.Invalid(false, REJECT_INVALID, "bad-abyte-asset-or-output-script");
        // Explicit isolated profile; never invoke legacy active-chain
        // asset/mempool paths. Use the same structural and spend checks
        // as a candidate block at the next possible height.
        if (!CheckTransaction(*tx, state, next.nHeight, 0, false, false, params))
            return false;
        for (size_t n = 0; n < tx->vout.size(); ++n) {
            const COutPoint out(tx->GetHash(), n);
            if (confirmedCoins.HaveCoin(out) || view.HaveCoin(out))
                return state.Invalid(false, REJECT_INVALID, "bad-abyte-duplicate-utxo");
        }
        CAmount fee = 0;
        if (!CheckSpendInputs(params, *tx, next, view, DEVELOPMENT_SCRIPT_FLAGS, fee, state))
            return false;
        if (GetTransactionSigOpCount(*tx, view, DEVELOPMENT_SCRIPT_FLAGS) > MaxBlockSigOps(true))
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-sigops");
        auto sum = totalFees;
        if (!CheckedMoneyAdd(sum, fee, MAX_GROSS_ISSUANCE))
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-fees");
        // Use a per-transaction private overlay so an internal failure
        // cannot contaminate the staging view before all checks pass.
        CCoinsViewCache change(static_cast<CCoinsView*>(&view));
        for (const auto& in : tx->vin)
            if (!change.SpendCoin(in.prevout))
                return state.Error("AustraByte mempool input disappeared");
        for (size_t n = 0; n < tx->vout.size(); ++n)
            change.AddCoin(COutPoint(tx->GetHash(), n), Coin(tx->vout[n], next.nHeight, false), false);
        change.SetBestBlock(parent.GetBlockHash());
        if (!change.Flush()) return state.Error("AustraByte mempool private overlay failed");
        pending.push_back({tx, size, fee});
        totalBytes += size;
        totalFees = sum;
        return true;
    }

public:
    const std::vector<PendingTransaction>& Entries() const { return entries; }
    const uint256& Tip() const { return tip; }
    size_t Bytes() const { return bytes; }
    CAmount Fees() const { return fees; }

    // Rebuild against the new committed chain in dependency order.
    // Confirmed entries are removed; conflicts, newly immature/locked
    // spends and descendants of rejected parents drop out. We do not
    // resurrect disconnected block transactions in this first policy.
    bool Revalidate(const Consensus::Params& params, CBlockIndex& parent,
                    CCoinsView& chain, const std::set<uint256>& confirmed,
                    CValidationState& state)
    {
        if (!Context(params, parent, chain, state)) return false;
        CCoinsViewCache base(&chain);
        CCoinsViewCache view(static_cast<CCoinsView*>(&base));
        view.SetBestBlock(parent.GetBlockHash());
        std::vector<PendingTransaction> next;
        size_t size = 0;
        CAmount sum = 0;
        for (const auto& entry : entries) {
            CValidationState check;
            if (!Stage(params, parent, base, view, confirmed, entry.tx, next, size, sum, check)) {
                if (check.IsError())
                    return state.Error("AustraByte mempool revalidation internal error: " + check.GetRejectReason());
            }
        }
        entries = std::move(next);
        bytes = size;
        fees = sum;
        tip = parent.GetBlockHash();
        // Deliberately never flush view or base into the confirmed chain.
        return true;
    }

    std::vector<std::string> ExportTransactions() const
    {
        std::vector<std::string> result;
        for (const auto& entry : entries)
            result.push_back(EncodePendingTransaction(*entry.tx));
        return result;
    }

    // Process a decoded, ordered relay batch in one private reconstruction.
    // Keep already accepted local spends. Known or confirmed IDs are
    // skipped; invalid transactions do not block valid independent ones.
    // A child before its parent is not retained as an orphan. A later
    // correctly ordered poll may retry it. No pool or coin changes on
    // context, structural-batch or internal failures.
    bool Import(const Consensus::Params& params, CBlockIndex& parent,
                CCoinsView& chain, const std::set<uint256>& confirmed,
                const std::vector<CTransactionRef>& incoming, RelayImport& result,
                CValidationState& state)
    {
        result = {};
        if (!Context(params, parent, chain, state) || tip != parent.GetBlockHash())
            return state.Error("AustraByte relay requires active-tip revalidation");
        if (incoming.size() > DEVELOPMENT_MEMPOOL_MAX_TXS)
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-relay-limit");
        size_t packetBytes = 0;
        std::set<uint256> incomingIds;
        for (const auto& tx : incoming) {
            if (!tx || !incomingIds.insert(tx->GetHash()).second)
                return state.Invalid(false, REJECT_INVALID, "bad-abyte-relay-duplicate-or-null");
            const auto size = ::GetSerializeSize(*tx, SER_NETWORK, PROTOCOL_VERSION);
            if (size > DEVELOPMENT_MEMPOOL_MAX_TX_BYTES ||
                size > DEVELOPMENT_MEMPOOL_MAX_BYTES - packetBytes)
                return state.Invalid(false, REJECT_INVALID, "bad-abyte-relay-limit");
            packetBytes += size;
        }
        CCoinsViewCache base(&chain);
        CCoinsViewCache view(static_cast<CCoinsView*>(&base));
        view.SetBestBlock(parent.GetBlockHash());
        std::vector<PendingTransaction> next;
        size_t size = 0;
        CAmount sum = 0;
        std::set<uint256> known = confirmed;
        for (const auto& entry : entries) {
            CValidationState check;
            if (!Stage(params, parent, base, view, confirmed, entry.tx, next, size, sum, check))
                return state.Error("AustraByte pending transaction changed without revalidation: " + check.GetRejectReason());
            known.insert(entry.tx->GetHash());
        }
        RelayImport counts;
        for (const auto& tx : incoming) {
            if (known.count(tx->GetHash())) {
                ++counts.known;
                continue;
            }
            CValidationState check;
            if (!Stage(params, parent, base, view, confirmed, tx, next, size, sum, check)) {
                if (check.IsError())
                    return state.Error("AustraByte relay internal error: " + check.GetRejectReason());
                ++counts.rejected;
                continue;
            }
            known.insert(tx->GetHash());
            ++counts.accepted;
        }
        entries = std::move(next);
        bytes = size;
        fees = sum;
        result = counts;
        return true;
    }

    // Admit atomically into a scratch reconstruction of the current pool.
    // Revalidate must have bound the pool to the current active tip.
    bool Admit(const Consensus::Params& params, CBlockIndex& parent,
               CCoinsView& chain, const std::set<uint256>& confirmed,
               const CTransactionRef& tx, CValidationState& state)
    {
        if (!Context(params, parent, chain, state) || tip != parent.GetBlockHash())
            return state.Error("AustraByte mempool requires active-tip revalidation");
        if (entries.size() >= DEVELOPMENT_MEMPOOL_MAX_TXS)
            return state.Invalid(false, REJECT_INVALID, "bad-abyte-mempool-limit");
        CCoinsViewCache base(&chain);
        CCoinsViewCache view(static_cast<CCoinsView*>(&base));
        view.SetBestBlock(parent.GetBlockHash());
        std::vector<PendingTransaction> next;
        size_t size = 0;
        CAmount sum = 0;
        for (const auto& entry : entries) {
            CValidationState check;
            if (!Stage(params, parent, base, view, confirmed, entry.tx, next, size, sum, check))
                return state.Error("AustraByte pending transaction changed without revalidation: " + check.GetRejectReason());
        }
        if (!Stage(params, parent, base, view, confirmed, tx, next, size, sum, state))
            return false;
        entries = std::move(next);
        bytes = size;
        fees = sum;
        return true;
    }
};

// The persistent pool is local, non-consensus metadata. Save only
// canonical transaction bytes in insertion/dependency order and the
// snapshot's tip. Fees, admission flags and coin views are never trusted
// or persisted. The source tip may be historical after an interrupted
// chain update; every restored entry is rechecked against current coins.
inline const std::string& MempoolKey()
{
    static const std::string key("abyte_development_mempool_v1");
    return key;
}

constexpr size_t MEMPOOL_RECORD_MAX = 2 * DEVELOPMENT_MEMPOOL_MAX_BYTES +
    9 * DEVELOPMENT_MEMPOOL_MAX_TXS + 64;

struct SavedMempool {
    uint256 tip;
    std::vector<std::string> transactions;
};

inline bool EncodeMempoolRecord(const SavedMempool& saved, D::DiskEnvelope& encoded)
{
    encoded = {};
    if (saved.tip.IsNull()) return false;
    try {
        DecodeRelayTransactions(saved.transactions);
        CDataStream stream(SER_DISK, CLIENT_VERSION);
        const uint8_t version = 1;
        stream << version << saved.tip << saved.transactions;
        if (stream.size() > MEMPOOL_RECORD_MAX) return false;
        encoded.payload.assign(stream.begin(), stream.end());
        encoded.digest = ::Hash(encoded.payload.begin(), encoded.payload.end());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool DecodeMempoolRecord(const D::DiskEnvelope& encoded, SavedMempool& saved)
{
    saved = {};
    if (encoded.payload.empty() || encoded.payload.size() > MEMPOOL_RECORD_MAX ||
        encoded.digest.IsNull() ||
        ::Hash(encoded.payload.begin(), encoded.payload.end()) != encoded.digest)
        return false;
    try {
        CDataStream stream(encoded.payload, SER_DISK, CLIENT_VERSION);
        uint8_t version;
        SavedMempool candidate;
        stream >> version >> candidate.tip;
        if (version != 1 || candidate.tip.IsNull()) return false;
        const auto count = ReadCompactSize(stream);
        if (count > DEVELOPMENT_MEMPOOL_MAX_TXS) return false;
        size_t total = 0;
        for (size_t i = 0; i < count; ++i) {
            const auto size = ReadCompactSize(stream);
            if (!size || size % 2 || size > 2 * DEVELOPMENT_MEMPOOL_MAX_TX_BYTES ||
                size > 2 * DEVELOPMENT_MEMPOOL_MAX_BYTES - total || size > stream.size())
                return false;
            std::string hex(size, '\0');
            stream.read(&hex[0], size);
            total += size;
            candidate.transactions.push_back(std::move(hex));
        }
        D::DiskEnvelope canonical;
        if (!stream.empty() || !EncodeMempoolRecord(candidate, canonical) ||
            canonical.payload != encoded.payload || canonical.digest != encoded.digest)
            return false;
        saved = std::move(candidate);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool CommittedMempoolContext(CEvoDB& db, const uint256& tip)
{
    uint256 committed;
    return !tip.IsNull() && db.GetCurTransaction().IsClean() &&
        db.GetMemoryUsage() == 0 && db.GetRawDB().Read(D::TipKey(), committed) &&
        committed == tip;
}

// Single synchronous metadata write. Only call after the authoritative
// chain and coin store have completed their update. An interrupted
// publication can leave an older snapshot; restoration never assumes
// the snapshot tip is the active tip.
inline bool SaveMempool(CEvoDB& db, const DevelopmentMempool& pool)
{
    if (!CommittedMempoolContext(db, pool.Tip())) return false;
    D::DiskEnvelope encoded;
    if (!EncodeMempoolRecord({pool.Tip(), pool.ExportTransactions()}, encoded))
        return false;
    return db.GetRawDB().Write(MempoolKey(), encoded, true);
}

struct MempoolRestore {
    bool found{false};
    bool staleTip{false};
    size_t restored{0};
    size_t confirmed{0};
    size_t rejected{0};
};

// Read the exact raw record, including envelope framing. Unlike the
// generic typed DB read, reject trailing bytes and bound the envelope
// payload before decoding. Corruption fails closed, without overwriting
// the saved record or changing the caller's current pool.
inline bool LoadMempool(CEvoDB& db, const Consensus::Params& params, CBlockIndex& parent,
                        CCoinsView& chain, const std::set<uint256>& confirmed,
                        DevelopmentMempool& out, MempoolRestore& report,
                        CValidationState& state)
{
    report = {};
    if (!D::IndexShape(parent) || !CommittedMempoolContext(db, parent.GetBlockHash()))
        return state.Error("AustraByte mempool requires committed active chain");
    DevelopmentMempool candidate;
    if (!candidate.Revalidate(params, parent, chain, confirmed, state)) return false;
    MempoolRestore counts;
    if (db.GetRawDB().Exists(MempoolKey())) {
        CDataStream raw(SER_DISK, CLIENT_VERSION);
        D::DiskEnvelope encoded;
        SavedMempool saved;
        try {
            if (!db.GetRawDB().ReadDataStream(MempoolKey(), raw) ||
                raw.size() > MEMPOOL_RECORD_MAX + 41)
                return state.Error("AustraByte saved mempool record unreadable or oversized");
            const auto size = ReadCompactSize(raw);
            if (!size || size > MEMPOOL_RECORD_MAX || raw.size() != size + 32)
                return state.Error("AustraByte saved mempool envelope invalid");
            encoded.payload.resize(size);
            raw.read(reinterpret_cast<char*>(encoded.payload.data()), size);
            raw >> encoded.digest;
            if (!raw.empty() || !DecodeMempoolRecord(encoded, saved))
                return state.Error("AustraByte saved mempool checksum or format invalid");
        } catch (const std::exception&) {
            return state.Error("AustraByte saved mempool record malformed");
        }
        counts.found = true;
        counts.staleTip = saved.tip != parent.GetBlockHash();
        RelayImport imported;
        const auto decoded = DecodeRelayTransactions(saved.transactions);
        if (!candidate.Import(params, parent, chain, confirmed, decoded, imported, state))
            return false;
        counts.restored = imported.accepted;
        counts.confirmed = imported.known;
        counts.rejected = imported.rejected;
    }
    out = std::move(candidate);
    report = counts;
    return true;
}

} // namespace Development
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_MEMPOOL_H

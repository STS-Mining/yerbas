// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_STARTUP_H
#define AUSTRABYTE_NATIVE_STARTUP_H

#include "consensus/austrabyte_native_connect.h"
#include <limits>

namespace AustrabyteConsensus {
namespace Development {

// Only used under an explicitly isolated, caller-owned directory. No
// default datadir lookup, network selection, directory deletion or wipe.
inline fs::path CoinGenerationPath(const fs::path& root, uint64_t generation)
{
    return root / ("abyte-coins-" + std::to_string(generation));
}

inline const std::string& ActiveCoinGenerationKey()
{
    static const std::string key("abyte_active_coin_generation_v1");
    return key;
}

// Read the committed selection, not an uncommitted transaction. Generation
// zero is the initial layout. An absent marker is not an invitation to
// choose the highest-numbered directory on disk.
inline bool ReadActiveCoinGeneration(CEvoDB& db, uint64_t& generation)
{
    generation = 0;
    auto& raw = db.GetRawDB();
    if (!raw.Exists(ActiveCoinGenerationKey())) return true;
    return raw.Read(ActiveCoinGenerationKey(), generation);
}

class StartupCoinsDB : public CCoinsViewDB {
public:
    using CCoinsViewDB::CCoinsViewDB;
    bool SyncForPublication() { return db.Sync(); }
};

struct OpenedChainstate {
    StoredHistory history;
    std::unique_ptr<CCoinsViewDB> coins;
    uint64_t generation{0};
    bool recovered{false};
};

// Caller must own the root and hold its exclusive process lock for the
// entire lifetime of the open stores. The root and EvoDB belong to the
// SAME isolated development node. This helper is not a datadir initializer
// or a public-network activation path. Never pass inherited node stores.
// Replay on every open so even a matching tip or a partially persisted
// generation cannot bypass verification.
inline bool OpenRecoveredChainstate(CEvoDB& source, const fs::path& root,
                                    const Coinbase::Script& testFund, int64_t now,
                                    size_t maxBlocks, OpenedChainstate& out,
                                    CValidationState& state)
{
    out = {};
    try {
        if (!source.GetCurTransaction().IsClean() || source.GetMemoryUsage() != 0)
            return state.Error("AustraByte startup requires committed state");
        if (root.empty() || !fs::is_directory(fs::symlink_status(root)))
            return state.Error("AustraByte startup root must be an existing isolated directory");

        uint256 committedTip, visibleTip;
        if (!source.GetRawDB().Read(D::TipKey(), committedTip) ||
            committedTip.IsNull() || !source.Read(D::TipKey(), visibleTip) ||
            visibleTip != committedTip)
            return state.Error("AustraByte startup committed tip unavailable");
        uint64_t selected;
        if (!ReadActiveCoinGeneration(source, selected))
            return state.Error("AustraByte startup generation marker invalid");
        const auto oldPath = CoinGenerationPath(root, selected);
        const auto oldStatus = fs::symlink_status(oldPath);
        std::unique_ptr<CCoinsViewDB> existing;
        if (fs::exists(oldStatus)) {
            if (!fs::is_directory(oldStatus))
                return state.Error("AustraByte selected coin path is not a directory");
            existing = std::make_unique<CCoinsViewDB>(oldPath, 1 << 20, false, false);
        } else {
            // A missing selected generation is recoverable from complete
            // committed block history. Do not recreate its original path.
            existing = std::make_unique<CCoinsViewDB>(fs::path(), 1 << 20, true, false);
        }

        PreparedRecovery prepared;
        if (!PrepareRecovery(source, testFund, *existing, now, maxBlocks, prepared, state))
            return false;
        if (prepared.history.empty() || prepared.history.back()->hash != committedTip)
            return state.Error("AustraByte startup replay tip mismatch");
        if (!prepared.needsReplacement) {
            out.history = std::move(prepared.history);
            out.coins = std::move(existing);
            out.generation = selected;
            return true;
        }

        // Bounded allocation of a fresh generation. Never open or reuse
        // abandoned scratch directories, even if they contain valid coins.
        uint64_t next = selected;
        fs::path freshPath;
        for (unsigned int attempt = 0; attempt < 64; ++attempt) {
            if (next == std::numeric_limits<uint64_t>::max())
                return state.Error("AustraByte startup generation limit");
            const auto candidate = CoinGenerationPath(root, ++next);
            if (fs::exists(fs::symlink_status(candidate))) continue;
            if (!fs::create_directory(candidate))
                return state.Error("AustraByte startup cannot allocate fresh generation");
            freshPath = candidate;
            break;
        }
        if (freshPath.empty())
            return state.Error("AustraByte startup too many abandoned generations");
        {
            StartupCoinsDB fresh(freshPath, 1 << 20, false, false);
            if (!WriteRecoveryToFreshCoins(prepared, fresh, state) ||
                !fresh.SyncForPublication())
                return state.Error("AustraByte startup fresh database write failed");
        }

        // Close and reopen before publishing. If anything fails, preserve
        // both the old generation and the unpublished scratch directory.
        auto verified = std::make_unique<CCoinsViewDB>(freshPath, 1 << 20, false, false);
        if (!SameCoinDatabase(*prepared.coins, *verified))
            return state.Error("AustraByte startup reopened generation disagrees");
        D::StoredState stored;
        if (!D::ReadTip(source, prepared.history.back()->index, *verified, true, stored))
            return state.Error("AustraByte startup reopened state inconsistent");

        uint64_t stillSelected;
        uint256 stillCommitted;
        if (!source.GetCurTransaction().IsClean() || source.GetMemoryUsage() != 0 ||
            !ReadActiveCoinGeneration(source, stillSelected) || stillSelected != selected ||
            !source.GetRawDB().Read(D::TipKey(), stillCommitted) || stillCommitted != committedTip)
            return state.Error("AustraByte startup source changed before publication");
        // No pending EvoDB writes: publish only this local selection key
        // using a synchronous LevelDB write. Do not touch the consensus tip.
        if (!source.GetRawDB().Write(ActiveCoinGenerationKey(), next, true))
            return state.Error("AustraByte startup generation publication failed");
        out.history = std::move(prepared.history);
        out.coins = std::move(verified);
        out.generation = next;
        out.recovered = true;
        return true;
    } catch (const std::exception& e) {
        return state.Error(std::string("AustraByte startup database error: ") + e.what());
    }
}

} // namespace Development
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_STARTUP_H

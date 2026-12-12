// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_SMARTNODE_NATIVE_H
#define AUSTRABYTE_SMARTNODE_NATIVE_H

#include "chain.h"
#include "coins.h"
#include "consensus/austrabyte_genesis.h"
#include "consensus/austrabyte_smartnodes.h"
#include "evo/deterministicmns.h"
#include "evo/evodb.h"

namespace AustrabyteConsensus {
namespace Smartnodes {
inline Hash HashBytes(const uint256& value)
{
    Hash out{};
    std::copy(value.begin(), value.end(), out.begin());
    return out;
}

// Offline adapter. The caller must establish complete, validated parent state
// before setting either authentication flag. Matching identifiers alone are
// NOT a proof that a deterministic-list snapshot or coin view is complete.
inline bool MakeParentSnapshot(const CBlockIndex& parent, const CDeterministicMNList& list,
                               const CCoinsView& view, bool listAuthenticated,
                               bool coinsAuthenticated, Snapshot& result)
{
    result = {};
    const uint256 hash = parent.GetBlockHash();
    if (!listAuthenticated || !coinsAuthenticated || hash.IsNull() || parent.nHeight < 0 ||
        list.GetBlockHash() != hash || list.GetHeight() != parent.nHeight ||
        view.GetBestBlock() != hash) return false;
    Snapshot s{HashBytes(hash), parent.nHeight, false, {}};
    bool valid = true;
    // Iterate all nodes without invoking the inherited active-tip eligibility
    // filter or its eleven-node reward gate.
    list.ForEachMN(false, [&](const CDeterministicMNCPtr& dmn) {
        if (!valid || !dmn || !dmn->pdmnState) {
            valid = false;
            return;
        }
        const auto& state = *dmn->pdmnState;
        Coin coin;
        const bool found = view.GetCoin(dmn->collateralOutpoint, coin);
        if (found && coin.IsSpent()) {
            valid = false;
            return;
        }
        s.nodes.push_back({
            HashBytes(dmn->proTxHash), HashBytes(dmn->collateralOutpoint.hash),
            dmn->collateralOutpoint.n, state.nRegisteredHeight, state.nLastPaidHeight,
            state.nPoSeRevivedHeight, state.nPoSeBanHeight != -1, state.nCollateralAmount,
            found ? CoinState::Unspent : CoinState::Spent,
            found ? coin.out.nValue : 0, found ? static_cast<int64_t>(coin.nHeight) : 0,
            Script(state.scriptPayout.begin(), state.scriptPayout.end()), dmn->nOperatorReward
        });
    });
    if (!valid || s.nodes.size() != list.GetAllMNsCount()) return false;
    s.complete = true;
    result = std::move(s);
    return true;
}

// Versioned record, separate DB namespace, keyed by the exact block hash.
// Store alongside deterministic-list updates in the existing EvoDB block
// transaction, after successful full block validation, never during fJustCheck.
struct DiskRewardRecord {
    uint8_t version{1};
    uint256 parent;
    int64_t height{0};
    int64_t firstPaidHeight{0};

    ADD_SERIALIZE_METHODS;
    template <typename Stream, typename Operation>
    inline void SerializationOp(Stream& s, Operation ser_action)
    {
        READWRITE(version);
        READWRITE(parent);
        READWRITE(height);
        READWRITE(firstPaidHeight);
    }
};

inline std::pair<std::string, uint256> RewardRecordKey(const uint256& hash)
{
    return std::make_pair(std::string("abyte_reward_v1"), hash);
}

inline bool ReadRewardRecord(CEvoDB& db, const CBlockIndex& index, Record& result)
{
    result = {};
    const auto hash = index.GetBlockHash();
    if (hash.IsNull() || index.nHeight < 0) return false;
    if (index.nHeight == 0) {
        if (index.pprev || hash.GetHex() != DEVELOPMENT_GENESIS_BLOCK_ID) return false;
        result = {HashBytes(hash), {}, 0, 0};
        return true;
    }
    if (!index.pprev || index.pprev->nHeight != index.nHeight - 1 ||
        index.pprev->GetBlockHash().IsNull()) return false;
    DiskRewardRecord disk;
    if (!db.Read(RewardRecordKey(hash), disk) || disk.version != 1 ||
        disk.parent != index.pprev->GetBlockHash() || disk.height != index.nHeight)
        return false;
    const Record r{HashBytes(hash), HashBytes(disk.parent), disk.height, disk.firstPaidHeight};
    if (!ValidRecord(r)) return false;
    result = r;
    return true;
}

// Must be called with the caller's block transaction/validation locks held.
// This does not commit the DB; the existing block transaction owns rollback.
// Previously validated records can remain on disconnect, keyed by their hash.
inline bool StageRewardRecord(CEvoDB& db, const CBlockIndex& index, const ValidatedReward& reward)
{
    if (index.nHeight <= 0 || !index.pprev || index.GetBlockHash().IsNull()) return false;
    const auto& r = reward.record;
    Record prev{};
    if (!ReadRewardRecord(db, *index.pprev, prev) || !Extends(prev, r) ||
        r.block != HashBytes(index.GetBlockHash()) || r.height != index.nHeight) return false;
    if (r.firstPaidHeight == r.height && reward.paidNode == Hash{}) return false;
    if (reward.paidNode != Hash{} && (!r.firstPaidHeight ||
        ScheduledAllocation(r.height).smartnode <= 0)) return false;
    const auto key = RewardRecordKey(index.GetBlockHash());
    if (db.Exists(key)) {
        Record existing{};
        return ReadRewardRecord(db, index, existing) && existing.firstPaidHeight == r.firstPaidHeight;
    }
    DiskRewardRecord disk;
    disk.parent = index.pprev->GetBlockHash();
    disk.height = r.height;
    disk.firstPaidHeight = r.firstPaidHeight;
    db.Write(key, disk);
    return true;
}
} // namespace Smartnodes
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_SMARTNODE_NATIVE_H

// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_STATE_H
#define AUSTRABYTE_NATIVE_STATE_H

#include "consensus/austrabyte_native_registration.h"
#include "clientversion.h"
#include "hash.h"
#include "streams.h"

namespace AustrabyteConsensus {
namespace Smartnodes {
namespace Persistence {

// Development storage: a canonical full list at every validated block.
// This deliberately favors straightforward recovery over disk efficiency.
// This local checksum is corruption detection, NOT a network state proof.
struct DiskEnvelope {
    std::vector<unsigned char> payload;
    uint256 digest;

    ADD_SERIALIZE_METHODS;
    template <typename Stream, typename Operation>
    void SerializationOp(Stream& s, Operation ser_action)
    {
        READWRITE(payload);
        READWRITE(digest);
    }
};

struct StoredState {
    CDeterministicMNList list;
    ValidatedReward reward{};
    uint256 digest;
    uint256 previousDigest;
};

inline std::pair<std::string, uint256> StateKey(const uint256& hash)
{
    return std::make_pair(std::string("abyte_state_v1"), hash);
}

inline const std::string& TipKey()
{
    static const std::string key("abyte_state_tip_v1");
    return key;
}

inline bool IndexShape(const CBlockIndex& index)
{
    return index.phashBlock && !index.GetBlockHash().IsNull() && index.nHeight >= 0 &&
        (index.nHeight == 0 ?
            !index.pprev && index.GetBlockHash().GetHex() == DEVELOPMENT_GENESIS_BLOCK_ID :
            index.pprev && index.pprev->phashBlock && index.pprev->nHeight == index.nHeight - 1 &&
            !index.pprev->GetBlockHash().IsNull() && index.pprev->GetBlockHash() != index.GetBlockHash());
}

// Check unique properties before invoking native AddMN (which asserts on
// duplicate IDs/properties). Validate stored state independently of the
// inherited active-chain filters, including before reward activation.
inline bool AddCheckedNode(CDeterministicMNList& list, const CDeterministicMNCPtr& node,
                           const Record& reward, std::set<uint256>& properties)
{
    if (!node || !node->pdmnState || node->proTxHash.IsNull() || list.HasMN(node->proTxHash) ||
        node->internalId >= list.GetTotalRegisteredCount() || list.GetMNByInternalId(node->internalId) ||
        node->collateralOutpoint.hash.IsNull() ||
        node->collateralOutpoint.n == std::numeric_limits<uint32_t>::max() ||
        node->nOperatorReward != 0) return false;
    const auto& st = *node->pdmnState;
    const auto& op = st.pubKeyOperator.Get();
    const bool banned = st.nPoSeBanHeight != -1;
    if (st.nRegisteredHeight <= 0 || st.nRegisteredHeight > reward.height ||
        !RegistrationAmount(st.nRegisteredHeight, st.nCollateralAmount) ||
        st.nLastPaidHeight < 0 || st.nLastPaidHeight > reward.height ||
        (st.nLastPaidHeight && (!reward.firstPaidHeight || st.nLastPaidHeight < reward.firstPaidHeight ||
                                 st.nLastPaidHeight < st.nRegisteredHeight)) ||
        (st.nPoSeRevivedHeight != -1 && (st.nPoSeRevivedHeight < st.nRegisteredHeight ||
                                        st.nPoSeRevivedHeight > reward.height)) ||
        (banned && (st.nPoSeBanHeight < st.nRegisteredHeight || st.nPoSeBanHeight > reward.height)) ||
        st.nPoSePenalty < 0 || st.nRevocationReason > CProUpRevTx::REASON_LAST ||
        st.keyIDOwner.IsNull() || st.keyIDVoting.IsNull() || !st.scriptOperatorPayout.empty() ||
        (!st.scriptPayout.IsPayToPublicKeyHash() && !st.scriptPayout.IsPayToScriptHash()) ||
        (!banned && (!op.IsValid() || st.addr == CService())) ||
        (st.addr != CService() && (!st.addr.IsValid() || !st.addr.GetPort() ||
                                   (!st.addr.IsIPv4() && !st.addr.IsIPv6()))))
        return false;
    CTxDestination payout;
    if (!ExtractDestination(st.scriptPayout, payout) || payout == CTxDestination(st.keyIDOwner) ||
        payout == CTxDestination(st.keyIDVoting)) return false;

    // Hash all unique properties using the native list's key representation.
    // Even a cross-property collision must not reach an assertion.
    if (!properties.insert(::SerializeHash(node->collateralOutpoint)).second ||
        !properties.insert(::SerializeHash(st.keyIDOwner)).second ||
        (st.addr != CService() && !properties.insert(::SerializeHash(st.addr)).second) ||
        (op.IsValid() && !properties.insert(::SerializeHash(st.pubKeyOperator)).second))
        return false;
    list.AddMN(node);
    return true;
}

inline bool Encode(const CDeterministicMNList& list, const ValidatedReward& reward,
                   const uint256& previousDigest, DiskEnvelope& encoded)
{
    encoded = {};
    if (!ValidRecord(reward.record) || list.GetHeight() != reward.record.height ||
        HashBytes(list.GetBlockHash()) != reward.record.block ||
        list.GetAllMNsCount() > list.GetTotalRegisteredCount() ||
        (reward.record.height == 0 && (list.GetTotalRegisteredCount() || !previousDigest.IsNull())) ||
        (reward.record.height > 0 && previousDigest.IsNull())) return false;
    std::vector<CDeterministicMNCPtr> nodes;
    list.ForEachMN(false, [&](const CDeterministicMNCPtr& n) { nodes.push_back(n); });
    if (std::any_of(nodes.begin(), nodes.end(), [](const CDeterministicMNCPtr& n) {
            return !n || !n->pdmnState;
        })) return false;
    std::sort(nodes.begin(), nodes.end(), [](const CDeterministicMNCPtr& a, const CDeterministicMNCPtr& b) {
        return a->proTxHash < b->proTxHash;
    });
    CDeterministicMNList checked(list.GetBlockHash(), list.GetHeight(), list.GetTotalRegisteredCount());
    std::set<uint256> properties;
    try {
        CDataStream stream(SER_DISK, CLIENT_VERSION);
        const uint8_t version = 1;
        uint256 parent, paid;
        std::copy(reward.record.parent.begin(), reward.record.parent.end(), parent.begin());
        std::copy(reward.paidNode.begin(), reward.paidNode.end(), paid.begin());
        stream << version << list.GetBlockHash() << parent << list.GetHeight()
               << reward.record.firstPaidHeight << paid << previousDigest << list.GetTotalRegisteredCount();
        WriteCompactSize(stream, nodes.size());
        for (const auto& node : nodes) {
            if (!AddCheckedNode(checked, node, reward.record, properties)) return false;
            stream << *node;
        }
        if (stream.size() > MAX_SIZE) return false;
        encoded.payload.assign(stream.begin(), stream.end());
        encoded.digest = ::Hash(encoded.payload.begin(), encoded.payload.end());
    } catch (const std::exception&) {
        encoded = {};
        return false;
    }
    return true;
}

inline bool Decode(const DiskEnvelope& encoded, const CBlockIndex& index, StoredState& out)
{
    out = {};
    if (!IndexShape(index) || encoded.payload.empty() || encoded.payload.size() > MAX_SIZE ||
        encoded.digest.IsNull() || ::Hash(encoded.payload.begin(), encoded.payload.end()) != encoded.digest)
        return false;
    try {
        CDataStream stream(encoded.payload, SER_DISK, CLIENT_VERSION);
        uint8_t version;
        uint256 hash, parent, paid, previous;
        int height;
        int64_t firstPaid;
        uint32_t total;
        stream >> version >> hash >> parent >> height >> firstPaid >> paid >> previous >> total;
        if (version != 1 || hash != index.GetBlockHash() || height != index.nHeight ||
            parent != (index.pprev ? index.pprev->GetBlockHash() : uint256()) ||
            (height == 0 ? (!previous.IsNull() || total != 0) : previous.IsNull()))
            return false;
        ValidatedReward reward{{HashBytes(hash), HashBytes(parent), height, firstPaid}, HashBytes(paid)};
        if (!ValidRecord(reward.record) ||
            (firstPaid == height && height != 0 && paid.IsNull()) ||
            (!paid.IsNull() && (!firstPaid || ScheduledAllocation(height).smartnode <= 0)))
            return false;
        const auto count = ReadCompactSize(stream);
        if (count > total || count > stream.size()) return false;
        CDeterministicMNList list(hash, height, total);
        std::set<uint256> properties;
        uint256 last;
        for (uint64_t i = 0; i < count; ++i) {
            auto node = std::make_shared<CDeterministicMN>(deserialize, stream);
            if ((i && !(last < node->proTxHash)) || !AddCheckedNode(list, node, reward.record, properties))
                return false;
            last = node->proTxHash;
        }
        if (!stream.empty()) return false;
        const auto paidNode = list.GetMN(paid);
        if (!paid.IsNull() && paidNode && paidNode->pdmnState->nLastPaidHeight != height) return false;
        // Only the actually paid surviving node may have a new last-paid height.
        bool coherent = true;
        list.ForEachMN(false, [&](const CDeterministicMNCPtr& node) {
            if (node->pdmnState->nLastPaidHeight == height && height > 0 && node->proTxHash != paid)
                coherent = false;
        });
        if (!coherent) return false;
        // Re-encode to reject noncanonical serialized state, including malformed
        // lazy BLS objects which decode to the default invalid operator key.
        DiskEnvelope canonical;
        if (!Encode(list, reward, previous, canonical) || canonical.payload != encoded.payload)
            return false;
        out = {std::move(list), reward, encoded.digest, previous};
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The only implicit state is the exact pinned zero-premine genesis.
// Every later block, even one with no Smartnodes, must have a record.
inline bool ReadOne(CEvoDB& db, const CBlockIndex& index, StoredState& out)
{
    out = {};
    if (!IndexShape(index)) return false;
    DiskEnvelope encoded;
    if (index.nHeight == 0) {
        if (db.Exists(StateKey(index.GetBlockHash())) || db.Exists(RewardRecordKey(index.GetBlockHash())))
            return false;
        CDeterministicMNList empty(index.GetBlockHash(), 0, 0);
        ValidatedReward reward{{HashBytes(index.GetBlockHash()), {}, 0, 0}, {}};
        if (!Encode(empty, reward, uint256(), encoded)) return false;
    } else if (!db.Read(StateKey(index.GetBlockHash()), encoded)) {
        return false;
    }
    StoredState loaded;
    Record history{};
    if (!Decode(encoded, index, loaded) || !ReadRewardRecord(db, index, history) ||
        history.firstPaidHeight != loaded.reward.record.firstPaidHeight)
        return false;
    out = std::move(loaded);
    return true;
}

inline bool ReadState(CEvoDB& db, const CBlockIndex& index, StoredState& out)
{
    out = {};
    StoredState state;
    if (!ReadOne(db, index, state)) return false;
    if (index.nHeight > 0) {
        StoredState parent;
        if (!ReadOne(db, *index.pprev, parent) || state.previousDigest != parent.digest ||
            !Extends(parent.reward.record, state.reward.record))
            return false;
    }
    out = std::move(state);
    return true;
}

// Startup/reindex audit of the complete stored ancestor sequence. This
// detects missing records and broken links, not maliciously rewritten
// databases or an invalid chain. Full block replay remains authoritative.
inline bool AuditAncestry(CEvoDB& db, const CBlockIndex& tip)
{
    const CBlockIndex* index = &tip;
    StoredState current;
    if (!ReadOne(db, *index, current)) return false;
    while (index->nHeight > 0) {
        const auto* prev = index->pprev;
        StoredState parent;
        if (!prev || !ReadOne(db, *prev, parent) || current.previousDigest != parent.digest ||
            !Extends(parent.reward.record, current.reward.record)) return false;
        current = std::move(parent);
        index = prev;
    }
    return true;
}

// Verify actual UTXOs against every surviving registration, including banned
// or expired entries. No fallback to an empty list on a missing record.
inline bool CheckCoins(const CBlockIndex& index, const CDeterministicMNList& list,
                       const CCoinsView& coins, bool authenticated)
{
    if (!authenticated || !IndexShape(index) || coins.GetBestBlock() != index.GetBlockHash() ||
        list.GetBlockHash() != index.GetBlockHash() || list.GetHeight() != index.nHeight)
        return false;
    bool valid = true;
    list.ForEachMN(false, [&](const CDeterministicMNCPtr& node) {
        Coin coin;
        if (!node || !node->pdmnState || !coins.GetCoin(node->collateralOutpoint, coin) ||
            coin.IsSpent() || coin.out.nValue != node->pdmnState->nCollateralAmount ||
            coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(node->pdmnState->nRegisteredHeight) ||
            coin.out.scriptPubKey.IsUnspendable() || coin.out.scriptPubKey.IsAssetScript()) {
            valid = false;
            return;
        }
        CTxDestination dest;
        if (!ExtractDestination(coin.out.scriptPubKey, dest) ||
            dest == CTxDestination(node->pdmnState->keyIDOwner) ||
            dest == CTxDestination(node->pdmnState->keyIDVoting))
            valid = false;
    });
    return valid;
}

inline bool ReadTip(CEvoDB& db, const CBlockIndex& index, const CCoinsView& coins,
                    bool authenticated, StoredState& out)
{
    out = {};
    uint256 tip;
    StoredState state;
    if (!IndexShape(index) || !db.Read(TipKey(), tip) || tip != index.GetBlockHash() ||
        !ReadState(db, index, state) || !CheckCoins(index, state.list, coins, authenticated))
        return false;
    out = std::move(state);
    return true;
}

// All Stage* methods require external chain locks and an open CEvoDB
// transaction. Caller must roll back on failure/exception; never commit
// if other block checks or the corresponding UTXO update fail.
inline bool StageGenesis(CEvoDB& db, const Consensus::Params& params,
                         const CBlockIndex& index, const CCoinsView& coins, bool authenticated)
{
    StoredState state;
    if (!Payments::IsProfile(params) || index.nHeight != 0 ||
        !ReadState(db, index, state) || !CheckCoins(index, state.list, coins, authenticated))
        return false;
    if (db.Exists(TipKey())) {
        uint256 tip;
        return db.Read(TipKey(), tip) && tip == index.GetBlockHash();
    }
    db.Write(TipKey(), index.GetBlockHash());
    return true;
}

// Derive the child list from the stored parent, not a caller-supplied child.
// Caller attests full block validity (including scripts, PoW, fees, and
// before/after coin views). This function itself is NOT full validation.
inline bool StageCandidate(CEvoDB& db, const Consensus::Params& params, const CBlockIndex& index,
                           const CBlock& block, const CCoinsView& parentCoins,
                           const CCoinsView& childCoins, bool coinsAuthenticated,
                           bool fullBlockValidated, bool justCheck, CAmount fees,
                           CAmount specialFees, StoredState& out, CValidationState& state)
{
    out = {};
    if (!Payments::IsProfile(params) || !IndexShape(index) || index.nHeight <= 0 ||
        !fullBlockValidated || index.GetBlockHash() != block.GetHash() ||
        block.hashPrevBlock != index.pprev->GetBlockHash())
        return state.Error("AustraByte state candidate not fully validated or mismatched");
    StoredState parent;
    if (!ReadTip(db, *index.pprev, parentCoins, coinsAuthenticated, parent))
        return state.Error("AustraByte stored parent state unavailable");
    CDeterministicMNList child;
    ValidatedReward reward{};
    if (!BuildCandidateSmartnodeList(params, db, *index.pprev, parent.list, parentCoins,
                                     true, coinsAuthenticated, block, fees, specialFees,
                                     child, reward, state)) return false;
    if (!CheckCoins(index, child, childCoins, coinsAuthenticated))
        return state.Error("AustraByte candidate collateral UTXO state inconsistent");
    DiskEnvelope encoded;
    StoredState checked;
    if (!Encode(child, reward, parent.digest, encoded) || !Decode(encoded, index, checked))
        return state.Error("AustraByte candidate state encoding invalid");
    const bool exists = db.Exists(StateKey(index.GetBlockHash()));
    if (exists || db.Exists(RewardRecordKey(index.GetBlockHash()))) {
        StoredState previous;
        if (!exists || !ReadState(db, index, previous) || previous.digest != checked.digest)
            return state.Error("AustraByte existing child state conflicts or is incomplete");
    }
    if (!justCheck) {
        if (!StageRewardRecord(db, index, reward))
            return state.Error("AustraByte reward record staging failed");
        if (!exists) db.Write(StateKey(index.GetBlockHash()), encoded);
        db.Write(TipKey(), index.GetBlockHash());
    }
    out = std::move(checked);
    return true;
}

// Move the active marker back only after the caller has validated restored
// parent coins. Keep both branch records so reconnect must reproduce them.
inline bool StageDisconnect(CEvoDB& db, const Consensus::Params& params, const CBlockIndex& index,
                            const CCoinsView& restoredParentCoins, bool authenticated)
{
    if (!Payments::IsProfile(params) || !IndexShape(index) || index.nHeight <= 0) return false;
    uint256 tip;
    StoredState child, parent;
    if (!db.Read(TipKey(), tip) || tip != index.GetBlockHash() ||
        !ReadState(db, index, child) || !ReadState(db, *index.pprev, parent) ||
        !CheckCoins(*index.pprev, parent.list, restoredParentCoins, authenticated))
        return false;
    db.Write(TipKey(), index.pprev->GetBlockHash());
    return true;
}

} // namespace Persistence
} // namespace Smartnodes
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_STATE_H

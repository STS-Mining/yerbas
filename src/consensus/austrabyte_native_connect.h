// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_CONNECT_H
#define AUSTRABYTE_NATIVE_CONNECT_H

#include "chainparams_austrabyte.h"
#include "consensus/austrabyte_native_state.h"
#include "consensus/austrabyte_native_money.h"
#include "consensus/consensus.h"
#include "consensus/merkle.h"
#include "consensus/tx_verify.h"
#include "policy/policy.h"
#include "pow.h"
#include "script/interpreter.h"
#include "txdb.h"

namespace AustrabyteConsensus {
namespace Development {
namespace D = Smartnodes::Persistence;

// Offline connection always uses the exact development profile. The only
// caller-supplied parameter is the test fund redeem script; it is NOT a
// public network configuration or a selectable daemon option.
inline Consensus::Params Parameters(const Coinbase::Script& testFund)
{
    const Network::DevelopmentChainParams profile;
    auto params = profile.GetConsensus();
    params.austrabyteFundRedeemScript = testFund;
    return params;
}

inline bool SupportedTransaction(const CTransaction& tx)
{
    if (tx.nType == TRANSACTION_NORMAL)
        return (tx.nVersion == 1 || tx.nVersion == 2) && tx.vExtraPayload.empty();
    return tx.nVersion == 3 && !tx.vExtraPayload.empty() &&
        (tx.nType == TRANSACTION_PROVIDER_REGISTER ||
         tx.nType == TRANSACTION_PROVIDER_UPDATE_SERVICE ||
         tx.nType == TRANSACTION_PROVIDER_UPDATE_REGISTRAR ||
         tx.nType == TRANSACTION_PROVIDER_UPDATE_REVOKE);
}

// Assets are not enabled in this isolated connector. Reject the actual
// opcode, not bytes inside pushed data (e.g. pubkeys/signatures).
inline bool NativeScript(const CScript& script)
{
    if (script.size() > MAX_SCRIPT_SIZE || script.IsAssetScript() || script.IsNullAsset()) return false;
    auto pc = script.begin();
    while (pc != script.end()) {
        opcodetype op;
        if (!script.GetOp(pc, op) || op == OP_YERB_ASSET) return false;
    }
    return true;
}

inline bool NativeSpend(const CScript& sig, const CScript& prev)
{
    if (!NativeScript(sig) || !NativeScript(prev)) return false;
    if (!prev.IsPayToScriptHash()) return true;
    if (!sig.IsPushOnly()) return false;
    std::vector<unsigned char> data;
    auto pc = sig.begin();
    while (pc != sig.end()) {
        opcodetype op;
        if (!sig.GetOp(pc, op, data)) return false;
    }
    if (data.empty()) return false;
    return NativeScript(CScript(data.begin(), data.end()));
}

// Use signed 64-bit arithmetic for BIP68 heights to avoid the inherited
// int addition overflow near the maximum index height.
inline bool RelativeLocks(const CTransaction& tx, const CCoinsViewCache& coins,
                          const CBlockIndex& index)
{
    if (tx.nVersion < 2) return true;
    for (const auto& in : tx.vin) {
        if (in.nSequence & CTxIn::SEQUENCE_LOCKTIME_DISABLE_FLAG) continue;
        const auto& coin = coins.AccessCoin(in.prevout);
        if (coin.IsSpent() || coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(index.nHeight))
            return false;
        const int64_t value = in.nSequence & CTxIn::SEQUENCE_LOCKTIME_MASK;
        if (in.nSequence & CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG) {
            const int target = static_cast<int>(coin.nHeight) - 1;
            const CBlockIndex* ancestor = index.pprev;
            while (ancestor && ancestor->nHeight > target) ancestor = ancestor->pprev;
            if (!ancestor || ancestor->nHeight != target ||
                index.pprev->GetMedianTimePast() < ancestor->GetMedianTimePast() +
                    (value << CTxIn::SEQUENCE_LOCKTIME_GRANULARITY)) return false;
        } else if (static_cast<int64_t>(index.nHeight) < static_cast<int64_t>(coin.nHeight) + value) {
            return false;
        }
    }
    return true;
}

inline bool CheckHeader(const CBlock& block, const CBlockIndex& index, int64_t now,
                        CValidationState& state)
{
    if (!D::IndexShape(index) || index.nHeight <= 0 || !D::IndexShape(*index.pprev) ||
        index.GetBlockHash() != block.GetHash() || index.GetBlockHeader().GetHash() != block.GetHash() ||
        block.hashPrevBlock != index.pprev->GetBlockHash() ||
        index.pprev->GetBlockHeader().GetHash() != index.pprev->GetBlockHash())
        return state.Error("AustraByte candidate index does not match its header ancestry");
    if (block.nVersion < DEVELOPMENT_GENESIS_VERSION ||
        block.GetBlockTime() <= index.pprev->GetMedianTimePast() ||
        now < 0 || (block.GetBlockTime() > now && block.GetBlockTime() - now > 7200))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-header-time-or-version");
    const Network::DevelopmentChainParams profile;
    const auto& params = profile.GetConsensus();
    if (block.nBits != GetNextWorkRequired(index.pprev, &block, params))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-difficulty");
    // Do not accept cached PoW or a caller assertion of PoW validity.
    if (!CheckProofOfWork(block.ComputeHash(), block.nBits, params))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-proof-of-work");
    return true;
}

// Genesis initializes only an already isolated empty coin view bound to the
// pinned zero-premine genesis. The caller owns the EvoDB transaction.
inline bool Initialize(CEvoDB& db, const Coinbase::Script& testFund,
                       const CBlock& block, const CBlockIndex& index,
                       const CCoinsView& coins, CValidationState& state)
{
    const auto params = Parameters(testFund);
    Coinbase::Script fund;
    if (!Payments::ResolveFund(params, fund) || !D::IndexShape(index) ||
        index.nHeight != 0 || index.GetBlockHeader().GetHash() != index.GetBlockHash() ||
        !Payments::CheckMandatory(params, block, 0, state))
        return state.Error("AustraByte isolated genesis or test fund unresolved");
    if (block.ComputeHash().GetHex() != DEVELOPMENT_GENESIS_POW_HASH ||
        !CheckProofOfWork(block.ComputeHash(), block.nBits, params) ||
        coins.GetBestBlock() != index.GetBlockHash() ||
        coins.HaveCoin(COutPoint(block.vtx[0]->GetHash(), 0)))
        return state.Error("AustraByte isolated genesis proof or coin view inconsistent");
    return D::StageGenesis(db, params, index, coins, true) ||
           state.Error("AustraByte isolated genesis staging failed");
}

// Trusted, local development undo only. The checksum detects accidental
// damage and binds the record to a particular block and parent; it is not
// an authentication mechanism or a durable undo-file format.
struct BodyUndo {
    uint256 blockHash;
    uint256 parentHash;
    std::vector<std::vector<Coin>> spent;
    uint256 digest;
};

inline uint256 UndoDigest(const BodyUndo& undo)
{
    CHashWriter writer(SER_GETHASH, PROTOCOL_VERSION);
    writer << undo.blockHash << undo.parentHash << undo.spent;
    return writer.GetHash();
}

inline bool CheckUndoShape(const CBlock& block, const CBlockIndex& index,
                           const BodyUndo& undo, CValidationState& state)
{
    if (!D::IndexShape(index) || index.nHeight <= 0 ||
        block.GetHash() != index.GetBlockHash() || block.hashPrevBlock != index.pprev->GetBlockHash() ||
        undo.blockHash != index.GetBlockHash() || undo.parentHash != index.pprev->GetBlockHash() ||
        block.vtx.empty() || block.vtx.size() > MaxBlockSize(true) ||
        undo.spent.size() != block.vtx.size())
        return state.Error("AustraByte undo block mismatch");
    std::set<uint256> txids;
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        if (!block.vtx[i] || !SupportedTransaction(*block.vtx[i]))
            return state.Error("AustraByte undo transaction type invalid");
        const auto& tx = *block.vtx[i];
        if (!txids.insert(tx.GetHash()).second || tx.IsCoinBase() != (i == 0) ||
            undo.spent[i].size() != (i == 0 ? 0 : tx.vin.size()))
            return state.Error("AustraByte undo transaction shape invalid");
        for (const auto& coin : undo.spent[i]) {
            // Check before serialization, which asserts on spent coins.
            if (coin.IsSpent() || coin.nHeight == 0 ||
                coin.nHeight > static_cast<uint32_t>(index.nHeight) ||
                coin.out.nValue < 0 || coin.out.nValue > MAX_GROSS_ISSUANCE ||
                coin.out.scriptPubKey.IsUnspendable() || !NativeScript(coin.out.scriptPubKey))
                return state.Error("AustraByte undo coin invalid");
        }
    }
    bool mutated = false;
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated ||
        UndoDigest(undo) != undo.digest)
        return state.Error("AustraByte undo checksum or merkle mismatch");
    return true;
}

// Versioned local records share the same EvoDB transaction as reward and
// smartnode state. Neither this checksum nor the database is peer evidence.
inline std::pair<std::string, uint256> UndoKey(const uint256& hash)
{
    return std::make_pair(std::string("abyte_undo_v1"), hash);
}

inline bool EncodeUndo(const CBlock& block, const CBlockIndex& index,
                       const BodyUndo& undo, D::DiskEnvelope& encoded)
{
    encoded = {};
    try {
        CValidationState state;
        if (!CheckUndoShape(block, index, undo, state)) return false;
        CDataStream stream(SER_DISK, CLIENT_VERSION);
        const uint8_t version = 1;
        stream << version << undo.blockHash << undo.parentHash << undo.spent;
        // Development storage bound, not an approved public consensus limit.
        if (stream.size() > MAX_SIZE) return false;
        encoded.payload.assign(stream.begin(), stream.end());
        encoded.digest = ::Hash(encoded.payload.begin(), encoded.payload.end());
        return true;
    } catch (const std::exception&) {
        encoded = {};
        return false;
    }
}

inline bool DecodeUndo(const CBlock& block, const CBlockIndex& index,
                       const D::DiskEnvelope& encoded, BodyUndo& out)
{
    out = {};
    if (!D::IndexShape(index) || index.nHeight <= 0 ||
        index.GetBlockHash() != block.GetHash() ||
        block.hashPrevBlock != index.pprev->GetBlockHash() ||
        block.vtx.empty() || block.vtx.size() > MaxBlockSize(true) ||
        encoded.payload.empty() || encoded.payload.size() > MAX_SIZE ||
        encoded.digest.IsNull() ||
        ::Hash(encoded.payload.begin(), encoded.payload.end()) != encoded.digest)
        return false;
    try {
        CDataStream stream(encoded.payload, SER_DISK, CLIENT_VERSION);
        uint8_t version;
        BodyUndo undo;
        stream >> version >> undo.blockHash >> undo.parentHash;
        if (version != 1 || undo.blockHash != index.GetBlockHash() ||
            undo.parentHash != index.pprev->GetBlockHash() ||
            ReadCompactSize(stream) != block.vtx.size())
            return false;
        undo.spent.resize(block.vtx.size());
        // Check counts against the validated block before allocating.
        for (size_t i = 0; i < block.vtx.size(); ++i) {
            if (!block.vtx[i]) return false;
            const size_t count = i == 0 ? 0 : block.vtx[i]->vin.size();
            if (ReadCompactSize(stream) != count || count > stream.size()) return false;
            for (size_t n = 0; n < count; ++n) {
                Coin coin;
                stream >> coin;
                if (coin.IsSpent()) return false;
                undo.spent[i].push_back(std::move(coin));
            }
        }
        if (!stream.empty()) return false;
        undo.digest = UndoDigest(undo);
        D::DiskEnvelope canonical;
        if (!EncodeUndo(block, index, undo, canonical) ||
            canonical.payload != encoded.payload) return false;
        out = std::move(undo);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool ReadUndo(CEvoDB& db, const CBlock& block,
                     const CBlockIndex& index, BodyUndo& out)
{
    out = {};
    if (!D::IndexShape(index) || index.nHeight <= 0) return false;
    D::DiskEnvelope encoded;
    return db.Read(UndoKey(index.GetBlockHash()), encoded) &&
        DecodeUndo(block, index, encoded, out);
}

// Verify an immutable historical record against freshly derived undo.
// A missing old record requires rebuilding the disposable development
// database. Do not silently accept a partial state or overwrite a conflict.
inline bool CheckUndoForConnect(CEvoDB& db, const CBlock& block,
                                const CBlockIndex& index, const BodyUndo& undo,
                                bool known, D::DiskEnvelope& encoded)
{
    if (!EncodeUndo(block, index, undo, encoded)) return false;
    const auto key = UndoKey(index.GetBlockHash());
    if (db.Exists(key) != known) return false;
    if (!known) return true;
    D::DiskEnvelope previous;
    return db.Read(key, previous) && previous.payload == encoded.payload &&
        previous.digest == encoded.digest;
}

struct PreparedBody {
    std::unique_ptr<CCoinsViewCache> coins;
    CAmount fees{0};
    BodyUndo undo;
};

// Body-only preparation is deliberately not a block-acceptance API. It
// returns an unflushed UTXO overlay, not durable or authenticated state.
// Full Connect below adds header/PoW checks, exact reward selection,
// provider authorization and persistent child-state staging.
// Shared spend checks for the block connector and the bounded development
// mempool. Requires a structurally checked non-coinbase transaction and
// the candidate spend height/parent. Does not mutate the coin view.
inline bool CheckSpendInputs(const Consensus::Params& params, const CTransaction& tx,
                             const CBlockIndex& index, const CCoinsViewCache& view,
                             unsigned int flags, CAmount& fee, CValidationState& state)
{
    CAmount special = 0;
    if (!Consensus::CheckTxInputs(tx, state, view, index.nHeight, fee, special, true, params))
        return false;
    if (special != 0)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-fees");
    if (!RelativeLocks(tx, view, index))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-relative-lock");
    for (unsigned int n = 0; n < tx.vin.size(); ++n) {
        const auto& coin = view.AccessCoin(tx.vin[n].prevout);
        if (coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(index.nHeight) ||
            !NativeSpend(tx.vin[n].scriptSig, coin.out.scriptPubKey) ||
            !VerifyScript(tx.vin[n].scriptSig, coin.out.scriptPubKey, flags,
                          TransactionSignatureChecker(&tx, n, coin.out.nValue)))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-input-script");
    }
    return true;
}

constexpr unsigned int DEVELOPMENT_SCRIPT_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_DERSIG |
    SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY | SCRIPT_VERIFY_CHECKSEQUENCEVERIFY | SCRIPT_VERIFY_NULLDUMMY;

inline bool PrepareBody(const Consensus::Params& params, const CBlock& block,
                        const CBlockIndex& index, CCoinsViewCache& parentCoins,
                        PreparedBody& result, CValidationState& state)
{
    result = {};
    if (!Payments::IsProfile(params) || !D::IndexShape(index) || index.nHeight <= 0 ||
        block.GetHash() != index.GetBlockHash() || block.hashPrevBlock != index.pprev->GetBlockHash() ||
        parentCoins.GetBestBlock() != index.pprev->GetBlockHash())
        return state.Error("AustraByte body parent or candidate mismatch");
    if (block.vtx.empty() || block.vtx.size() > MaxBlockSize(true))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-size");
    for (const auto& tx : block.vtx)
        if (!tx || !SupportedTransaction(*tx))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-transaction-type");
    if (::GetSerializeSize(block, SER_NETWORK, PROTOCOL_VERSION) > MaxBlockSize(true))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-size");
    bool mutated = false;
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-merkle");
    if (!Payments::CheckMandatory(params, block, index.nHeight, state)) return false;
    auto view = std::make_unique<CCoinsViewCache>(static_cast<CCoinsView*>(&parentCoins));
    const unsigned int flags = DEVELOPMENT_SCRIPT_FLAGS;
    CAmount fees = 0;
    BodyUndo undo;
    undo.blockHash = block.GetHash();
    undo.parentHash = index.pprev->GetBlockHash();
    undo.spent.resize(block.vtx.size());
    uint64_t sigops = 0;
    std::set<uint256> txids;
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const auto& tx = *block.vtx[i];
        if (!txids.insert(tx.GetHash()).second || tx.IsCoinBase() != (i == 0))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-transaction");
        if (::GetSerializeSize(tx, SER_NETWORK, PROTOCOL_VERSION) > MAX_STANDARD_TX_SIZE ||
            !IsFinalTx(tx, index.nHeight, index.pprev->GetMedianTimePast()))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-transaction-size-or-finality");
        for (const auto& out : tx.vout)
            if (!NativeScript(out.scriptPubKey))
                return state.DoS(100, false, REJECT_INVALID, "bad-abyte-asset-or-output-script");
        if (!CheckTransaction(tx, state, index.nHeight, 0, false, false, params)) return false;
        // Never overwrite an unspent output of a previous transaction.
        for (size_t n = 0; n < tx.vout.size(); ++n) {
            const COutPoint out(tx.GetHash(), n);
            if (parentCoins.HaveCoin(out) || view->HaveCoin(out))
                return state.DoS(100, false, REJECT_INVALID, "bad-abyte-duplicate-utxo");
        }
        if (i != 0) {
            CAmount fee = 0;
            if (!CheckSpendInputs(params, tx, index, *view, flags, fee, state))
                return false;
            if (!CheckedMoneyAdd(fees, fee, MAX_GROSS_ISSUANCE))
                return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-fees");
        }
        sigops += GetTransactionSigOpCount(tx, *view, flags);
        if (sigops > MaxBlockSigOps(true))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-block-sigops");
        if (i != 0) {
            auto& inputs = undo.spent[i];
            inputs.reserve(tx.vin.size());
            for (const auto& in : tx.vin) {
                Coin previous;
                if (!view->SpendCoin(in.prevout, &previous) || previous.IsSpent())
                    return state.Error("AustraByte input disappeared");
                inputs.push_back(std::move(previous));
            }
        }
        for (size_t n = 0; n < tx.vout.size(); ++n)
            view->AddCoin(COutPoint(tx.GetHash(), n), Coin(tx.vout[n], index.nHeight, i == 0), false);
    }
    view->SetBestBlock(index.GetBlockHash());
    undo.digest = UndoDigest(undo);
    result.coins = std::move(view);
    result.fees = fees;
    result.undo = std::move(undo);
    return true;
}

// Reverse a validated body's effects in a private UTXO overlay, with
// transaction order reversed so intra-block spends are restored correctly.
// Caller must supply the original, trusted undo captured by PrepareBody.
// No database writes or proof-of-work acceptance occur in this helper.
inline bool PrepareDisconnectBody(const Consensus::Params& params, const CBlock& block,
                                  const CBlockIndex& index, CCoinsViewCache& childCoins,
                                  const BodyUndo& undo,
                                  std::unique_ptr<CCoinsViewCache>& result,
                                  CValidationState& state)
{
    result.reset();
    if (!Payments::IsProfile(params) || !D::IndexShape(index) ||
        childCoins.GetBestBlock() != index.GetBlockHash())
        return state.Error("AustraByte undo tip mismatch");
    if (!CheckUndoShape(block, index, undo, state)) return false;
    auto view = std::make_unique<CCoinsViewCache>(static_cast<CCoinsView*>(&childCoins));
    for (size_t i = block.vtx.size(); i-- > 0;) {
        const auto& tx = *block.vtx[i];
        for (size_t n = 0; n < tx.vout.size(); ++n) {
            const COutPoint out(tx.GetHash(), n);
            if (tx.vout[n].scriptPubKey.IsUnspendable()) {
                if (view->HaveCoin(out)) return state.Error("AustraByte undo unexpected burn output");
                continue;
            }
            const auto& coin = view->AccessCoin(out);
            if (coin.IsSpent() || coin.nHeight != static_cast<uint32_t>(index.nHeight) ||
                coin.IsCoinBase() != (i == 0) || !(coin.out == tx.vout[n]))
                return state.Error("AustraByte undo output mismatch");
            if (!view->SpendCoin(out)) return state.Error("AustraByte undo output disappeared");
        }
        if (i != 0) {
            for (size_t n = 0; n < tx.vin.size(); ++n) {
                const auto& prevout = tx.vin[n].prevout;
                if (view->HaveCoin(prevout))
                    return state.Error("AustraByte undo input already exists");
                view->AddCoin(prevout, Coin(undo.spent[i][n]), false);
            }
        }
    }
    view->SetBestBlock(index.pprev->GetBlockHash());
    // Re-run the original validation against the reconstructed parent.
    // This additionally checks maturity, scripts, reward rules and fees.
    PreparedBody replay;
    CValidationState replayState;
    if (!PrepareBody(params, block, index, *view, replay, replayState) ||
        replay.undo.digest != undo.digest)
        return state.Error("AustraByte undo forward replay failed");
    result = std::move(view);
    return true;
}

// Full validated development block storage, not the legacy blk/rev file
// format. Store height with the bytes, but recompute all index metadata.
inline std::pair<std::string, uint256> BlockKey(const uint256& hash)
{
    return std::make_pair(std::string("abyte_block_v1"), hash);
}

inline bool EncodeBlockRecord(const CBlock& block, int height, D::DiskEnvelope& encoded)
{
    encoded = {};
    if (height <= 0 || block.hashPrevBlock.IsNull() || block.vtx.empty() ||
        block.vtx.size() > MaxBlockSize(true)) return false;
    for (const auto& tx : block.vtx)
        if (!tx || !SupportedTransaction(*tx)) return false;
    bool mutated = false;
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated ||
        ::GetSerializeSize(block, SER_NETWORK, PROTOCOL_VERSION) > MaxBlockSize(true))
        return false;
    try {
        CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
        const uint8_t version = 1;
        stream << version << static_cast<int32_t>(height) << block;
        encoded.payload.assign(stream.begin(), stream.end());
        encoded.digest = ::Hash(encoded.payload.begin(), encoded.payload.end());
        return true;
    } catch (const std::exception&) {
        encoded = {};
        return false;
    }
}

inline bool DecodeBlockRecord(const uint256& hash, const D::DiskEnvelope& encoded,
                              CBlock& block, int& height)
{
    block.SetNull();
    height = -1;
    // Five bytes of format/height overhead plus bounded block bytes.
    if (hash.IsNull() || encoded.payload.size() <= 5 ||
        encoded.payload.size() > static_cast<size_t>(MaxBlockSize(true)) + 5 ||
        encoded.digest.IsNull() ||
        ::Hash(encoded.payload.begin(), encoded.payload.end()) != encoded.digest)
        return false;
    try {
        CDataStream stream(encoded.payload, SER_NETWORK, PROTOCOL_VERSION);
        uint8_t version;
        int32_t storedHeight;
        CBlock decoded;
        stream >> version >> storedHeight;
        if (version != 1 || storedHeight <= 0) return false;
        stream >> decoded;
        D::DiskEnvelope canonical;
        if (!stream.empty() || decoded.GetHash() != hash ||
            !EncodeBlockRecord(decoded, storedHeight, canonical) ||
            canonical.payload != encoded.payload) return false;
        block = std::move(decoded);
        height = storedHeight;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool ReadBlockRecord(CEvoDB& db, const uint256& hash, CBlock& block, int& height)
{
    block.SetNull();
    height = -1;
    D::DiskEnvelope encoded;
    return db.Read(BlockKey(hash), encoded) && DecodeBlockRecord(hash, encoded, block, height);
}

inline bool CheckBlockForConnect(CEvoDB& db, const CBlock& block, const CBlockIndex& index,
                                 bool known, D::DiskEnvelope& encoded)
{
    if (!D::IndexShape(index) || index.GetBlockHash() != block.GetHash() ||
        !EncodeBlockRecord(block, index.nHeight, encoded)) return false;
    const auto key = BlockKey(index.GetBlockHash());
    if (db.Exists(key) != known) return false;
    if (!known) return true;
    D::DiskEnvelope previous;
    return db.Read(key, previous) && previous.payload == encoded.payload &&
        previous.digest == encoded.digest;
}

struct ConnectedCandidate {
    PreparedBody body;
    D::StoredState state;
};

// No global Params selection, P2P/RPC, chainActive mutation or daemon
// startup. Caller must supply a complete validated parent index/UTXO view
// and hold locks/open a transaction. On false/exception roll back. Only
// after all validation succeeds may the caller commit and flush the overlay.
// The existing EvoDB and UTXO DB are NOT crash-atomically coordinated here.
inline bool Connect(CEvoDB& db, const Coinbase::Script& testFund, const CBlock& block,
                    const CBlockIndex& index, CCoinsViewCache& parentCoins, int64_t now,
                    bool justCheck, ConnectedCandidate& result, CValidationState& state)
{
    result = {};
    if (!D::IndexShape(index) || index.nHeight <= 0) return state.Error("AustraByte candidate index unresolved");
    D::StoredState stored;
    if (!D::ReadTip(db, *index.pprev, parentCoins, true, stored))
        return state.Error("AustraByte isolated parent state unavailable");
    const auto params = Parameters(testFund);
    PreparedBody body;
    if (!PrepareBody(params, block, index, parentCoins, body, state) ||
        !CheckHeader(block, index, now, state)) return false;
    const bool known = db.Exists(D::StateKey(index.GetBlockHash()));
    D::DiskEnvelope encoded, blockRecord;
    if (!CheckUndoForConnect(db, block, index, body.undo, known, encoded))
        return state.Error("AustraByte undo record missing, conflicting or invalid");
    if (!CheckBlockForConnect(db, block, index, known, blockRecord))
        return state.Error("AustraByte block record missing, conflicting or invalid");
    D::StoredState child;
    if (!D::StageCandidate(db, params, index, block, parentCoins, *body.coins,
                           true, true, justCheck, body.fees, 0, child, state)) return false;
    if (!justCheck && !known) {
        db.Write(UndoKey(index.GetBlockHash()), encoded);
        db.Write(BlockKey(index.GetBlockHash()), blockRecord);
    }
    result.body = std::move(body);
    result.state = std::move(child);
    return true;
}

// Isolated disconnect of an already validated active tip. Like Connect,
// this stages state inside the caller's transaction and returns an unflushed
// coin overlay. It does not choose a chain or coordinate durable writes.
inline bool Disconnect(CEvoDB& db, const Coinbase::Script& testFund, const CBlock& block,
                       const CBlockIndex& index, CCoinsViewCache& childCoins,
                       const BodyUndo& undo, bool justCheck,
                       std::unique_ptr<CCoinsViewCache>& result, CValidationState& state)
{
    result.reset();
    D::StoredState child, parent;
    if (!D::IndexShape(index) || index.nHeight <= 0 ||
        !D::ReadTip(db, index, childCoins, true, child) ||
        !D::ReadState(db, *index.pprev, parent) || child.previousDigest != parent.digest)
        return state.Error("AustraByte disconnect state mismatch");
    D::DiskEnvelope blockRecord;
    if (!CheckBlockForConnect(db, block, index, true, blockRecord))
        return state.Error("AustraByte disconnect block record unavailable or inconsistent");
    BodyUndo persisted;
    if (!ReadUndo(db, block, index, persisted) || persisted.digest != undo.digest ||
        !CheckUndoShape(block, index, undo, state))
        return state.Error("AustraByte disconnect undo unavailable or inconsistent");
    const auto params = Parameters(testFund);
    std::unique_ptr<CCoinsViewCache> restored;
    if (!CheckHeader(block, index, block.GetBlockTime(), state) ||
        !PrepareDisconnectBody(params, block, index, childCoins, persisted, restored, state))
        return false;
    if (!D::CheckCoins(*index.pprev, parent.list, *restored, true) ||
        (!justCheck && !D::StageDisconnect(db, params, index, *restored, true)))
        return state.Error("AustraByte disconnect parent state unavailable");
    result = std::move(restored);
    return true;
}

// Offline branch selection. Both lists are ordered from the same trusted
// fork (exclusive) toward their tips (inclusive). Undo is read from local
// validated records; an optional cached undo must agree with the record.
struct BranchBlock {
    const CBlock* block;
    const CBlockIndex* index;
    const BodyUndo* undo{nullptr};
};

struct PreparedBranch {
    std::unique_ptr<CCoinsViewCache> coins;
    std::vector<BodyUndo> undo;
    arith_uint256 activeWork;
    arith_uint256 candidateWork;
    bool switched{false};
};

// Sum work from the validated common ancestor, never using caller-supplied
// nChainWork. Equal-height or equal-work branches are not special cases.
inline bool BranchWork(const CBlockIndex& fork, const std::vector<BranchBlock>& branch,
                       int64_t now, arith_uint256& work, CValidationState& state)
{
    work = arith_uint256();
    const CBlockIndex* parent = &fork;
    for (const auto& step : branch) {
        if (!step.block || !step.index || step.index->pprev != parent ||
            !D::IndexShape(*step.index))
            return state.Error("AustraByte branch is not contiguous");
        if (!CheckHeader(*step.block, *step.index, now, state)) return false;
        const auto proof = GetBlockProof(*step.index);
        const arith_uint256 next = work + proof;
        if (proof == 0 || next <= work)
            return state.Error("AustraByte branch work overflow or invalid target");
        work = next;
        parent = step.index;
    }
    return true;
}

// Caller owns one EvoDB transaction across the entire operation. On failure
// or abandonment, roll it back and discard the overlay. On success, flush
// only the returned overlay, then commit as with Connect/Disconnect.
// No durable cross-database atomicity or live chain manager is implied.
inline bool PrepareBetterBranch(CEvoDB& db, const Coinbase::Script& testFund,
                                const CBlockIndex& fork,
                                const std::vector<BranchBlock>& active,
                                const std::vector<BranchBlock>& candidate,
                                CCoinsViewCache& activeCoins, int64_t now,
                                PreparedBranch& result, CValidationState& state)
{
    result = {};
    D::StoredState stored;
    if (!D::IndexShape(fork) || !D::ReadState(db, fork, stored))
        return state.Error("AustraByte branch fork unavailable");
    arith_uint256 activeWork, candidateWork;
    if (!BranchWork(fork, active, now, activeWork, state) ||
        !BranchWork(fork, candidate, now, candidateWork, state))
        return false;
    const auto& activeTip = active.empty() ? fork : *active.back().index;
    if (!D::ReadTip(db, activeTip, activeCoins, true, stored) ||
        !D::AuditAncestry(db, activeTip))
        return state.Error("AustraByte active branch unavailable");
    if (candidateWork <= activeWork) {
        // Header work alone does not establish body validity. Do not
        // validate or activate an equal/lower-work candidate in this call.
        result.activeWork = activeWork;
        result.candidateWork = candidateWork;
        return true;
    }
    // Load every required undo before staging any disconnect. Missing or
    // corrupt records fail closed even if the caller has an in-memory copy.
    std::vector<BodyUndo> activeUndo;
    activeUndo.reserve(active.size());
    for (const auto& step : active) {
        BodyUndo loaded;
        if (!ReadUndo(db, *step.block, *step.index, loaded))
            return state.Error("AustraByte active branch undo unavailable");
        if (step.undo && (step.undo->digest != loaded.digest ||
            !CheckUndoShape(*step.block, *step.index, *step.undo, state)))
            return state.Error("AustraByte cached undo inconsistent");
        activeUndo.push_back(std::move(loaded));
    }

    auto view = std::make_unique<CCoinsViewCache>(static_cast<CCoinsView*>(&activeCoins));
    for (size_t i = active.size(); i-- > 0;) {
        const auto& step = active[i];
        std::unique_ptr<CCoinsViewCache> restored;
        if (!Disconnect(db, testFund, *step.block, *step.index, *view,
                        activeUndo[i], false, restored, state))
            return false;
        if (!restored || !restored->Flush())
            return state.Error("AustraByte branch disconnect overlay failed");
    }
    if (!D::ReadTip(db, fork, *view, true, stored))
        return state.Error("AustraByte reconstructed fork unavailable");
    std::vector<BodyUndo> undo;
    undo.reserve(candidate.size());
    for (const auto& step : candidate) {
        ConnectedCandidate connected;
        if (!Connect(db, testFund, *step.block, *step.index, *view,
                     now, false, connected, state))
            return false;
        if (!connected.body.coins || !connected.body.coins->Flush())
            return state.Error("AustraByte branch connection overlay failed");
        undo.push_back(std::move(connected.body.undo));
    }
    if (!D::ReadTip(db, *candidate.back().index, *view, true, stored) ||
        !D::AuditAncestry(db, *candidate.back().index))
        return state.Error("AustraByte new branch state unavailable");
    result.coins = std::move(view);
    result.undo = std::move(undo);
    result.activeWork = activeWork;
    result.candidateWork = candidateWork;
    result.switched = true;
    return true;
}

// Owning entries keep hash and ancestor pointers stable across vector
// growth/moves. These indexes belong only to the isolated development
// connector, not chainActive or the legacy on-disk index.
struct StoredBlock {
    CBlock block;
    uint256 hash;
    CBlockIndex index;
    BodyUndo undo;
    int height{-1};
};
using StoredHistory = std::vector<std::unique_ptr<StoredBlock>>;

// Read a bounded historical path, starting at its hash and walking back to
// the exact genesis. Rebuild indexes and work forwards, rather than trusting
// stored height/work flags. Records are trusted local derived state; this
// audits headers, checksums, undo and reward ancestry, NOT a full UTXO replay.
inline bool LoadStoredHistory(CEvoDB& db, const Coinbase::Script& testFund,
                              const uint256& tip, int64_t now, size_t maxBlocks,
                              StoredHistory& out, CValidationState& state)
{
    out.clear();
    if (tip.IsNull() || maxBlocks == 0)
        return state.Error("AustraByte stored history request invalid");
    const auto genesis = BuildDevelopmentGenesis();
    const auto genesisHash = genesis.GetHash();
    if (db.Exists(BlockKey(genesisHash)) || db.Exists(UndoKey(genesisHash)))
        return state.Error("AustraByte unexpected genesis block or undo record");
    StoredHistory history;
    std::set<uint256> seen;
    uint256 cursor = tip;
    while (cursor != genesisHash) {
        // maxBlocks includes genesis. Reject cycles and partial histories
        // before exposing any reconstructed indexes to the caller.
        if (history.size() >= maxBlocks - 1 || !seen.insert(cursor).second)
            return state.Error("AustraByte stored history cycle or size limit");
        auto entry = std::make_unique<StoredBlock>();
        entry->hash = cursor;
        if (!ReadBlockRecord(db, cursor, entry->block, entry->height))
            return state.Error("AustraByte stored block missing or invalid");
        cursor = entry->block.hashPrevBlock;
        history.push_back(std::move(entry));
    }
    auto root = std::make_unique<StoredBlock>();
    root->block = genesis;
    root->hash = genesisHash;
    root->height = 0;
    history.push_back(std::move(root));
    std::reverse(history.begin(), history.end());

    const auto params = Parameters(testFund);
    Coinbase::Script fund;
    if (!Payments::ResolveFund(params, fund))
        return state.Error("AustraByte stored history test fund unresolved");
    CBlockIndex* parent = nullptr;
    for (auto& entry : history) {
        auto& index = entry->index;
        index = CBlockIndex(entry->block.GetBlockHeader());
        index.phashBlock = &entry->hash;
        index.pprev = parent;
        index.nHeight = entry->height;
        if ((!parent && index.nHeight != 0) ||
            (parent && (parent->nHeight == std::numeric_limits<int>::max() ||
                        index.nHeight != parent->nHeight + 1)))
            return state.Error("AustraByte stored block height mismatch");
        if (!parent) {
            const auto proof = entry->block.ComputeHash();
            if (!D::IndexShape(index) || proof.GetHex() != DEVELOPMENT_GENESIS_POW_HASH ||
                !CheckProofOfWork(proof, index.nBits, params) ||
                !Payments::CheckMandatory(params, entry->block, 0, state))
                return state.Error("AustraByte stored genesis invalid");
        } else {
            if (!CheckHeader(entry->block, index, now, state) ||
                !ReadUndo(db, entry->block, index, entry->undo))
                return state.Error("AustraByte stored header or undo invalid");
        }
        const auto proof = GetBlockProof(index);
        const arith_uint256 previous = parent ? parent->nChainWork : arith_uint256();
        index.nChainWork = previous + proof;
        if (proof == 0 || index.nChainWork <= previous)
            return state.Error("AustraByte stored chainwork overflow or invalid target");
        const uint64_t txs = static_cast<uint64_t>(parent ? parent->nChainTx : 0) +
                             entry->block.vtx.size();
        if (txs > std::numeric_limits<unsigned int>::max())
            return state.Error("AustraByte stored transaction count overflow");
        index.nTx = static_cast<unsigned int>(entry->block.vtx.size());
        index.nChainTx = static_cast<unsigned int>(txs);
        index.nTimeMax = parent ? std::max(parent->nTimeMax, index.nTime) : index.nTime;
        index.BuildSkip();
        // Do not set legacy block-file offsets or full-validation flags.
        parent = &index;
    }
    if (!D::AuditAncestry(db, history.back()->index))
        return state.Error("AustraByte stored reward ancestry invalid");
    out = std::move(history);
    return true;
}

inline bool LoadActiveHistory(CEvoDB& db, const Coinbase::Script& testFund,
                              const CCoinsView& coins, int64_t now, size_t maxBlocks,
                              StoredHistory& out, CValidationState& state)
{
    out.clear();
    uint256 tip;
    if (!db.Read(D::TipKey(), tip) || tip != coins.GetBestBlock() ||
        !coins.GetHeadBlocks().empty())
        return state.Error("AustraByte stored coin and state tips disagree");
    StoredHistory history;
    D::StoredState stored;
    if (!LoadStoredHistory(db, testFund, tip, now, maxBlocks, history, state) ||
        !D::ReadTip(db, history.back()->index, coins, true, stored))
        return state.Error("AustraByte active history reconstruction failed");
    if (history.size() == 1 &&
        coins.HaveCoin(COutPoint(history.front()->block.vtx[0]->GetHash(), 0)))
        return state.Error("AustraByte genesis output unexpectedly spendable");
    out = std::move(history);
    return true;
}

// Compare complete DB-backed coin sets, not only tip markers or the
// collateral UTXOs. The caller must exclude concurrent writers.
inline bool SameCoinDatabase(const CCoinsViewDB& a, const CCoinsViewDB& b)
{
    if (a.GetBestBlock().IsNull() || a.GetBestBlock() != b.GetBestBlock() ||
        !a.GetHeadBlocks().empty() || !b.GetHeadBlocks().empty()) return false;
    std::unique_ptr<CCoinsViewCursor> ac(a.Cursor()), bc(b.Cursor());
    if (!ac || !bc || ac->GetBestBlock() != bc->GetBestBlock()) return false;
    while (ac->Valid() && bc->Valid()) {
        COutPoint ak, bk;
        Coin av, bv;
        if (!ac->GetKey(ak) || !bc->GetKey(bk) || ak != bk ||
            !ac->GetValue(av) || !bc->GetValue(bv) || av.IsSpent() || bv.IsSpent() ||
            !(av.out == bv.out) || av.nHeight != bv.nHeight ||
            av.IsCoinBase() != bv.IsCoinBase()) return false;
        ac->Next();
        bc->Next();
    }
    return !ac->Valid() && !bc->Valid();
}

struct PreparedRecovery {
    StoredHistory history;
    std::unique_ptr<CCoinsViewDB> coins;
    bool needsReplacement{false};
};

// Bounded development recovery, using the committed EvoDB tip as the
// recovery point. Revalidate the entire history in NEW in-memory stores.
// Do not infer the committed tip from a partially written coin database.
// Caller must hold exclusive access to the committed source stores;
// neither source is written and no unverified result is published.
inline bool PrepareRecovery(CEvoDB& source, const Coinbase::Script& testFund,
                            const CCoinsViewDB& existing, int64_t now, size_t maxBlocks,
                            PreparedRecovery& out, CValidationState& state)
{
    out = {};
    uint256 tip;
    if (!source.Read(D::TipKey(), tip))
        return state.Error("AustraByte committed recovery tip unavailable");
    StoredHistory history;
    if (!LoadStoredHistory(source, testFund, tip, now, maxBlocks, history, state))
        return false;

    auto rebuilt = std::make_unique<CCoinsViewDB>(fs::path(), 1 << 20, true, false);
    CEvoDB replayDb(1 << 20, true, false);
    CCoinsViewCache replayCoins(rebuilt.get());
    replayCoins.SetBestBlock(history.front()->hash);
    if (!replayCoins.Flush())
        return state.Error("AustraByte recovery genesis coin view failed");
    {
        auto txn = replayDb.BeginTransaction();
        if (!Initialize(replayDb, testFund, history.front()->block,
                        history.front()->index, replayCoins, state))
            return false;
        txn->Commit();
    }
    if (!replayDb.CommitRootTransaction())
        return state.Error("AustraByte recovery genesis commit failed");
    D::StoredState expected, actual;
    if (!D::ReadOne(source, history.front()->index, expected) ||
        !D::ReadTip(replayDb, history.front()->index, *rebuilt, true, actual) ||
        actual.digest != expected.digest)
        return state.Error("AustraByte recovery genesis state mismatch");

    for (size_t i = 1; i < history.size(); ++i) {
        const auto& entry = *history[i];
        if (!D::ReadState(source, entry.index, expected))
            return state.Error("AustraByte recovery source state invalid");
        {
            auto txn = replayDb.BeginTransaction();
            ConnectedCandidate connected;
            // Derive scripts, fees, registrations, rewards and spent coins
            // afresh. The stored undo and state are comparison data only.
            if (!Connect(replayDb, testFund, entry.block, entry.index,
                         replayCoins, now, false, connected, state))
                return false;
            if (connected.state.digest != expected.digest ||
                connected.body.undo.digest != entry.undo.digest)
                return state.Error("AustraByte replay disagrees with stored state or undo");
            if (!connected.body.coins || !connected.body.coins->Flush() ||
                !replayCoins.Flush())
                return state.Error("AustraByte recovery coin flush failed");
            txn->Commit();
        }
        if (!replayDb.CommitRootTransaction())
            return state.Error("AustraByte recovery state commit failed");
    }
    if (!D::ReadTip(replayDb, history.back()->index, *rebuilt, true, actual) ||
        !D::ReadTip(source, history.back()->index, *rebuilt, true, expected) ||
        actual.digest != expected.digest || !D::AuditAncestry(replayDb, history.back()->index) ||
        !rebuilt->GetHeadBlocks().empty() ||
        rebuilt->HaveCoin(COutPoint(history.front()->block.vtx[0]->GetHash(), 0)))
        return state.Error("AustraByte recovered state inconsistent");

    out.needsReplacement = !SameCoinDatabase(existing, *rebuilt);
    out.history = std::move(history);
    out.coins = std::move(rebuilt);
    return true;
}

// Copy a verified replay into a FRESH caller-owned isolated database. Never
// delete or overwrite the original chainstate. On write failure the scratch
// destination must be discarded. Directory promotion, fsync ordering and
// recovery from damaged committed block storage are separate runtime work.
inline bool WriteRecoveryToFreshCoins(const PreparedRecovery& recovery,
                                      CCoinsViewDB& destination, CValidationState& state)
{
    if (!recovery.coins || recovery.history.empty() ||
        recovery.coins.get() == &destination ||
        recovery.coins->GetBestBlock() != recovery.history.back()->hash ||
        !recovery.coins->GetHeadBlocks().empty() ||
        !destination.GetBestBlock().IsNull() || !destination.GetHeadBlocks().empty())
        return state.Error("AustraByte recovery source or fresh destination invalid");
    {
        std::unique_ptr<CCoinsViewCursor> empty(destination.Cursor());
        if (!empty || empty->Valid())
            return state.Error("AustraByte recovery destination is not empty");
    }
    CCoinsViewCache copy(&destination);
    std::unique_ptr<CCoinsViewCursor> cursor(recovery.coins->Cursor());
    if (!cursor || cursor->GetBestBlock() != recovery.history.back()->hash)
        return state.Error("AustraByte recovery cursor unavailable");
    while (cursor->Valid()) {
        COutPoint out;
        Coin coin;
        if (!cursor->GetKey(out) || !cursor->GetValue(coin) || coin.IsSpent() ||
            coin.out.scriptPubKey.IsUnspendable() || copy.HaveCoin(out))
            return state.Error("AustraByte recovered coin invalid or duplicate");
        copy.AddCoin(out, std::move(coin), false);
        cursor->Next();
    }
    copy.SetBestBlock(recovery.history.back()->hash);
    if (!copy.Flush() || !SameCoinDatabase(*recovery.coins, destination))
        return state.Error("AustraByte recovery destination verification failed");
    return true;
}

} // namespace Development
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_CONNECT_H

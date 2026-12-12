// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_MEMPOOL_H
#define AUSTRABYTE_NATIVE_MEMPOOL_H

#include "consensus/austrabyte_native_connect.h"

namespace AustrabyteConsensus {
namespace Development {

// Temporary resource policy for the isolated runtime. These limits are
// not consensus rules, fee-market policy or public relay limits.
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_TXS = 64;
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_TX_BYTES = 16 * 1024;
constexpr size_t DEVELOPMENT_MEMPOOL_MAX_BYTES = 128 * 1024;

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

} // namespace Development
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_MEMPOOL_H

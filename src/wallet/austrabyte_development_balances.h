// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_BALANCES_H
#define AUSTRABYTE_DEVELOPMENT_BALANCES_H

#include "wallet/austrabyte_development_wallet.h"
#include "consensus/austrabyte_native_mempool.h"
#include <map>

namespace AustrabyteConsensus {
namespace DevelopmentWallet {
namespace X = Development;

// Exact single-key scripts supported by this non-HD development wallet.
// Do not infer ownership from an embedded key in an arbitrary script,
// from OP_TRUE, or from a multisig/redeem script we do not possess.
inline std::set<CScript> OwnedScripts(const Keys& keys)
{
    Addresses(keys);
    std::set<CScript> scripts;
    for (const auto& key : keys) {
        const auto pub = key.GetPubKey();
        scripts.insert(GetScriptForDestination(CTxDestination(pub.GetID())));
        scripts.insert(GetScriptForRawPubKey(pub));
    }
    return scripts;
}

struct Balances {
    CAmount confirmed{0};               // All owned confirmed UTXOs
    CAmount immature{0};                // Not spendable in next block
    CAmount mature{0};                  // Includes reserved/collateral
    CAmount collateral{0};              // Registered collateral, any maturity
    CAmount matureCollateral{0};
    CAmount reserved{0};                // Confirmed UTXOs spent by pending txs
    CAmount reservedCollateral{0};       // Intersection, not an extra deduction
    CAmount available{0};               // Mature minus union of reservations/locks
    CAmount pendingIncoming{0};         // Sum of positive per-tx wallet net credits
    CAmount pendingOutgoing{0};         // Sum of negative per-tx wallet net debits
    CAmount pendingUnspent{0};           // Owned terminal pending outputs (incl. change)
    CAmount pendingNet{0};               // Signed change if saved pool confirms
    CAmount projected{0};                // Confirmed - reserved + pendingUnspent
    size_t confirmedOutputs{0};
    size_t reservedOutputs{0};
    size_t pendingOutputs{0};
};

struct OwnedCoin {
    CAmount amount{0};
    bool mature{false};
    bool collateral{false};
};

// Caller supplies an independently verified active chain, and a pool
// revalidated against exactly that chain. Neither is mutated. This
// accounting helper is not a second admission path or a coin selector.
inline bool CalculateBalances(const Consensus::Params& params,
                              const CBlockIndex& tip, const CCoinsView& coins,
                              const X::DevelopmentMempool& pending,
                              const std::set<CScript>& scripts,
                              const std::set<COutPoint>& collateral,
                              Balances& out, CValidationState& state)
{
    out = {};
    if (!Payments::IsProfile(params) || !X::D::IndexShape(tip) ||
        tip.nHeight == std::numeric_limits<int>::max() ||
        coins.GetBestBlock() != tip.GetBlockHash() || !coins.GetHeadBlocks().empty() ||
        pending.Tip() != tip.GetBlockHash() || scripts.empty() || scripts.size() > 2 * MAX_KEYS)
        return state.Error("Development wallet balance context invalid");
    const int64_t nextHeight = static_cast<int64_t>(tip.nHeight) + 1;
    const int maturity = GetCoinbaseMaturity(params);
    Balances result;
    auto add = [](CAmount& total, CAmount amount) {
        return CheckedMoneyAdd(total, amount, MAX_GROSS_ISSUANCE);
    };
    std::map<COutPoint, OwnedCoin> owned;
    std::map<COutPoint, CAmount> unconfirmed;
    std::unique_ptr<CCoinsViewCursor> cursor(coins.Cursor());
    if (!cursor || cursor->GetBestBlock() != tip.GetBlockHash())
        return state.Error("Development wallet confirmed coin cursor unavailable");
    while (cursor->Valid()) {
        COutPoint point;
        Coin coin;
        if (!cursor->GetKey(point) || !cursor->GetValue(coin) || coin.IsSpent() ||
            coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(tip.nHeight) ||
            !AustrabyteConsensus::MoneyRange(coin.out.nValue))
            return state.Error("Development wallet confirmed coin invalid");
        cursor->Next();
        if (!scripts.count(coin.out.scriptPubKey)) continue;
        const bool mature = !coin.IsCoinBase() || nextHeight - coin.nHeight >= maturity;
        const bool locked = collateral.count(point) != 0;
        const auto amount = coin.out.nValue;
        if (!owned.emplace(point, OwnedCoin{amount, mature, locked}).second ||
            !add(result.confirmed, amount) ||
            !(mature ? add(result.mature, amount) : add(result.immature, amount)) ||
            (locked && !add(result.collateral, amount)) ||
            (locked && mature && !add(result.matureCollateral, amount)))
            return state.Error("Development wallet confirmed balance overflow or duplicate");
        ++result.confirmedOutputs;
    }
    cursor.reset();

    // Consume wallet inputs once in the same order as the validated
    // pool, then add owned outputs. A descendant spending pending
    // change must not count that change as a second terminal credit.
    for (const auto& entry : pending.Entries()) {
        const auto& tx = entry.tx;
        if (!tx || tx->IsCoinBase())
            return state.Error("Development wallet pending transaction invalid");
        CAmount debit = 0, credit = 0;
        for (const auto& in : tx->vin) {
            const auto prior = owned.find(in.prevout);
            if (prior != owned.end()) {
                const auto item = prior->second;
                if (!item.mature || !add(debit, item.amount) ||
                    !add(result.reserved, item.amount) ||
                    (item.collateral && !add(result.reservedCollateral, item.amount)))
                    return state.Error("Development wallet pending confirmed input invalid");
                ++result.reservedOutputs;
                owned.erase(prior);
            } else {
                const auto child = unconfirmed.find(in.prevout);
                if (child != unconfirmed.end()) {
                    if (!add(debit, child->second))
                        return state.Error("Development wallet pending input overflow");
                    unconfirmed.erase(child);
                }
            }
        }
        for (size_t n = 0; n < tx->vout.size(); ++n) {
            const auto& output = tx->vout[n];
            if (!scripts.count(output.scriptPubKey)) continue;
            const COutPoint point(tx->GetHash(), n);
            if (!add(credit, output.nValue) || owned.count(point) ||
                !unconfirmed.emplace(point, output.nValue).second)
                return state.Error("Development wallet pending output overflow or duplicate");
        }
        if (credit >= debit) {
            if (!add(result.pendingIncoming, credit - debit))
                return state.Error("Development wallet pending credit overflow");
        } else if (!add(result.pendingOutgoing, debit - credit)) {
            return state.Error("Development wallet pending debit overflow");
        }
    }
    for (const auto& item : unconfirmed)
        if (!add(result.pendingUnspent, item.second))
            return state.Error("Development wallet pending balance overflow");
    result.pendingOutputs = unconfirmed.size();
    if (result.reserved > result.mature ||
        result.reservedCollateral > result.matureCollateral ||
        result.matureCollateral - result.reservedCollateral > result.mature - result.reserved)
        return state.Error("Development wallet reservations inconsistent");
    result.available = result.mature - result.reserved -
        (result.matureCollateral - result.reservedCollateral);
    result.pendingNet = result.pendingIncoming - result.pendingOutgoing;
    result.projected = result.confirmed - result.reserved;
    if (!add(result.projected, result.pendingUnspent) ||
        result.projected - result.confirmed != result.pendingNet ||
        result.mature + result.immature != result.confirmed ||
        coins.GetBestBlock() != tip.GetBlockHash())
        return state.Error("Development wallet projected balance inconsistent");
    out = result;
    return true;
}

} // namespace DevelopmentWallet
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_DEVELOPMENT_BALANCES_H

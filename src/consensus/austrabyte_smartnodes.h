// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_SMARTNODE_RULES_H
#define AUSTRABYTE_SMARTNODE_RULES_H

#include "consensus/austrabyte_coinbase.h"
#include <algorithm>
#include <array>
#include <limits>
#include <set>

namespace AustrabyteConsensus {
namespace Smartnodes {
// Raw uint256 byte order, matching the inherited proTxHash comparator.
using Hash = std::array<unsigned char, 32>;
using Coinbase::History;
using Coinbase::Payee;
using Coinbase::Script;
enum class CoinState { Unknown, Spent, Unspent };
enum class Error { Ok, BadParent, BadSnapshot, BadNode, OperatorSplitPending, BadReward, BadChild };

struct Record {
    Hash block;
    Hash parent;
    int64_t height;
    int64_t firstPaidHeight; // 0 means no positive smartnode reward on this ancestry.
};
struct Node {
    Hash id;
    Hash collateralTx;
    uint32_t collateralIndex;
    int64_t registered;
    int64_t lastPaid;
    int64_t revived; // -1 means never revived.
    bool banned;
    Amount registeredAmount;
    CoinState coin;
    Amount actualAmount;
    int64_t created;
    Script payout;
    uint16_t operatorRewardBps;
};
struct Snapshot {
    Hash parent;
    int64_t height;
    bool complete;
    std::vector<Node> nodes;
};
struct Selection {
    Payee payee;
    Hash id;
    Script script;
};
struct Prepared {
    Coinbase::Context context;
    Selection selection;
    Coinbase::Plan plan;
};
struct ValidatedReward {
    Record record;
    Hash paidNode; // zero if no positive smartnode payment.
};

inline bool ValidRecord(const Record& r)
{
    if (r.block == Hash{} || r.height < 0 || r.block == r.parent) return false;
    if ((r.height == 0) != (r.parent == Hash{})) return false;
    return r.firstPaidHeight == 0 ||
        (r.firstPaidHeight >= SMARTNODE_START && r.firstPaidHeight <= r.height &&
         ScheduledAllocation(r.firstPaidHeight).smartnode > 0);
}

// New registrations use the current tier; grace is for existing registrations.
inline bool RegistrationAmount(int64_t height, Amount amount)
{
    return height > 0 && amount == RequiredCollateral(height);
}

inline bool CollateralPayable(int64_t height, int64_t registered, Amount amount)
{
    if (height <= 0 || registered <= 0 || registered >= height ||
        !RegistrationAmount(registered, amount)) return false;
    if (amount == RequiredCollateral(height)) return true;
    const int64_t year = height / COLLATERAL_INTERVAL;
    if (year < 1 || year > 6) return false;
    const int64_t transition = year * COLLATERAL_INTERVAL;
    return height - transition < Network::COLLATERAL_GRACE_BLOCKS &&
           registered < transition && amount == RequiredCollateral(transition - 1);
}

inline Error Select(const Record& parent, const Snapshot& snap, Selection& result)
{
    result = {Payee::Unresolved, {}, {}};
    if (!ValidRecord(parent) || parent.height == std::numeric_limits<int64_t>::max())
        return Error::BadParent;
    if (!snap.complete || snap.parent != parent.block || snap.height != parent.height)
        return Error::BadSnapshot;
    const int64_t height = parent.height + 1;
    if (height < SMARTNODE_START) {
        result.payee = Payee::NotApplicable;
        return Error::Ok;
    }
    std::set<Hash> ids;
    std::set<std::pair<Hash, uint32_t>> collateral;
    const Node* best = nullptr;
    int64_t bestAge = 0;
    for (const Node& n : snap.nodes) {
        if (n.id == Hash{} || n.collateralTx == Hash{} ||
            n.collateralIndex == std::numeric_limits<uint32_t>::max() ||
            !ids.insert(n.id).second || !collateral.emplace(n.collateralTx, n.collateralIndex).second ||
            n.registered <= 0 || n.registered > parent.height ||
            !RegistrationAmount(n.registered, n.registeredAmount) ||
            n.lastPaid < 0 || n.lastPaid > parent.height ||
            (n.lastPaid != 0 && (parent.firstPaidHeight == 0 || n.lastPaid < parent.firstPaidHeight || n.lastPaid < n.registered)) ||
            (n.revived != -1 && (n.revived < n.registered || n.revived > parent.height)) ||
            n.operatorRewardBps > 10000 ||
            (!Coinbase::IsP2PKH(n.payout) && !Coinbase::IsP2SH(n.payout))) return Error::BadNode;
        if (n.coin == CoinState::Spent) continue;
        if (n.coin != CoinState::Unspent || n.actualAmount != n.registeredAmount ||
            n.created <= 0 || n.created > n.registered) return Error::BadNode;
        if (n.banned || !HasCollateralConfirmations(n.created, parent.height) ||
            !CollateralPayable(height, n.registered, n.actualAmount)) continue;
        // Oldest effective payment height first; stable native hash order for ties.
        const int64_t age = std::max(n.registered, std::max(n.lastPaid, n.revived));
        if (!best || age < bestAge || (age == bestAge && n.id < best->id)) {
            best = &n;
            bestAge = age;
        }
    }
    if (!best) {
        result.payee = Payee::Absent;
        return Error::Ok;
    }
    // Never skip a selected payee to hide an unsupported operator split.
    if (best->operatorRewardBps != 0 && ScheduledAllocation(height).smartnode > 0)
        return Error::OperatorSplitPending;
    result = {Payee::Eligible, best->id, best->payout};
    return Error::Ok;
}

inline Error Prepare(const Record& parent, const Snapshot& snap, Amount fees, Amount specialFees,
                     const Script& fund, const Script& miner, Prepared& result)
{
    result = {};
    Selection selected{};
    const Error err = Select(parent, snap, selected);
    if (err != Error::Ok) return err;
    Coinbase::Context context{parent.height + 1,
        parent.firstPaidHeight ? History::Started : History::NotStarted,
        selected.payee, fees, specialFees, fund, selected.script};
    Coinbase::Plan plan{};
    if (Coinbase::Build(context, miner, plan) != Coinbase::Error::Ok) return Error::BadReward;
    result = {std::move(context), std::move(selected), std::move(plan)};
    return Error::Ok;
}

// Only stage this result after the ENTIRE block has passed validation.
// The parent and snapshot must be authenticated local chain state.
inline Error ValidateChild(const Record& parent, const Snapshot& snap, const Hash& child,
                           Amount fees, Amount specialFees, const Script& fund,
                           const std::vector<Coinbase::Output>& outputs, ValidatedReward& result)
{
    result = {};
    if (child == Hash{} || child == parent.block || child == parent.parent) return Error::BadChild;
    if (outputs.empty() || outputs.size() > Coinbase::MAX_OUTPUTS) return Error::BadReward;
    Prepared p{};
    const Error err = Prepare(parent, snap, fees, specialFees, fund, outputs.front().script, p);
    if (err != Error::Ok) return err;
    History next = History::Unresolved;
    if (Coinbase::Validate(p.context, outputs, next) != Coinbase::Error::Ok) return Error::BadReward;
    const bool paid = p.selection.payee == Payee::Eligible && ScheduledAllocation(p.context.height).smartnode > 0;
    const int64_t first = parent.firstPaidHeight ? parent.firstPaidHeight : (paid ? p.context.height : 0);
    if (next != (first ? History::Started : History::NotStarted)) return Error::BadReward;
    result = {{child, parent.block, p.context.height, first}, paid ? p.selection.id : Hash{}};
    return Error::Ok;
}

inline bool Extends(const Record& parent, const Record& child)
{
    return ValidRecord(parent) && ValidRecord(child) && parent.height < std::numeric_limits<int64_t>::max() &&
           child.parent == parent.block && child.block != parent.parent && child.height == parent.height + 1 &&
           (parent.firstPaidHeight ? child.firstPaidHeight == parent.firstPaidHeight :
            (child.firstPaidHeight == 0 || child.firstPaidHeight == child.height));
}
} // namespace Smartnodes
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_SMARTNODE_RULES_H

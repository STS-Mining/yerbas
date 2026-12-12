// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_COINBASE_RULES_H
#define AUSTRABYTE_COINBASE_RULES_H

#include "consensus/austrabyte_network.h"
#include <cstddef>
#include <vector>
#include <utility>

namespace AustrabyteConsensus {
namespace Coinbase {
using Script = std::vector<unsigned char>;
enum class History { Unresolved, NotStarted, Started };
enum class Payee { Unresolved, NotApplicable, Absent, Eligible };
enum class Error { Ok, BadContext, BadFees, BadScript, BadOutputs, BadCoinbase };

// Context must come from validated fees, pinned consensus scripts and
// authenticated candidate-chain ancestry, never from the coinbase itself.
struct Context {
    int64_t height;
    History previous;
    Payee payee;
    Amount fees;
    Amount specialFees;
    Script fund;
    Script smartnode;
};
struct Output {
    Amount amount;
    Script script;
    bool operator==(const Output& other) const {
        return amount == other.amount && script == other.script;
    }
};
struct Plan {
    std::vector<Output> outputs;
    Amount issued;
    History next;
};
constexpr std::size_t MAX_OUTPUTS = 4;
constexpr std::size_t MAX_MINER_SCRIPT = 10000;

inline Script BurnScript() { return {0x6a}; } // OP_RETURN
inline bool IsP2SH(const Script& s) {
    return s.size() == 23 && s[0] == 0xa9 && s[1] == 0x14 && s[22] == 0x87;
}
inline bool IsP2PKH(const Script& s) {
    return s.size() == 25 && s[0] == 0x76 && s[1] == 0xa9 && s[2] == 0x14 &&
           s[23] == 0x88 && s[24] == 0xac;
}

// First positive smartnode payout changes the history. A zero-rounded
// allocation does not. Unknown or inconsistent inputs fail closed.
inline Error Build(const Context& c, const Script& miner, Plan& result)
{
    result = {{}, 0, History::Unresolved};
    using State = Network::SmartnodeRewardState;
    State state = State::Unresolved;
    if (c.height <= 0 || (c.previous != History::NotStarted && c.previous != History::Started))
        return Error::BadContext;
    if (c.height < SMARTNODE_START) {
        if (c.previous != History::NotStarted || c.payee != Payee::NotApplicable)
            return Error::BadContext;
        state = State::BeforeActivation;
    } else if (c.payee == Payee::Eligible) {
        state = State::Eligible;
    } else if (c.payee == Payee::Absent) {
        state = c.previous == History::Started ? State::StartedWithoutEligible : State::WaitingForFirstEligible;
    } else {
        return Error::BadContext;
    }
    if (!MoneyRange(c.fees) || c.specialFees != 0) return Error::BadFees;
    // P2SH shape alone does not prove the redeem script is multisig.
    if (!IsP2SH(c.fund) || miner.size() > MAX_MINER_SCRIPT) return Error::BadScript;
    if (c.payee == Payee::Eligible) {
        if (!IsP2PKH(c.smartnode) && !IsP2SH(c.smartnode)) return Error::BadScript;
    } else if (!c.smartnode.empty()) {
        return Error::BadContext;
    }
    SubsidyAllocation a{};
    if (!Network::PayableAllocation(c.height, state, a)) return Error::BadContext;
    const Amount issued = a.miner + a.smartnode + a.burn + a.development;
    if (!MoneyRange(issued) || c.fees > MAX_GROSS_ISSUANCE - issued) return Error::BadFees;

    // Proposed development layout: miner, positive burn, positive fund,
    // positive smartnode. Exactly one miner output, even at zero reward.
    Plan p{{{a.miner + c.fees, miner}}, issued, c.previous};
    if (a.burn > 0) p.outputs.push_back({a.burn, BurnScript()});
    if (a.development > 0) p.outputs.push_back({a.development, c.fund});
    if (a.smartnode > 0) {
        p.outputs.push_back({a.smartnode, c.smartnode});
        p.next = History::Started;
    }
    result = std::move(p);
    return Error::Ok;
}

inline Error Validate(const Context& c, const std::vector<Output>& actual, History& next)
{
    next = History::Unresolved;
    if (actual.empty() || actual.size() > MAX_OUTPUTS) return Error::BadOutputs;
    Plan expected{};
    const Error err = Build(c, actual.front().script, expected);
    if (err != Error::Ok) return err;
    // No summation of attacker-controlled amounts: compare exact values
    // and scripts, including the count and positions of mandatory outputs.
    if (actual != expected.outputs) return Error::BadOutputs;
    next = expected.next;
    return Error::Ok;
}
} // namespace Coinbase
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_COINBASE_RULES_H

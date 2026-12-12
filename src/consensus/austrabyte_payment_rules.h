// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_PAYMENT_RULES_H
#define AUSTRABYTE_PAYMENT_RULES_H

#include "consensus/austrabyte_coinbase.h"

namespace AustrabyteConsensus {
namespace Coinbase {
// Cheap contextual precheck, with no knowledge of transaction fees, parent
// reward history or the elected payee. Passing is necessary, NOT sufficient
// for a valid reward. The full candidate-parent validator must still run.
inline Error CheckMandatoryOutputs(int64_t height, const Script& fund,
                                   const std::vector<Output>& outputs)
{
    if (height <= 0) return Error::BadContext;
    if (!IsP2SH(fund)) return Error::BadScript;
    if (outputs.empty() || outputs.size() > MAX_OUTPUTS) return Error::BadOutputs;
    Amount total = 0;
    for (const auto& output : outputs) {
        if (output.script.size() > MAX_MINER_SCRIPT || !MoneyRange(output.amount) ||
            output.amount > MAX_GROSS_ISSUANCE - total) return Error::BadOutputs;
        total += output.amount;
    }
    const auto a = ScheduledAllocation(height);
    // Scheduled miner amount is the minimum possible miner payout. The
    // exact amount depends on the parent history, payee and actual fees.
    if (outputs[0].amount < a.miner) return Error::BadOutputs;
    std::size_t pos = 1;
    if (a.burn > 0) {
        if (pos >= outputs.size() || !(outputs[pos] == Output{a.burn, BurnScript()}))
            return Error::BadOutputs;
        ++pos;
    }
    if (a.development > 0) {
        if (pos >= outputs.size() || !(outputs[pos] == Output{a.development, fund}))
            return Error::BadOutputs;
        ++pos;
    }
    if (pos == outputs.size()) return Error::Ok;
    // A positive smartnode allocation is optional in this precheck only.
    // Candidate ancestry determines whether it is actually required.
    if (a.smartnode <= 0 || outputs.size() != pos + 1 || outputs[pos].amount != a.smartnode ||
        (!IsP2PKH(outputs[pos].script) && !IsP2SH(outputs[pos].script))) return Error::BadOutputs;
    return Error::Ok;
}
} // namespace Coinbase
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_PAYMENT_RULES_H

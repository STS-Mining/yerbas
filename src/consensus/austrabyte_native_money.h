// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_MONEY_H
#define AUSTRABYTE_NATIVE_MONEY_H

#include "amount.h"
#include "consensus/austrabyte.h"
#include "consensus/params.h"

namespace Consensus {
// Native value/transaction-total sanity limit, NOT an independent mint
// counter. The deterministic subsidy schedule bounds gross issuance only
// once all actual coinbase and other issuance paths are enforced.
inline CAmount NativeMoneyLimit(const Params& consensusParams)
{
    return consensusParams.fAustraByteMonetaryRules ?
        AustrabyteConsensus::MAX_GROSS_ISSUANCE : MAX_MONEY;
}
} // namespace Consensus
#endif // AUSTRABYTE_NATIVE_MONEY_H

// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_REGISTRATION_H
#define AUSTRABYTE_NATIVE_REGISTRATION_H

#include "consensus/austrabyte_native_payments.h"
#include "evo/providertx.h"

namespace AustrabyteConsensus {
namespace Smartnodes {

// Offline registration result. This does not certify funding-input scripts,
// finality or block validity. Only publish a child list after full validation.
struct CandidateRegistration {
    COutPoint collateral;
    CAmount amount{0};
    CProRegTx payload;
};

// Proposed development signing domain. Uses the existing compact ECDSA
// ownership proof but binds the payload to the independent chain genesis.
uint256 RegistrationSigningHash(const Consensus::Params& params, const CProRegTx& payload);

bool CheckCandidateRegistration(const Consensus::Params& params, const CBlockIndex& parent,
                                const CCoinsView& parentCoins, bool coinsAuthenticated,
                                const CTransaction& tx, CandidateRegistration& result,
                                CValidationState& state);

// Registration/spend-only candidate list transition. The supplied list and
// UTXO view must be authenticated by the caller, and fees must come from
// complete input validation. Uses the actual candidate payment checker.
// No DB writes, global active-chain reads, runtime activation or quorum
// processing. Unsupported provider updates fail closed for now.
bool BuildCandidateSmartnodeList(const Consensus::Params& params, CEvoDB& db,
                                const CBlockIndex& parent, const CDeterministicMNList& parentList,
                                const CCoinsView& parentCoins, bool listAuthenticated,
                                bool coinsAuthenticated, const CBlock& block,
                                CAmount fees, CAmount specialFees, CDeterministicMNList& result,
                                ValidatedReward& reward, CValidationState& state);

} // namespace Smartnodes
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_REGISTRATION_H

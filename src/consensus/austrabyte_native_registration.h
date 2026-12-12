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

// Development-only signing domains for all three provider updates. Use the
// parent-authorized key, never the candidate's proposed replacement key.
uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpServTx& payload);
uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpRegTx& payload);
uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpRevTx& payload);

struct CandidateUpdate {
    uint256 node;
    COutPoint collateral;
    CDeterministicMNStateCPtr updated;
};

// Validate against the authenticated parent, not an evolving list or global
// tip. Check same-block uniqueness and conflicts when applying the result.
bool CheckCandidateUpdate(const Consensus::Params& params, const CBlockIndex& parent,
                          const CDeterministicMNList& parentList, const CCoinsView& parentCoins,
                          bool listAuthenticated, bool coinsAuthenticated,
                          const CTransaction& tx, CandidateUpdate& result, CValidationState& state);

// Candidate registration/update/spend list transition. The supplied list and
// UTXO view must be authenticated by the caller, and fees must come from
// complete input validation. Uses the actual candidate payment checker.
// No DB writes, global active-chain reads, runtime activation or quorum
// processing. At most one provider mutation per collateral per block.
bool BuildCandidateSmartnodeList(const Consensus::Params& params, CEvoDB& db,
                                const CBlockIndex& parent, const CDeterministicMNList& parentList,
                                const CCoinsView& parentCoins, bool listAuthenticated,
                                bool coinsAuthenticated, const CBlock& block,
                                CAmount fees, CAmount specialFees, CDeterministicMNList& result,
                                ValidatedReward& reward, CValidationState& state);

} // namespace Smartnodes
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_REGISTRATION_H

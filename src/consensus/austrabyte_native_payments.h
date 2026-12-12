// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_PAYMENTS_H
#define AUSTRABYTE_NATIVE_PAYMENTS_H

#include "consensus/austrabyte_payment_rules.h"
#include "consensus/austrabyte_coinbase_native.h"
#include "consensus/austrabyte_smartnodes_native.h"
#include "consensus/austrabyte_fund.h"
#include "consensus/params.h"
#include "consensus/validation.h"
#include "primitives/block.h"

namespace AustrabyteConsensus {
namespace Payments {

// A pinned redeem script is required, not a miner-provided destination.
// The development profile has no pinned fund yet. Unit fixtures set this
// field only on a local copy of the parameters, never on the live profile.
inline bool IsProfile(const Consensus::Params& params)
{
    return params.fAustraByteMonetaryRules &&
           params.hashGenesisBlock == uint256S(DEVELOPMENT_GENESIS_BLOCK_ID);
}

inline bool ResolveFund(const Consensus::Params& params, Coinbase::Script& fund)
{
    fund.clear();
    const auto& raw = params.austrabyteFundRedeemScript;
    if (!IsProfile(params) || raw.size() != 105 || raw.front() != OP_2 ||
        raw[103] != OP_3 || raw[104] != OP_CHECKMULTISIG) return false;
    std::vector<CPubKey> keys;
    for (std::size_t pos : {std::size_t{1}, std::size_t{35}, std::size_t{69}}) {
        if (raw[pos] != 33) return false;
        keys.emplace_back(std::vector<unsigned char>(raw.begin() + pos + 1, raw.begin() + pos + 34));
    }
    CScript redeem, output;
    if (!Fund::BuildScripts(keys, redeem, output) || Coinbase::ScriptBytes(redeem) != raw)
        return false;
    fund = Coinbase::ScriptBytes(output);
    return Coinbase::IsP2SH(fund);
}

// Immutable copy of trusted parent state for a single candidate. The caller
// must authenticate the list and coin view before calling Load; identity
// checks and a locally derived record alone do not establish completeness.
class ParentContext {
    Smartnodes::Record record{};
    Smartnodes::Snapshot snapshot{};
    bool ready{false};
public:
    bool Load(CEvoDB& db, const CBlockIndex& index, const CDeterministicMNList& list,
              const CCoinsView& view, bool listAuthenticated, bool coinsAuthenticated)
    {
        ready = false;
        record = {};
        snapshot = {};
        if (!index.phashBlock || (index.nHeight > 0 && (!index.pprev || !index.pprev->phashBlock)))
            return false;
        if (!Smartnodes::ReadRewardRecord(db, index, record) ||
            !Smartnodes::MakeParentSnapshot(index, list, view, listAuthenticated, coinsAuthenticated, snapshot))
            return false;
        ready = true;
        return true;
    }
    bool Ready() const { return ready; }
    const Smartnodes::Record& Record() const { return record; }
    const Smartnodes::Snapshot& Snapshot() const { return snapshot; }
};

// Known-height, mandatory-payment precheck. No live acceptance is authorized.
inline bool CheckMandatory(const Consensus::Params& params, const CBlock& block,
                           int height, CValidationState& state)
{
    if (!IsProfile(params)) return state.Error("AustraByte payment profile required");
    if (height < 0) return state.Error("AustraByte payment height unresolved");
    if (height == 0) {
        const auto genesis = BuildDevelopmentGenesis();
        if (block.GetHash() != params.hashGenesisBlock || block.vtx.size() != 1 ||
            !block.vtx[0] || block.vtx[0]->GetHash() != genesis.vtx[0]->GetHash())
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-genesis-reward");
        return true;
    }
    Coinbase::Script fund;
    if (!ResolveFund(params, fund)) return state.Error("AustraByte fund script not pinned or invalid");
    if (block.vtx.empty() || !block.vtx[0] || !Coinbase::HasDevelopmentCoinbaseShape(*block.vtx[0]))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-coinbase-shape");
    const auto& tx = *block.vtx[0];
    const CScript expectedHeight = CScript() << height;
    if (tx.vin[0].scriptSig.size() < expectedHeight.size() ||
        !std::equal(expectedHeight.begin(), expectedHeight.end(), tx.vin[0].scriptSig.begin()))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-coinbase-height");
    if (tx.vout.empty() || tx.vout.size() > Coinbase::MAX_OUTPUTS)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-reward-outputs");
    std::vector<Coinbase::Output> outputs;
    for (const auto& out : tx.vout) {
        if (out.scriptPubKey.size() > Coinbase::MAX_MINER_SCRIPT)
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-reward-script-size");
        outputs.push_back({out.nValue, Coinbase::ScriptBytes(out.scriptPubKey)});
    }
    if (Coinbase::CheckMandatoryOutputs(height, fund, outputs) != Coinbase::Error::Ok)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-mandatory-payments");
    return true;
}

// Native miner/validation entry points for OFFLINE candidate reward tests.
// Fees must already be derived from validated transaction inputs, never from
// a block's claimed reward. No actual block connection or DB write occurs.
bool BuildCandidateCoinbase(const Consensus::Params& params, const ParentContext& parent,
                            CAmount fees, CAmount specialFees, const CScript& miner,
                            CMutableTransaction& tx, CValidationState& state);

bool CheckCandidatePayments(const Consensus::Params& params, const ParentContext& parent,
                            const CBlock& block, CAmount fees, CAmount specialFees,
                            Smartnodes::ValidatedReward& reward, CValidationState& state);

} // namespace Payments
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_PAYMENTS_H

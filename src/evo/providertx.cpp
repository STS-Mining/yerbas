// Copyright (c) 2018-2019 The Dash Core developers
// Copyright (c) 2020 The Yerbas developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "deterministicmns.h"
#include "providertx.h"
#include "specialtx.h"
#include "consensus/austrabyte_native_registration.h"
#include <limits>

#include "base58.h"
#include "chainparams.h"
#include "clientversion.h"
#include "core_io.h"
#include "hash.h"
#include "messagesigner.h"
#include "script/standard.h"
#include "streams.h"
#include "univalue.h"
#include "validation.h"
#include "spork.h"
#include "llmq/quorums_recovery.h"

template <typename ProTx>
static bool CheckService(const uint256& proTxHash, const ProTx& proTx, CValidationState& state)
{
    if (!proTx.addr.IsValid()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr");
    }
    if (Params().NetworkIDString() != CBaseChainParams::REGTEST &&
        !(Params().NetworkIDString() == CBaseChainParams::DEVNET && llmq::RecoveryProtocolEnabled()) &&
        !proTx.addr.IsRoutable()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr");
    }

    static int mainnetDefaultPort = CreateChainParams(CBaseChainParams::MAIN)->GetDefaultPort();
    if (Params().NetworkIDString() == CBaseChainParams::MAIN) {
        if (proTx.addr.GetPort() != mainnetDefaultPort) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr-port");
        }
    } else if (proTx.addr.GetPort() == mainnetDefaultPort) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr-port");
    }

    if (AreAssetsDeployed() && sporkManager.GetSporkValue(SPORK_22_ENABLE_IPV6) >= chainActive.Tip()->nHeight){ //enable ipv6 after assets deployment
        if (!proTx.addr.IsIPv4() && !proTx.addr.IsIPv6()) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr");
        }
    } else {
        if (!proTx.addr.IsIPv4()) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-ipaddr");
        }
    }

    return true;
}

template <typename ProTx>
static bool CheckHashSig(const ProTx& proTx, const CKeyID& keyID, CValidationState& state)
{
    std::string strError;
    if (!CHashSigner::VerifyHash(::SerializeHash(proTx), keyID, proTx.vchSig, strError)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-sig", false, strError);
    }
    return true;
}

template <typename ProTx>
static bool CheckStringSig(const ProTx& proTx, const CKeyID& keyID, CValidationState& state)
{
    std::string strError;
    if (!CMessageSigner::VerifyMessage(keyID, proTx.vchSig, proTx.MakeSignString(), strError)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-sig", false, strError);
    }
    return true;
}

template <typename ProTx>
static bool CheckHashSig(const ProTx& proTx, const CBLSPublicKey& pubKey, CValidationState& state)
{
    if (!proTx.sig.VerifyInsecure(pubKey, ::SerializeHash(proTx))) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-sig", false);
    }
    return true;
}

template <typename ProTx>
static bool CheckInputsHash(const CTransaction& tx, const ProTx& proTx, CValidationState& state)
{
    uint256 inputsHash = CalcTxInputsHash(tx);
    if (inputsHash != proTx.inputsHash) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-inputs-hash");
    }

    return true;
}

bool CheckAssetTx(const CTransaction& tx, const CBlockIndex* pindexPrev, CValidationState& state)
{

    if(!Params().IsAssetsActive(chainActive.Tip())) {
        return state.DoS(100, false, REJECT_INVALID, "assets-not-enabled");
    }

    if (tx.nType != TRANSACTION_ASSET_REGISTER && tx.nType != TRANSACTION_ASSET_REISUE) {
        return state.DoS(100, false, REJECT_INVALID, "bad-assets-type");
    }

    CAssetTx assettx;
    if (!GetTxPayload(tx, assettx)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-assets-payload");
    }
    
    if (!CheckInputsHash(tx, assettx, state)) {
        std::cout << "bad-assets-inputsHash" << std::endl;
        return false;
    }
    
    return true;
}

namespace AustrabyteConsensus {
namespace Smartnodes {

uint256 RegistrationSigningHash(const Consensus::Params& params, const CProRegTx& payload)
{
    CHashWriter writer(SER_GETHASH, 0);
    writer << std::string("AustraByte/ProRegTx/v1") << params.hashGenesisBlock << ::SerializeHash(payload);
    return writer.GetHash();
}

bool CheckCandidateRegistration(const Consensus::Params& params, const CBlockIndex& parent,
                                const CCoinsView& parentCoins, bool coinsAuthenticated,
                                const CTransaction& tx, CandidateRegistration& result,
                                CValidationState& state)
{
    result = {};
    if (!Payments::IsProfile(params) || !coinsAuthenticated || !parent.phashBlock ||
        parent.nHeight < 0 || parent.nHeight == std::numeric_limits<int>::max() ||
        parent.GetBlockHash().IsNull() || parentCoins.GetBestBlock() != parent.GetBlockHash() ||
        (parent.nHeight == 0 && (parent.pprev || parent.GetBlockHash() != params.hashGenesisBlock)))
        return state.Error("AustraByte registration parent state unresolved");
    if (tx.nVersion != 3 || tx.nType != TRANSACTION_PROVIDER_REGISTER ||
        tx.IsCoinBase() || tx.vin.empty() || tx.vout.empty())
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-type");

    CProRegTx ptx;
    if (!GetTxPayload(tx, ptx) || ptx.nVersion != CProRegTx::CURRENT_VERSION ||
        ptx.nType != 0 || ptx.nMode != 0)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-payload");
    if (ptx.keyIDOwner.IsNull() || !ptx.pubKeyOperator.IsValid() || ptx.keyIDVoting.IsNull())
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-key");
    if (ptx.nOperatorReward != 0)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-operator-split");
    if (ptx.addr != CService() && (!ptx.addr.IsValid() || ptx.addr.GetPort() == 0 ||
                                  (!ptx.addr.IsIPv4() && !ptx.addr.IsIPv6())))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-service");
    CTxDestination payout;
    if ((!ptx.scriptPayout.IsPayToPublicKeyHash() && !ptx.scriptPayout.IsPayToScriptHash()) ||
        !ExtractDestination(ptx.scriptPayout, payout) ||
        payout == CTxDestination(ptx.keyIDOwner) || payout == CTxDestination(ptx.keyIDVoting))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registration-payee");

    const int64_t height = static_cast<int64_t>(parent.nHeight) + 1;
    const bool internal = ptx.collateralOutpoint.hash.IsNull();
    COutPoint outpoint = ptx.collateralOutpoint;
    CTxOut collateral;
    if (internal) {
        if (outpoint.n >= tx.vout.size())
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-index");
        collateral = tx.vout[outpoint.n];
        outpoint.hash = tx.GetHash();
        if (!ptx.vchSig.empty())
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-signature");
    } else {
        Coin coin;
        // An external reference must exist in the authenticated parent
        // UTXO set. Newly created in-block collateral uses the internal form.
        if (!parentCoins.GetCoin(outpoint, coin) || coin.IsSpent() ||
            coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(parent.nHeight))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-missing");
        collateral = coin.out;
    }
    // Registration uses the exact CURRENT tier, even during grace windows.
    // Collateral confirmations gate PAYMENT, not submission of registration.
    if (!RegistrationAmount(height, collateral.nValue))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-amount");
    CTxDestination collateralDest;
    if (collateral.scriptPubKey.IsUnspendable() || collateral.scriptPubKey.IsAssetScript() ||
        !ExtractDestination(collateral.scriptPubKey, collateralDest) ||
        collateralDest == CTxDestination(ptx.keyIDOwner) || collateralDest == CTxDestination(ptx.keyIDVoting))
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-destination");
    for (const auto& in : tx.vin) {
        if (in.prevout.IsNull() || in.prevout == outpoint)
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-spent");
    }
    if (!CheckInputsHash(tx, ptx, state))
        return false;
    if (!internal) {
        // Do not use CBitcoinAddress/GetKeyID: those depend on active Params().
        const auto* collateralKey = boost::get<CKeyID>(&collateralDest);
        std::string error;
        if (!collateralKey || collateralKey->IsNull() || ptx.vchSig.size() != 65 ||
            !CHashSigner::VerifyHash(RegistrationSigningHash(params, ptx), *collateralKey, ptx.vchSig, error))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-collateral-signature");
    }
    result.collateral = outpoint;
    result.amount = collateral.nValue;
    result.payload = std::move(ptx);
    return true;
}

namespace {
template <typename Payload>
uint256 ProviderUpdateHash(const Consensus::Params& params, const std::string& domain, const Payload& payload)
{
    CHashWriter writer(SER_GETHASH, 0);
    writer << domain << params.hashGenesisBlock << ::SerializeHash(payload);
    return writer.GetHash();
}
} // namespace

uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpServTx& payload)
{
    return ProviderUpdateHash(params, "AustraByte/ProUpServTx/v1", payload);
}

uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpRegTx& payload)
{
    return ProviderUpdateHash(params, "AustraByte/ProUpRegTx/v1", payload);
}

uint256 UpdateSigningHash(const Consensus::Params& params, const CProUpRevTx& payload)
{
    return ProviderUpdateHash(params, "AustraByte/ProUpRevTx/v1", payload);
}

bool CheckCandidateUpdate(const Consensus::Params& params, const CBlockIndex& parent,
                          const CDeterministicMNList& parentList, const CCoinsView& parentCoins,
                          bool listAuthenticated, bool coinsAuthenticated,
                          const CTransaction& tx, CandidateUpdate& result, CValidationState& state)
{
    result = {};
    if (!Payments::IsProfile(params) || !listAuthenticated || !coinsAuthenticated ||
        !parent.phashBlock || parent.nHeight < 0 || parent.nHeight == std::numeric_limits<int>::max() ||
        parent.GetBlockHash().IsNull() || parentList.GetBlockHash() != parent.GetBlockHash() ||
        parentList.GetHeight() != parent.nHeight || parentCoins.GetBestBlock() != parent.GetBlockHash())
        return state.Error("AustraByte update parent state unresolved");
    if (tx.nVersion != 3 || tx.IsCoinBase() || tx.vin.empty() || tx.vout.empty())
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-update-type");

    CProUpServTx service;
    CProUpRegTx registrar;
    CProUpRevTx revoke;
    uint256 id;
    switch (tx.nType) {
    case TRANSACTION_PROVIDER_UPDATE_SERVICE:
        if (!GetTxPayload(tx, service) || service.nVersion != CProUpServTx::CURRENT_VERSION ||
            !CheckInputsHash(tx, service, state))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-service-payload");
        id = service.proTxHash;
        break;
    case TRANSACTION_PROVIDER_UPDATE_REGISTRAR:
        if (!GetTxPayload(tx, registrar) || registrar.nVersion != CProUpRegTx::CURRENT_VERSION ||
            registrar.nMode != 0 || !CheckInputsHash(tx, registrar, state))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registrar-payload");
        id = registrar.proTxHash;
        break;
    case TRANSACTION_PROVIDER_UPDATE_REVOKE:
        if (!GetTxPayload(tx, revoke) || revoke.nVersion != CProUpRevTx::CURRENT_VERSION ||
            revoke.nReason > CProUpRevTx::REASON_LAST || !CheckInputsHash(tx, revoke, state))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-revocation-payload");
        id = revoke.proTxHash;
        break;
    default:
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-update-type");
    }
    const auto node = parentList.GetMN(id);
    if (id.IsNull() || !node)
        return state.DoS(100, false, REJECT_INVALID, "bad-abyte-update-node");
    if (!node->pdmnState || node->nOperatorReward != 0)
        return state.Error("AustraByte update node state unsupported or incomplete");
    const auto& old = *node->pdmnState;
    Coin coin;
    if (old.nRegisteredHeight <= 0 || old.nRegisteredHeight > parent.nHeight ||
        !RegistrationAmount(old.nRegisteredHeight, old.nCollateralAmount) ||
        old.keyIDOwner.IsNull() || old.keyIDVoting.IsNull() ||
        !parentCoins.GetCoin(node->collateralOutpoint, coin) || coin.IsSpent() ||
        coin.nHeight == 0 || coin.nHeight > static_cast<uint32_t>(old.nRegisteredHeight) ||
        coin.out.nValue != old.nCollateralAmount)
        return state.Error("AustraByte update collateral state inconsistent");
    for (const auto& in : tx.vin) {
        if (in.prevout.IsNull() || in.prevout == node->collateralOutpoint)
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-update-spent-collateral");
    }
    const int height = parent.nHeight + 1;
    auto updated = std::make_shared<CDeterministicMNState>(old);
    if (tx.nType == TRANSACTION_PROVIDER_UPDATE_SERVICE) {
        const auto& key = old.pubKeyOperator.Get();
        if (!key.IsValid() || !service.sig.IsValid() ||
            !service.sig.VerifyInsecure(key, UpdateSigningHash(params, service)))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-service-signature");
        if (service.addr == CService() || !service.addr.IsValid() || service.addr.GetPort() == 0 ||
            (!service.addr.IsIPv4() && !service.addr.IsIPv6()) || !service.scriptOperatorPayout.empty())
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-service-address-or-payout");
        const auto other = parentList.GetUniquePropertyMN(service.addr);
        if (other && other->proTxHash != id)
            return state.DoS(100, false, REJECT_DUPLICATE, "bad-abyte-update-duplicate-service");
        updated->addr = service.addr;
        updated->scriptOperatorPayout.clear();
        if (updated->nPoSeBanHeight != -1) {
            updated->nPoSePenalty = 0;
            updated->nPoSeBanHeight = -1;
            updated->nPoSeRevivedHeight = height;
        }
    } else if (tx.nType == TRANSACTION_PROVIDER_UPDATE_REGISTRAR) {
        std::string error;
        if (registrar.vchSig.size() != 65 ||
            !CHashSigner::VerifyHash(UpdateSigningHash(params, registrar), old.keyIDOwner, registrar.vchSig, error))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registrar-signature");
        CTxDestination payout, collateral;
        if (!registrar.pubKeyOperator.IsValid() || registrar.keyIDVoting.IsNull() ||
            (!registrar.scriptPayout.IsPayToPublicKeyHash() && !registrar.scriptPayout.IsPayToScriptHash()) ||
            !ExtractDestination(registrar.scriptPayout, payout) ||
            payout == CTxDestination(old.keyIDOwner) || payout == CTxDestination(registrar.keyIDVoting) ||
            !ExtractDestination(coin.out.scriptPubKey, collateral) ||
            collateral == CTxDestination(old.keyIDOwner) || collateral == CTxDestination(registrar.keyIDVoting))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-registrar-key-or-payout");
        const auto other = parentList.GetUniquePropertyMN(registrar.pubKeyOperator);
        if (other && other->proTxHash != id)
            return state.DoS(100, false, REJECT_DUPLICATE, "bad-abyte-update-duplicate-key");
        if (old.pubKeyOperator.Get() != registrar.pubKeyOperator) {
            updated->ResetOperatorFields();
            updated->BanIfNotBanned(height);
        }
        updated->pubKeyOperator.Set(registrar.pubKeyOperator);
        updated->keyIDVoting = registrar.keyIDVoting;
        updated->scriptPayout = registrar.scriptPayout;
    } else {
        const auto& key = old.pubKeyOperator.Get();
        if (!key.IsValid() || !revoke.sig.IsValid() ||
            !revoke.sig.VerifyInsecure(key, UpdateSigningHash(params, revoke)))
            return state.DoS(100, false, REJECT_INVALID, "bad-abyte-revocation-signature");
        updated->ResetOperatorFields();
        updated->BanIfNotBanned(height);
        updated->nRevocationReason = revoke.nReason;
    }
    // Updating an expired node never changes registration height, collateral
    // amount or the original deadline. Service revival does not revive an
    // expired collateral tier's payment eligibility.
    result.node = id;
    result.collateral = node->collateralOutpoint;
    result.updated = std::move(updated);
    return true;
}

} // namespace Smartnodes
} // namespace AustrabyteConsensus

bool CheckProRegTx(const CTransaction& tx, const CBlockIndex* pindexPrev, CValidationState& state)
{
    if (tx.nType != TRANSACTION_PROVIDER_REGISTER) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-type");
    }

    CProRegTx ptx;
    if (!GetTxPayload(tx, ptx)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-payload");
    }

    if (ptx.nVersion == 0 || ptx.nVersion > CProRegTx::CURRENT_VERSION) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-version");
    }
    if (ptx.nType != 0) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-type");
    }
    if (ptx.nMode != 0) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-mode");
    }

    if (ptx.keyIDOwner.IsNull() || !ptx.pubKeyOperator.IsValid() || ptx.keyIDVoting.IsNull()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-key-null");
    }
    if (!ptx.scriptPayout.IsPayToPublicKeyHash() && !ptx.scriptPayout.IsPayToScriptHash()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee");
    }

    CTxDestination payoutDest;
    if (!ExtractDestination(ptx.scriptPayout, payoutDest)) {
        // should not happen as we checked script types before
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee-dest");
    }
    // don't allow reuse of payout key for other keys (don't allow people to put the payee key onto an online server)
    if (payoutDest == CTxDestination(ptx.keyIDOwner) || payoutDest == CTxDestination(ptx.keyIDVoting)) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee-reuse");
    }

    // It's allowed to set addr to 0, which will put the MN into PoSe-banned state and require a ProUpServTx to be issues later
    // If any of both is set, it must be valid however
    if (ptx.addr != CService() && !CheckService(tx.GetHash(), ptx, state)) {
        return false;
    }

    if (ptx.nOperatorReward > 10000) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-operator-reward");
    }

    CTxDestination collateralTxDest;
    CKeyID keyForPayloadSig;
    COutPoint collateralOutpoint;
    Coin coin;
	SmartnodeCollaterals collaterals = Params().GetConsensus().nCollaterals;
    if (!ptx.collateralOutpoint.hash.IsNull()) {

        if (!GetUTXOCoin(ptx.collateralOutpoint, coin) || !collaterals.isValidCollateral(coin.out.nValue)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral");
        }

        if (!ExtractDestination(coin.out.scriptPubKey, collateralTxDest)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-dest");
        }

        // Extract key from collateral. This only works for P2PK and P2PKH collaterals and will fail for P2SH.
        // Issuer of this ProRegTx must prove ownership with this key by signing the ProRegTx
        if (!CBitcoinAddress(collateralTxDest).GetKeyID(keyForPayloadSig)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-pkh");
        }

        collateralOutpoint = ptx.collateralOutpoint;
    } else {
        if (ptx.collateralOutpoint.n >= tx.vout.size()) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-index");
        }
        if (!collaterals.isValidCollateral(tx.vout[ptx.collateralOutpoint.n].nValue)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral");
        }

        if (!ExtractDestination(tx.vout[ptx.collateralOutpoint.n].scriptPubKey, collateralTxDest)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-dest");
        }

        collateralOutpoint = COutPoint(tx.GetHash(), ptx.collateralOutpoint.n);
    }

    // don't allow reuse of collateral key for other keys (don't allow people to put the collateral key onto an online server)
    // this check applies to internal and external collateral, but internal collaterals are not necessarely a P2PKH
    if (collateralTxDest == CTxDestination(ptx.keyIDOwner) || collateralTxDest == CTxDestination(ptx.keyIDVoting)) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-reuse");
    }

    if (pindexPrev) {
        auto mnList = deterministicMNManager->GetListForBlock(pindexPrev);

        // only allow reusing of addresses when it's for the same collateral (which replaces the old MN)
        if (mnList.HasUniqueProperty(ptx.addr) && mnList.GetUniquePropertyMN(ptx.addr)->collateralOutpoint != collateralOutpoint) {
            return state.DoS(10, false, REJECT_DUPLICATE, "bad-protx-dup-addr");
        }

        // never allow duplicate keys, even if this ProTx would replace an existing MN
        if (mnList.HasUniqueProperty(ptx.keyIDOwner) || mnList.HasUniqueProperty(ptx.pubKeyOperator)) {
            return state.DoS(10, false, REJECT_DUPLICATE, "bad-protx-dup-key");
        }

        if (!deterministicMNManager->IsDIP3Enforced(pindexPrev->nHeight)) {
            if (ptx.keyIDOwner != ptx.keyIDVoting) {
                return state.DoS(10, false, REJECT_INVALID, "bad-protx-key-not-same");
            }
        }
    }

    if (!CheckInputsHash(tx, ptx, state)) {
        return false;
    }

    if (!keyForPayloadSig.IsNull()) {
        // collateral is not part of this ProRegTx, so we must verify ownership of the collateral
        if (!CheckStringSig(ptx, keyForPayloadSig, state)) {
            return false;
        }
    } else {
        // collateral is part of this ProRegTx, so we know the collateral is owned by the issuer
        if (!ptx.vchSig.empty()) {
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-sig");
        }
    }

    return true;
}

bool CheckProUpServTx(const CTransaction& tx, const CBlockIndex* pindexPrev, CValidationState& state)
{
    if (tx.nType != TRANSACTION_PROVIDER_UPDATE_SERVICE) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-type");
    }

    CProUpServTx ptx;
    if (!GetTxPayload(tx, ptx)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-payload");
    }

    if (ptx.nVersion == 0 || ptx.nVersion > CProRegTx::CURRENT_VERSION) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-version");
    }

    if (!CheckService(ptx.proTxHash, ptx, state)) {
        return false;
    }

    if (pindexPrev) {
        auto mnList = deterministicMNManager->GetListForBlock(pindexPrev);
        auto mn = mnList.GetMN(ptx.proTxHash);
        if (!mn) {
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-hash");
        }

        // don't allow updating to addresses already used by other MNs
        if (mnList.HasUniqueProperty(ptx.addr) && mnList.GetUniquePropertyMN(ptx.addr)->proTxHash != ptx.proTxHash) {
            return state.DoS(10, false, REJECT_DUPLICATE, "bad-protx-dup-addr");
        }

        if (ptx.scriptOperatorPayout != CScript()) {
            if (mn->nOperatorReward == 0) {
                // don't allow to set operator reward payee in case no operatorReward was set
                return state.DoS(10, false, REJECT_INVALID, "bad-protx-operator-payee");
            }
            if (!ptx.scriptOperatorPayout.IsPayToPublicKeyHash() && !ptx.scriptOperatorPayout.IsPayToScriptHash()) {
                return state.DoS(10, false, REJECT_INVALID, "bad-protx-operator-payee");
            }
        }

        // we can only check the signature if pindexPrev != nullptr and the MN is known
        if (!CheckInputsHash(tx, ptx, state)) {
            return false;
        }
        if (!CheckHashSig(ptx, mn->pdmnState->pubKeyOperator.Get(), state)) {
            return false;
        }
    }

    return true;
}

bool CheckProUpRegTx(const CTransaction& tx, const CBlockIndex* pindexPrev, CValidationState& state)
{
    if (tx.nType != TRANSACTION_PROVIDER_UPDATE_REGISTRAR) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-type");
    }

    CProUpRegTx ptx;
    if (!GetTxPayload(tx, ptx)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-payload");
    }

    if (ptx.nVersion == 0 || ptx.nVersion > CProRegTx::CURRENT_VERSION) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-version");
    }
    if (ptx.nMode != 0) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-mode");
    }

    if (!ptx.pubKeyOperator.IsValid() || ptx.keyIDVoting.IsNull()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-key-null");
    }
    if (!ptx.scriptPayout.IsPayToPublicKeyHash() && !ptx.scriptPayout.IsPayToScriptHash()) {
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee");
    }

    CTxDestination payoutDest;
    if (!ExtractDestination(ptx.scriptPayout, payoutDest)) {
        // should not happen as we checked script types before
        return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee-dest");
    }

    if (pindexPrev) {
        auto mnList = deterministicMNManager->GetListForBlock(pindexPrev);
        auto dmn = mnList.GetMN(ptx.proTxHash);
        if (!dmn) {
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-hash");
        }

        // don't allow reuse of payee key for other keys (don't allow people to put the payee key onto an online server)
        if (payoutDest == CTxDestination(dmn->pdmnState->keyIDOwner) || payoutDest == CTxDestination(ptx.keyIDVoting)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-payee-reuse");
        }

        Coin coin;
        if (!GetUTXOCoin(dmn->collateralOutpoint, coin)) {
            // this should never happen (there would be no dmn otherwise)
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-collateral");
        }

        // don't allow reuse of collateral key for other keys (don't allow people to put the collateral key onto an online server)
        CTxDestination collateralTxDest;
        if (!ExtractDestination(coin.out.scriptPubKey, collateralTxDest)) {
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-collateral-dest");
        }
        if (collateralTxDest == CTxDestination(dmn->pdmnState->keyIDOwner) || collateralTxDest == CTxDestination(ptx.keyIDVoting)) {
            return state.DoS(10, false, REJECT_INVALID, "bad-protx-collateral-reuse");
        }

        if (mnList.HasUniqueProperty(ptx.pubKeyOperator)) {
            auto otherDmn = mnList.GetUniquePropertyMN(ptx.pubKeyOperator);
            if (ptx.proTxHash != otherDmn->proTxHash) {
                return state.DoS(10, false, REJECT_DUPLICATE, "bad-protx-dup-key");
            }
        }

        if (!deterministicMNManager->IsDIP3Enforced(pindexPrev->nHeight)) {
            if (dmn->pdmnState->keyIDOwner != ptx.keyIDVoting) {
                return state.DoS(10, false, REJECT_INVALID, "bad-protx-key-not-same");
            }
        }

        if (!CheckInputsHash(tx, ptx, state)) {
            return false;
        }
        if (!CheckHashSig(ptx, dmn->pdmnState->keyIDOwner, state)) {
            return false;
        }
    }

    return true;
}

bool CheckProUpRevTx(const CTransaction& tx, const CBlockIndex* pindexPrev, CValidationState& state)
{
    if (tx.nType != TRANSACTION_PROVIDER_UPDATE_REVOKE) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-type");
    }

    CProUpRevTx ptx;
    if (!GetTxPayload(tx, ptx)) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-payload");
    }

    if (ptx.nVersion == 0 || ptx.nVersion > CProRegTx::CURRENT_VERSION) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-version");
    }

    // ptx.nReason < CProUpRevTx::REASON_NOT_SPECIFIED is always `false` since
    // ptx.nReason is unsigned and CProUpRevTx::REASON_NOT_SPECIFIED == 0
    if (ptx.nReason > CProUpRevTx::REASON_LAST) {
        return state.DoS(100, false, REJECT_INVALID, "bad-protx-reason");
    }

    if (pindexPrev) {
        auto mnList = deterministicMNManager->GetListForBlock(pindexPrev);
        auto dmn = mnList.GetMN(ptx.proTxHash);
        if (!dmn)
            return state.DoS(100, false, REJECT_INVALID, "bad-protx-hash");

        if (!CheckInputsHash(tx, ptx, state))
            return false;
        if (!CheckHashSig(ptx, dmn->pdmnState->pubKeyOperator.Get(), state))
            return false;
    }

    return true;
}

std::string CProRegTx::MakeSignString() const
{
    std::string s;

    // We only include the important stuff in the string form...

    CTxDestination destPayout;
    CBitcoinAddress addrPayout;
    std::string strPayout;
    if (ExtractDestination(scriptPayout, destPayout) && addrPayout.Set(destPayout)) {
        strPayout = addrPayout.ToString();
    } else {
        strPayout = HexStr(scriptPayout.begin(), scriptPayout.end());
    }

    s += strPayout + "|";
    s += strprintf("%d", nOperatorReward) + "|";
    s += CBitcoinAddress(keyIDOwner).ToString() + "|";
    s += CBitcoinAddress(keyIDVoting).ToString() + "|";

    // ... and also the full hash of the payload as a protection agains malleability and replays
    s += ::SerializeHash(*this).ToString();

    return s;
}

std::string CProRegTx::ToString() const
{
    CTxDestination dest;
    std::string payee = "unknown";
    if (ExtractDestination(scriptPayout, dest)) {
        payee = CBitcoinAddress(dest).ToString();
    }

    return strprintf("CProRegTx(nVersion=%d, collateralOutpoint=%s, addr=%s, nOperatorReward=%f, ownerAddress=%s, pubKeyOperator=%s, votingAddress=%s, scriptPayout=%s)",
        nVersion, collateralOutpoint.ToStringShort(), addr.ToString(), (double)nOperatorReward / 100, CBitcoinAddress(keyIDOwner).ToString(), pubKeyOperator.ToString(), CBitcoinAddress(keyIDVoting).ToString(), payee);
}

std::string CProUpServTx::ToString() const
{
    CTxDestination dest;
    std::string payee = "unknown";
    if (ExtractDestination(scriptOperatorPayout, dest)) {
        payee = CBitcoinAddress(dest).ToString();
    }

    return strprintf("CProUpServTx(nVersion=%d, proTxHash=%s, addr=%s, operatorPayoutAddress=%s)",
        nVersion, proTxHash.ToString(), addr.ToString(), payee);
}

std::string CProUpRegTx::ToString() const
{
    CTxDestination dest;
    std::string payee = "unknown";
    if (ExtractDestination(scriptPayout, dest)) {
        payee = CBitcoinAddress(dest).ToString();
    }

    return strprintf("CProUpRegTx(nVersion=%d, proTxHash=%s, pubKeyOperator=%s, votingAddress=%s, payoutAddress=%s)",
        nVersion, proTxHash.ToString(), pubKeyOperator.ToString(), CBitcoinAddress(keyIDVoting).ToString(), payee);
}

std::string CProUpRevTx::ToString() const
{
    return strprintf("CProUpRevTx(nVersion=%d, proTxHash=%s, nReason=%d)",
        nVersion, proTxHash.ToString(), nReason);
}

// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_CHAIN_PARAMS_H
#define AUSTRABYTE_DEVELOPMENT_CHAIN_PARAMS_H

#include "chainparams.h"
#include "consensus/austrabyte_genesis.h"
#include "consensus/austrabyte_network.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <stdexcept>

namespace AustrabyteConsensus {
namespace Network {

// An offline chain-parameter fixture, NOT a selectable daemon network.
// Do not register this in CreateChainParams or CreateBaseChainParams until
// monetary validation, payment scripts and startup isolation are integrated.
// Construct directly rather than inheriting any existing network's parameters.
class DevelopmentChainParams final : public CChainParams {
public:
    DevelopmentChainParams()
    {
        static_assert(!RUNTIME_ENABLED, "Offline profile must remain disabled");
        consensus = Consensus::Params{};
        consensus.fAustraByteMonetaryRules = true;
        strNetworkID = DEVELOPMENT_ID;
        std::copy(std::begin(DEVELOPMENT_MAGIC), std::end(DEVELOPMENT_MAGIC), pchMessageStart);
        nDefaultPort = P2P_PORT;

        genesis = BuildDevelopmentGenesis();
        consensus.hashGenesisBlock = genesis.GetHash();
        if (genesis.GetHash().GetHex() != DEVELOPMENT_GENESIS_BLOCK_ID ||
            genesis.hashMerkleRoot.GetHex() != DEVELOPMENT_GENESIS_MERKLE_ROOT) {
            throw std::runtime_error("AustraByte development genesis mismatch");
        }
        checkpointData.mapCheckpoints = {{0, consensus.hashGenesisBlock}};
        consensus.nMinimumChainWork.SetNull();
        consensus.defaultAssumeValid.SetNull();
        chainTxData = ChainTxData{0, 0, 0};

        vSeeds.clear();
        vFixedSeeds.clear();
        vSporkAddresses.clear();
        nMinSporkKeys = 1; // Never authorize zero signatures.
        strGlobalBurnAddress.clear();
        // No old founder destination. Actual multisig and burn scripts are
        // mandatory blockers before selecting this profile in a live node.
        consensus.nFounderPayment = FounderPayment({}, INT_MAX, std::string());
        consensus.nAssetsRewardShare = Consensus::AssetsRewardShare(0, 0, 0);

        base58Prefixes[PUBKEY_ADDRESS] = {PUBKEY_PREFIX};
        base58Prefixes[SCRIPT_ADDRESS] = {SCRIPT_PREFIX};
        base58Prefixes[SECRET_KEY] = {SECRET_PREFIX};
        base58Prefixes[EXT_PUBLIC_KEY].assign(std::begin(EXT_PUBLIC_PREFIX), std::end(EXT_PUBLIC_PREFIX));
        base58Prefixes[EXT_SECRET_KEY].assign(std::begin(EXT_SECRET_PREFIX), std::end(EXT_SECRET_PREFIX));
        nExtCoinType = 1; // Development derivation only; public coin type pending.

        consensus.nSubsidyHalvingInterval = REDUCTION_INTERVAL;
        consensus.nPowTargetSpacing = TARGET_SPACING;
        // Provisional inherited-compatible PoW limit and retarget window.
        consensus.powLimit = uint256S("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
        consensus.nPowTargetTimespan = 24 * 60 * 60;
        consensus.nPowDGWHeight = 60;
        consensus.DGWBlocksAvg = 60;
        consensus.fPowAllowMinDifficultyBlocks = false;
        consensus.fPowNoRetargeting = false;

        consensus.BIPCSVEnabled = true;
        consensus.BIP147Enabled = true;
        consensus.BIP34Enabled = true;
        consensus.BIP65Enabled = true;
        consensus.BIP66Enabled = true;
        consensus.DIP0001Enabled = true;
        consensus.DIP0003Enabled = false;
        consensus.DIP0008Enabled = false;
        consensus.nRuleChangeActivationThreshold = 1368;
        consensus.nMinerConfirmationWindow = 1440;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = 1199145601;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = 1230767999;

        consensus.nSmartnodePaymentsStartBlock = SMARTNODE_START;
        consensus.nSmartnodePaymentsIncreaseBlock = INT_MAX;
        consensus.nSmartnodePaymentsIncreasePeriod = 1;
        consensus.smartnodePaymentFixedBlock = SMARTNODE_START;
        // This legacy field counts registration age, NOT collateral UTXO
        // confirmations. The actual UTXO maturity check needs integration.
        consensus.nSmartnodeMinimumConfirmations = COLLATERAL_CONFIRMATIONS;
        consensus.nCollaterals = SmartnodeCollaterals(
            {{47199, 100000 * COIN}, {65199, 200000 * COIN},
             {86199, 350000 * COIN},
             {113199, 500000 * COIN}, {147199, 800000 * COIN},
             {188199, 1200000 * COIN}, {INT_MAX, 1800000 * COIN}},
            {{SMARTNODE_START - 1, 0}, {INT_MAX, 30}});
        // The inherited collateral class is not sufficient to enforce the
        // new grace period or current-height-only registration eligibility.
        consensus.nBudgetPaymentsStartBlock = INT_MAX;
        consensus.nSuperblockStartBlock = INT_MAX;
        consensus.nSuperblockStartHash.SetNull();
        consensus.nBudgetPaymentsCycleBlocks = 43200;
        consensus.nBudgetPaymentsWindowBlocks = 100;
        consensus.nSuperblockCycle = 43200;
        consensus.nGovernanceMinQuorum = 10;
        consensus.nGovernanceFilterElements = 20000;
        consensus.nAssetsForkBlock = INT_MAX;
        consensus.nInstantSendConfirmationsRequired = 6;
        consensus.nInstantSendKeepLock = 24;
        consensus.llmqs.clear();
        consensus.llmqTypeChainLocks = Consensus::LLMQ_NONE;
        consensus.llmqTypeInstantSend = Consensus::LLMQ_NONE;

        nPruneAfterHeight = 100000;
        fDefaultConsistencyChecks = true;
        fRequireStandard = true;
        fRequireRoutableExternalIP = false;
        fMineBlocksOnDemand = false;
        fAllowMultipleAddressesFromGroup = true;
        fAllowMultiplePorts = true;
        miningRequiresPeers = true;
        nPoolMinParticipants = 3;
        nPoolMaxParticipants = 5;
        nFulfilledRequestExpireTime = 3600;
        fBIP9CheckSmartnodesUpgraded = false;
    }
};

} // namespace Network
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_DEVELOPMENT_CHAIN_PARAMS_H

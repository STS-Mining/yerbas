// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NETWORK_PROFILE_H
#define AUSTRABYTE_NETWORK_PROFILE_H

#include "consensus/austrabyte.h"

namespace AustrabyteConsensus {
namespace Network {
// Approved branding and defaults; these do not select a live network.
constexpr char NAME[] = "AustraByte";
constexpr char TICKER[] = "ABYTE";
constexpr char DAEMON[] = "austrabyted";
constexpr char CLI[] = "austrabyte-cli";
constexpr char GUI[] = "austrabyte-qt";
constexpr char DATA_DIR[] = ".austrabyte";
constexpr char CONFIG_FILE[] = "austrabyte.conf";
constexpr int P2P_PORT = 17420;
constexpr int RPC_PORT = 17419;
constexpr int64_t COLLATERAL_GRACE_BLOCKS = AustrabyteConsensus::COLLATERAL_GRACE_BLOCKS;
constexpr Amount MIN_RELAY_FEE_PER_KB = COIN / 100;
constexpr int DECIMAL_PLACES = 8;
constexpr bool GOVERNANCE_SUBSIDY_ENABLED = false;
constexpr bool MINERS_RECEIVE_ALL_ORDINARY_FEES = true;
constexpr bool DEVELOPMENT_FUND_REQUIRES_MULTISIG = true;

// Provisional development-only identity. Public launch gets distinct magic
// and genesis, and a reviewed key/derivation namespace. Not CLI-selectable.
constexpr char DEVELOPMENT_ID[] = "austrabyte-dev";
constexpr unsigned char DEVELOPMENT_MAGIC[] = {0xa7, 0xb9, 0xe3, 0xd1};
constexpr unsigned char PUBKEY_PREFIX = 23;
constexpr unsigned char SCRIPT_PREFIX = 55;
constexpr unsigned char SECRET_PREFIX = 151;
constexpr unsigned char EXT_PUBLIC_PREFIX[] = {0x04, 0xab, 0x79, 0x20};
constexpr unsigned char EXT_SECRET_PREFIX[] = {0x04, 0xab, 0x75, 0xe6};
constexpr bool RUNTIME_ENABLED = false;

// Eligibility and reward-start history must be derived from the candidate
// chain's ancestry. Never infer either from peer connectivity or local flags.
enum class SmartnodeRewardState {
    Unresolved,
    BeforeActivation,
    WaitingForFirstEligible,
    Eligible,
    StartedWithoutEligible
};

// Height 8,800 is the earliest possible smartnode payout, not an automatic
// end to launch rewards. Once rewards have actually started on this chain,
// subsequent missing payees leave the smartnode share unissued.
// Ordinary fees are separate; an unknown/inconsistent state fails closed.
inline bool PayableAllocation(int64_t height, SmartnodeRewardState state,
                              SubsidyAllocation& allocation)
{
    allocation = {0, 0, 0, 0};
    if (height < 0) return false;
    if (height < SMARTNODE_START) {
        if (state != SmartnodeRewardState::BeforeActivation) return false;
        allocation = ScheduledAllocation(height);
        return true;
    }
    switch (state) {
    case SmartnodeRewardState::WaitingForFirstEligible:
        allocation = ScheduledAllocation(height);
        allocation.miner += allocation.smartnode;
        allocation.smartnode = 0;
        return true;
    case SmartnodeRewardState::Eligible:
        allocation = ScheduledAllocation(height);
        return true;
    case SmartnodeRewardState::StartedWithoutEligible:
        allocation = ScheduledAllocation(height);
        allocation.smartnode = 0;
        return true;
    default:
        return false;
    }
}
} // namespace Network
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NETWORK_PROFILE_H

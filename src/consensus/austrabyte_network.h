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
constexpr int64_t COLLATERAL_GRACE_BLOCKS = 43200;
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

// After activation, the absent smartnode share is never minted. Ordinary
// fees are separate from these subsidy amounts. Eligibility must come from
// authenticated candidate-chain state, not a miner's assertion.
inline SubsidyAllocation PayableAllocation(int64_t height, bool eligibleSmartnode)
{
    auto allocation = ScheduledAllocation(height);
    if (!eligibleSmartnode) allocation.smartnode = 0;
    return allocation;
}
} // namespace Network
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NETWORK_PROFILE_H

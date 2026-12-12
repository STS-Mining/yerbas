// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_CONSENSUS_RULES_H
#define AUSTRABYTE_CONSENSUS_RULES_H

#include <stdint.h>
#include <limits>

// Pure monetary rules for the future independent Austrabyte network.
// This header is not yet enabled by any chain parameters or block validator.
namespace AustrabyteConsensus {
using Amount = int64_t;
constexpr Amount COIN = 100000000LL;
constexpr Amount MAX_GROSS_ISSUANCE = 8400000000LL * COIN;
constexpr Amount INITIAL_SUBSIDY = 3000 * COIN;
constexpr int64_t TARGET_SPACING = 120;
constexpr int64_t REDUCTION_INTERVAL = 555555;
constexpr int64_t SMARTNODE_START = 8800;
constexpr int64_t COLLATERAL_GRACE_BLOCKS = 30 * 24 * 60 * 60 / TARGET_SPACING;
// Height 68,800 is a no-change milestone: launch collateral is already 200,000.
// Deadlines are exclusive: the outgoing tier stops qualifying at this height.
constexpr int64_t COLLATERAL_UPGRADE_DEADLINES[] = {86800, 107800, 134800, 168800, 209800};
constexpr Amount COLLATERAL_TIERS[] = {200000, 350000, 500000, 800000, 1200000, 1800000};
constexpr int COLLATERAL_UPGRADES = 5;

inline int64_t CollateralUpgradeStart(int upgrade)
{
    return upgrade >= 0 && upgrade < COLLATERAL_UPGRADES ?
        COLLATERAL_UPGRADE_DEADLINES[upgrade] - COLLATERAL_GRACE_BLOCKS : -1;
}

inline int CollateralTier(int64_t height)
{
    if (height < 0) return -1;
    int tier = 0;
    while (tier < COLLATERAL_UPGRADES && height >= CollateralUpgradeStart(tier)) ++tier;
    return tier;
}
constexpr int64_t COINBASE_MATURITY = 50;
constexpr int64_t COLLATERAL_CONFIRMATIONS = 50;
static_assert(INITIAL_SUBSIDY <= std::numeric_limits<Amount>::max() / 100,
              "subsidy percentage arithmetic must not overflow");
static_assert(INITIAL_SUBSIDY <= MAX_GROSS_ISSUANCE / REDUCTION_INTERVAL / 5,
              "geometric issuance upper bound must fit the gross supply cap");
static_assert(MAX_GROSS_ISSUANCE <= std::numeric_limits<Amount>::max() / 2,
              "two individually valid native amounts must fit in Amount");

inline bool MoneyRange(Amount value)
{
    return value >= 0 && value <= MAX_GROSS_ISSUANCE;
}

// Current block height, not the previous height. Genesis issues zero.
// Each era floors the previous subsidy times 4/5 in atomic units.
inline Amount SubsidyAtHeight(int64_t height)
{
    if (height <= 0) return 0;
    Amount subsidy = INITIAL_SUBSIDY;
    for (int64_t era = height / REDUCTION_INTERVAL; era > 0 && subsidy > 0; --era) {
        subsidy = subsidy * 4 / 5;
    }
    return subsidy;
}

// Scheduled upper bound, not observed UTXO supply or a running mint counter.
// The first era excludes genesis; burned/underclaimed amounts never add headroom.
inline Amount ScheduledGrossThroughHeight(int64_t height)
{
    if (height <= 0) return 0;
    Amount total = 0;
    Amount subsidy = INITIAL_SUBSIDY;
    int64_t eraBlocks = REDUCTION_INTERVAL - 1;
    while (height > 0 && subsidy > 0) {
        const int64_t blocks = height < eraBlocks ? height : eraBlocks;
        total += subsidy * blocks;
        height -= blocks;
        eraBlocks = REDUCTION_INTERVAL;
        subsidy = subsidy * 4 / 5;
    }
    return total;
}

struct SubsidyAllocation {
    Amount miner;
    Amount smartnode;
    Amount burn;
    Amount development;
};

// Scheduled allocation only. After activation this assumes an eligible node.
// The absent-payee policy and transaction fees are deliberately not selected here.
// Round non-miner shares down; the miner receives any atomic-unit remainder.
inline SubsidyAllocation ScheduledAllocation(int64_t height)
{
    const Amount subsidy = SubsidyAtHeight(height);
    const Amount burn = subsidy / 20;
    const Amount development = subsidy / 20;
    const Amount smartnode = height >= SMARTNODE_START ? subsidy * 3 / 10 : 0;
    return {subsidy - smartnode - burn - development, smartnode, burn, development};
}

// Compare already classified subsidy amounts, NOT scripts or a real coinbase.
// A validator must independently authenticate payees, fees, and eligibility.
inline bool MatchesScheduledAllocation(int64_t height, const SubsidyAllocation& actual)
{
    if (height <= 0) return false;
    const SubsidyAllocation expected = ScheduledAllocation(height);
    return actual.miner == expected.miner && actual.smartnode == expected.smartnode &&
           actual.burn == expected.burn && actual.development == expected.development;
}

inline Amount RequiredCollateral(int64_t height)
{
    const int tier = CollateralTier(height);
    return tier < 0 ? 0 : COLLATERAL_TIERS[tier] * COIN;
}

// Spend height minus creation height, consistent with Bitcoin-style maturity.
inline bool MatureCoinbase(int64_t creationHeight, int64_t spendHeight)
{
    return creationHeight > 0 && spendHeight >= creationHeight &&
           spendHeight - creationHeight >= COINBASE_MATURITY;
}

// Confirmations of the collateral UTXO at the observed tip (inclusive).
// This is distinct from any additional deterministic registration/PoSe rules.
inline bool HasCollateralConfirmations(int64_t collateralHeight, int64_t tipHeight)
{
    return collateralHeight > 0 && tipHeight >= collateralHeight &&
           tipHeight - collateralHeight >= COLLATERAL_CONFIRMATIONS - 1;
}

enum class AssetOperation { Main, Sub, Unique, Reissue, Transfer };

// Reject an unsupported operation; a negative result must never be charged.
inline bool AssetBurnCharge(AssetOperation operation, Amount& charge)
{
    switch (operation) {
    case AssetOperation::Main: charge = 10000 * COIN; return true;
    case AssetOperation::Sub: charge = 2500 * COIN; return true;
    case AssetOperation::Unique: charge = 500 * COIN; return true;
    case AssetOperation::Reissue: charge = 1000 * COIN; return true;
    case AssetOperation::Transfer: charge = 0; return true;
    }
    charge = -1;
    return false;
}
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_CONSENSUS_RULES_H

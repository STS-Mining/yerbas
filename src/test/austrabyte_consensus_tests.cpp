// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte.h"

#ifdef AUSTRABYTE_STANDALONE_TEST
#define BOOST_TEST_MODULE AustrabyteConsensus
#include <boost/test/included/unit_test.hpp>
#else
#include <boost/test/unit_test.hpp>
#endif

namespace A = AustrabyteConsensus;

BOOST_AUTO_TEST_SUITE(austrabyte_consensus_tests)

BOOST_AUTO_TEST_CASE(genesis_and_reduction_boundaries)
{
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(-1), 0);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(0), 0);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(1), 300000000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(555554), 300000000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(555555), 240000000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(1111109), 240000000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(1111110), 192000000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(1666665), 153600000000LL);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(63888824), 1);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(63888825), 0);
    BOOST_CHECK_EQUAL(A::SubsidyAtHeight(std::numeric_limits<int64_t>::max()), 0);
}

BOOST_AUTO_TEST_CASE(launch_and_smartnode_allocations)
{
    for (int64_t height : {1, 8799}) {
        const auto r = A::ScheduledAllocation(height);
        BOOST_CHECK_EQUAL(r.miner, 270000000000LL);
        BOOST_CHECK_EQUAL(r.smartnode, 0);
        BOOST_CHECK_EQUAL(r.burn, 15000000000LL);
        BOOST_CHECK_EQUAL(r.development, 15000000000LL);
    }
    for (int64_t height : {8800, 8801, 555554}) {
        const auto r = A::ScheduledAllocation(height);
        BOOST_CHECK_EQUAL(r.miner, 180000000000LL);
        BOOST_CHECK_EQUAL(r.smartnode, 90000000000LL);
        BOOST_CHECK_EQUAL(r.burn, 15000000000LL);
        BOOST_CHECK_EQUAL(r.development, 15000000000LL);
    }
    const auto r = A::ScheduledAllocation(555555);
    BOOST_CHECK_EQUAL(r.miner, 144000000000LL);
    BOOST_CHECK_EQUAL(r.smartnode, 72000000000LL);
    BOOST_CHECK_EQUAL(r.burn, 12000000000LL);
    BOOST_CHECK_EQUAL(r.development, 12000000000LL);
}

BOOST_AUTO_TEST_CASE(reject_incorrect_classified_subsidy_amounts)
{
    const int64_t height = 8800;
    const auto correct = A::ScheduledAllocation(height);
    BOOST_CHECK(A::MatchesScheduledAllocation(height, correct));
    auto bad = correct;
    ++bad.miner;
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    bad = correct;
    --bad.burn; ++bad.miner;
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    bad = correct;
    bad.smartnode = 0;
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    bad = correct;
    --bad.development; ++bad.miner;
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    bad = correct;
    bad.miner = -1;
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    bad = correct;
    bad.miner = std::numeric_limits<A::Amount>::max();
    BOOST_CHECK(!A::MatchesScheduledAllocation(height, bad));
    BOOST_CHECK(!A::MatchesScheduledAllocation(8799, correct));
    BOOST_CHECK(!A::MatchesScheduledAllocation(0, A::ScheduledAllocation(0)));
}

BOOST_AUTO_TEST_CASE(lifetime_issuance_and_rounding)
{
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(0), 0);
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(8799), 2639700000000000LL);
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(99999), 29999700000000000LL);
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(555554), 166666200000000000LL);
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(555555), 166666440000000000LL);
    A::Amount previous = 0;
    for (int64_t era = 0; era <= 116; ++era) {
        const int64_t height = era == 0 ? 1 : era * 555555;
        for (const int64_t h : {height, height + 1, height + 555554}) {
            const auto subsidy = A::SubsidyAtHeight(h);
            const auto r = A::ScheduledAllocation(h);
            BOOST_CHECK(r.miner >= 0 && r.smartnode >= 0 && r.burn >= 0 && r.development >= 0);
            BOOST_CHECK_EQUAL(r.miner + r.smartnode + r.burn + r.development, subsidy);
            const auto total = A::ScheduledGrossThroughHeight(h);
            BOOST_CHECK(A::MoneyRange(total));
            BOOST_CHECK_EQUAL(total - A::ScheduledGrossThroughHeight(h - 1), subsidy);
        }
        const auto total = A::ScheduledGrossThroughHeight(height);
        BOOST_CHECK(total >= previous);
        previous = total;
    }
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(63888824), 833332199897222325LL);
    BOOST_CHECK_EQUAL(A::ScheduledGrossThroughHeight(std::numeric_limits<int64_t>::max()), 833332199897222325LL);
    BOOST_CHECK_EQUAL(A::MAX_GROSS_ISSUANCE, 840000000000000000LL);
    BOOST_CHECK(A::MoneyRange(A::MAX_GROSS_ISSUANCE));
    BOOST_CHECK(!A::MoneyRange(A::MAX_GROSS_ISSUANCE + 1));
    BOOST_CHECK(!A::MoneyRange(-1));
    BOOST_CHECK(!A::MoneyRange(std::numeric_limits<A::Amount>::max()));
}

BOOST_AUTO_TEST_CASE(collateral_tier_boundaries)
{
    const A::Amount coins[] = {100000, 200000, 350000, 500000, 800000, 1200000, 1800000};
    BOOST_CHECK_EQUAL(A::TARGET_SPACING, 120);
    BOOST_CHECK_EQUAL(A::COLLATERAL_GRACE_BLOCKS, 21600);
    BOOST_CHECK_EQUAL(A::COLLATERAL_GRACE_BLOCKS * A::TARGET_SPACING, 30 * 24 * 60 * 60);
    BOOST_CHECK_EQUAL(A::RequiredCollateral(-1), 0);
    const int64_t starts[] = {0, 47200, 65200, 86200, 113200, 147200, 188200};
    for (int64_t year = 0; year <= 6; ++year) {
        const int64_t h = starts[year];
        BOOST_CHECK_EQUAL(A::RequiredCollateral(h), coins[year] * 100000000LL);
        if (year > 0) BOOST_CHECK_EQUAL(A::RequiredCollateral(h - 1), coins[year - 1] * 100000000LL);
        BOOST_CHECK_EQUAL(A::RequiredCollateral(h + 1), coins[year] * 100000000LL);
    }
    BOOST_CHECK_EQUAL(A::RequiredCollateral(std::numeric_limits<int64_t>::max()), 180000000000000LL);
}

BOOST_AUTO_TEST_CASE(maturity_and_confirmation_boundaries)
{
    BOOST_CHECK(!A::MatureCoinbase(1, 50));
    BOOST_CHECK(A::MatureCoinbase(1, 51));
    BOOST_CHECK(A::MatureCoinbase(1, 52));
    BOOST_CHECK(!A::MatureCoinbase(1, 0));
    BOOST_CHECK(!A::MatureCoinbase(0, 1000));
    BOOST_CHECK(!A::MatureCoinbase(std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()));
    BOOST_CHECK(!A::HasCollateralConfirmations(100, 148));
    BOOST_CHECK(A::HasCollateralConfirmations(100, 149));
    BOOST_CHECK(A::HasCollateralConfirmations(100, 150));
    BOOST_CHECK(!A::HasCollateralConfirmations(100, 99));
    BOOST_CHECK(!A::HasCollateralConfirmations(0, 1000));
    BOOST_CHECK(!A::HasCollateralConfirmations(std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()));
}

BOOST_AUTO_TEST_CASE(asset_burn_charges)
{
    A::Amount charge = -1;
    const struct { A::AssetOperation operation; A::Amount expected; } cases[] = {
        {A::AssetOperation::Main, 1000000000000LL},
        {A::AssetOperation::Sub, 250000000000LL},
        {A::AssetOperation::Unique, 50000000000LL},
        {A::AssetOperation::Reissue, 100000000000LL},
        {A::AssetOperation::Transfer, 0},
    };
    for (const auto& c : cases) {
        BOOST_REQUIRE(A::AssetBurnCharge(c.operation, charge));
        BOOST_CHECK_EQUAL(charge, c.expected);
    }
    BOOST_CHECK(!A::AssetBurnCharge(static_cast<A::AssetOperation>(99), charge));
    BOOST_CHECK_EQUAL(charge, -1);
}

BOOST_AUTO_TEST_SUITE_END()

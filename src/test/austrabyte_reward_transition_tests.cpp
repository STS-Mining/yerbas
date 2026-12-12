// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_network.h"

#ifdef AUSTRABYTE_STANDALONE_TEST
#define BOOST_TEST_MODULE AustrabyteRewardTransition
#include <boost/test/included/unit_test.hpp>
#else
#include <boost/test/unit_test.hpp>
#endif

namespace A = AustrabyteConsensus;
namespace N = AustrabyteConsensus::Network;
using State = N::SmartnodeRewardState;

BOOST_AUTO_TEST_SUITE(austrabyte_reward_transition_tests)

BOOST_AUTO_TEST_CASE(launch_continues_until_first_eligible_node)
{
    A::SubsidyAllocation out{};
    for (int64_t h : {1, 99999}) {
        BOOST_REQUIRE(N::PayableAllocation(h, State::BeforeActivation, out));
        BOOST_CHECK_EQUAL(out.miner, 2700 * A::COIN);
        BOOST_CHECK_EQUAL(out.smartnode, 0);
        BOOST_CHECK_EQUAL(out.burn, 150 * A::COIN);
        BOOST_CHECK_EQUAL(out.development, 150 * A::COIN);
    }
    for (int64_t h : {100000, 100001, 525600, 555554}) {
        BOOST_REQUIRE(N::PayableAllocation(h, State::WaitingForFirstEligible, out));
        BOOST_CHECK_EQUAL(out.miner, 2700 * A::COIN);
        BOOST_CHECK_EQUAL(out.smartnode, 0);
        BOOST_CHECK_EQUAL(out.burn, 150 * A::COIN);
        BOOST_CHECK_EQUAL(out.development, 150 * A::COIN);
    }
    BOOST_REQUIRE(N::PayableAllocation(555555, State::WaitingForFirstEligible, out));
    BOOST_CHECK_EQUAL(out.miner, 2160 * A::COIN);
    BOOST_CHECK_EQUAL(out.burn, 120 * A::COIN);
    BOOST_CHECK_EQUAL(out.development, 120 * A::COIN);
}

BOOST_AUTO_TEST_CASE(first_eligible_and_later_absence)
{
    A::SubsidyAllocation out{};
    for (int64_t h : {100000, 100001, 555554}) {
        BOOST_REQUIRE(N::PayableAllocation(h, State::Eligible, out));
        BOOST_CHECK_EQUAL(out.miner, 1800 * A::COIN);
        BOOST_CHECK_EQUAL(out.smartnode, 900 * A::COIN);
        BOOST_REQUIRE(N::PayableAllocation(h, State::StartedWithoutEligible, out));
        BOOST_CHECK_EQUAL(out.miner, 1800 * A::COIN);
        BOOST_CHECK_EQUAL(out.smartnode, 0);
        BOOST_CHECK_EQUAL(out.burn, 150 * A::COIN);
        BOOST_CHECK_EQUAL(out.development, 150 * A::COIN);
    }
}

BOOST_AUTO_TEST_CASE(reject_unknown_or_inconsistent_state)
{
    A::SubsidyAllocation out{1, 2, 3, 4};
    for (int64_t h : {-1, 0, 99999, 100000, 555555}) {
        BOOST_CHECK(!N::PayableAllocation(h, State::Unresolved, out));
        BOOST_CHECK_EQUAL(out.miner + out.smartnode + out.burn + out.development, 0);
    }
    BOOST_CHECK(!N::PayableAllocation(-1, State::BeforeActivation, out));
    for (State state : {State::WaitingForFirstEligible, State::Eligible, State::StartedWithoutEligible}) {
        BOOST_CHECK(!N::PayableAllocation(99999, state, out));
    }
    BOOST_CHECK(!N::PayableAllocation(100000, State::BeforeActivation, out));
    BOOST_CHECK(!N::PayableAllocation(100000, static_cast<State>(99), out));
}

BOOST_AUTO_TEST_CASE(conservation_across_subsidy_eras)
{
    for (int64_t era = 0; era <= 116; ++era) {
        const int64_t h = era == 0 ? 100000 : era * A::REDUCTION_INTERVAL;
        const auto scheduled = A::ScheduledAllocation(h);
        for (State state : {State::WaitingForFirstEligible, State::Eligible, State::StartedWithoutEligible}) {
            A::SubsidyAllocation out{};
            BOOST_REQUIRE(N::PayableAllocation(h, state, out));
            BOOST_CHECK(out.miner >= 0 && out.smartnode >= 0 && out.burn >= 0 && out.development >= 0);
            BOOST_CHECK_EQUAL(out.burn, scheduled.burn);
            BOOST_CHECK_EQUAL(out.development, scheduled.development);
            const A::Amount sum = out.miner + out.smartnode + out.burn + out.development;
            const A::Amount unissued = state == State::StartedWithoutEligible ? scheduled.smartnode : 0;
            BOOST_CHECK_EQUAL(sum + unissued, A::SubsidyAtHeight(h));
            BOOST_CHECK_EQUAL(out.smartnode, state == State::Eligible ? scheduled.smartnode : 0);
            BOOST_CHECK_EQUAL(out.miner, scheduled.miner + (state == State::WaitingForFirstEligible ? scheduled.smartnode : 0));
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

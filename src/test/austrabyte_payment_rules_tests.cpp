// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_payment_rules.h"
#ifdef AUSTRABYTE_STANDALONE_TEST
#define BOOST_TEST_MODULE AustrabytePaymentRules
#include <boost/test/included/unit_test.hpp>
#else
#include <boost/test/unit_test.hpp>
#endif
#include <limits>

namespace A = AustrabyteConsensus;
namespace C = AustrabyteConsensus::Coinbase;
namespace {
C::Script P2SH(unsigned char byte) {
    C::Script s{0xa9, 0x14}; s.insert(s.end(), 20, byte); s.push_back(0x87); return s;
}
C::Context Fixture(int64_t h, C::History history, C::Payee payee, A::Amount fees = 0) {
    return {h, history, payee, fees, 0, P2SH(1), payee == C::Payee::Eligible ? P2SH(2) : C::Script{}};
}
}
BOOST_AUTO_TEST_SUITE(austrabyte_payment_rules_tests)
BOOST_AUTO_TEST_CASE(all_eras_and_reward_states)
{
    for (int64_t era = 0; era <= 116; ++era) {
        const int64_t height = era == 0 ? A::SMARTNODE_START : era * A::REDUCTION_INTERVAL;
        for (auto history : {C::History::NotStarted, C::History::Started}) {
            for (auto payee : {C::Payee::Eligible, C::Payee::Absent}) {
                auto c = Fixture(height, history, payee, 7);
                C::Plan plan{};
                BOOST_REQUIRE(C::Build(c, P2SH(3), plan) == C::Error::Ok);
                BOOST_CHECK(C::CheckMandatoryOutputs(height, c.fund, plan.outputs) == C::Error::Ok);
            }
        }
    }
    for (int64_t h : {int64_t{1}, A::SMARTNODE_START - 1}) {
        auto c = Fixture(h, C::History::NotStarted, C::Payee::NotApplicable);
        C::Plan plan{};
        BOOST_REQUIRE(C::Build(c, P2SH(3), plan) == C::Error::Ok);
        BOOST_CHECK(C::CheckMandatoryOutputs(h, c.fund, plan.outputs) == C::Error::Ok);
        plan.outputs.push_back({900 * A::COIN, P2SH(2)});
        BOOST_CHECK(C::CheckMandatoryOutputs(h, c.fund, plan.outputs) != C::Error::Ok);
    }
}
BOOST_AUTO_TEST_CASE(mandatory_destinations_and_amount_bounds)
{
    auto c = Fixture(A::SMARTNODE_START, C::History::NotStarted, C::Payee::Eligible);
    C::Plan plan{};
    BOOST_REQUIRE(C::Build(c, P2SH(3), plan) == C::Error::Ok);
    const auto check = [&](const std::vector<C::Output>& outputs) {
        return C::CheckMandatoryOutputs(c.height, c.fund, outputs);
    };
    BOOST_CHECK(check(plan.outputs) == C::Error::Ok);
    BOOST_CHECK(C::CheckMandatoryOutputs(c.height, {}, plan.outputs) == C::Error::BadScript);
    BOOST_CHECK(C::CheckMandatoryOutputs(0, c.fund, plan.outputs) == C::Error::BadContext);
    BOOST_CHECK(check({}) == C::Error::BadOutputs);
    for (std::size_t i = 1; i < plan.outputs.size(); ++i) {
        auto bad = plan.outputs; ++bad[i].amount; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
        bad = plan.outputs; --bad[i].amount; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
        bad = plan.outputs; bad[i].script = {}; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    }
    auto bad = plan.outputs; bad.erase(bad.begin() + 1); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad.erase(bad.begin() + 2); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[2].script = P2SH(9); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[1].script = {0x6a, 0}; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[0].amount--; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[0].amount = A::MAX_GROSS_ISSUANCE; BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[0].amount = std::numeric_limits<A::Amount>::max(); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[0].amount = std::numeric_limits<A::Amount>::min(); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad[0].script.resize(C::MAX_MINER_SCRIPT + 1); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
    bad = plan.outputs; bad.push_back({0, P2SH(3)}); BOOST_CHECK(check(bad) == C::Error::BadOutputs);
}
BOOST_AUTO_TEST_CASE(precheck_is_not_full_reward_validation)
{
    auto c = Fixture(A::SMARTNODE_START, C::History::NotStarted, C::Payee::Eligible);
    C::Plan plan{}; C::History next{};
    BOOST_REQUIRE(C::Build(c, P2SH(3), plan) == C::Error::Ok);
    // Only the authenticated state and actual fees distinguish these cases.
    auto bad = plan.outputs; bad.pop_back();
    BOOST_CHECK(C::CheckMandatoryOutputs(c.height, c.fund, bad) == C::Error::Ok);
    BOOST_CHECK(C::Validate(c, bad, next) != C::Error::Ok);
    bad = plan.outputs; ++bad[0].amount;
    BOOST_CHECK(C::CheckMandatoryOutputs(c.height, c.fund, bad) == C::Error::Ok);
    BOOST_CHECK(C::Validate(c, bad, next) != C::Error::Ok);
    bad = plan.outputs; bad.back().script = P2SH(9);
    BOOST_CHECK(C::CheckMandatoryOutputs(c.height, c.fund, bad) == C::Error::Ok);
    BOOST_CHECK(C::Validate(c, bad, next) != C::Error::Ok);
}
BOOST_AUTO_TEST_SUITE_END()

// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_coinbase.h"
#ifdef AUSTRABYTE_STANDALONE_TEST
#define BOOST_TEST_MODULE AustrabyteCoinbase
#include <boost/test/included/unit_test.hpp>
#else
#include <boost/test/unit_test.hpp>
#endif
#include <algorithm>
#include <limits>

namespace A = AustrabyteConsensus;
namespace C = AustrabyteConsensus::Coinbase;
using C::Error;
using C::History;
using C::Payee;

namespace {
// Synthetic test scripts only; not actual development-fund destinations.
C::Script P2SH(unsigned char fill) {
    C::Script s{0xa9, 0x14};
    s.insert(s.end(), 20, fill);
    s.push_back(0x87);
    return s;
}
C::Script P2PKH(unsigned char fill) {
    C::Script s{0x76, 0xa9, 0x14};
    s.insert(s.end(), 20, fill);
    s.insert(s.end(), {0x88, 0xac});
    return s;
}
C::Context ContextAt(int64_t h, History prior, Payee payee, A::Amount fees = 0) {
    return {h, prior, payee, fees, 0, P2SH(0x11), payee == Payee::Eligible ? P2PKH(0x22) : C::Script{}};
}
void Good(const C::Context& c, const C::Plan& p) {
    History next = History::Unresolved;
    BOOST_CHECK(C::Validate(c, p.outputs, next) == Error::Ok);
    BOOST_CHECK(next == p.next);
}
void Bad(const C::Context& c, const std::vector<C::Output>& outputs) {
    History next = History::Started;
    BOOST_CHECK(C::Validate(c, outputs, next) != Error::Ok);
    BOOST_CHECK(next == History::Unresolved);
}
}

BOOST_AUTO_TEST_SUITE(austrabyte_coinbase_tests)
BOOST_AUTO_TEST_CASE(launch_and_first_payee) {
    const C::Script miner = P2PKH(0x33);
    for (int64_t h : {1, 99999, 100000, 120000, 555554}) {
        auto c = ContextAt(h, History::NotStarted, h < A::SMARTNODE_START ? Payee::NotApplicable : Payee::Absent, 2 * A::COIN);
        C::Plan p{};
        BOOST_REQUIRE(C::Build(c, miner, p) == Error::Ok);
        BOOST_REQUIRE_EQUAL(p.outputs.size(), 3U);
        BOOST_CHECK_EQUAL(p.outputs[0].amount, 2702 * A::COIN);
        BOOST_CHECK_EQUAL(p.outputs[1].amount, 150 * A::COIN);
        BOOST_CHECK_EQUAL(p.outputs[2].amount, 150 * A::COIN);
        BOOST_CHECK(p.outputs[1].script == C::Script{0x6a});
        BOOST_CHECK(p.outputs[2].script == c.fund);
        BOOST_CHECK_EQUAL(p.issued, 3000 * A::COIN);
        BOOST_CHECK(p.next == History::NotStarted);
        Good(c, p);
    }
    auto c = ContextAt(120001, History::NotStarted, Payee::Eligible, 2 * A::COIN);
    C::Plan p{};
    BOOST_REQUIRE(C::Build(c, miner, p) == Error::Ok);
    BOOST_REQUIRE_EQUAL(p.outputs.size(), 4U);
    BOOST_CHECK_EQUAL(p.outputs[0].amount, 1802 * A::COIN);
    BOOST_CHECK_EQUAL(p.outputs[3].amount, 900 * A::COIN);
    BOOST_CHECK(p.outputs[3].script == c.smartnode);
    BOOST_CHECK(p.next == History::Started);
    Good(c, p);
}

BOOST_AUTO_TEST_CASE(outage_and_competing_parent_histories) {
    const auto miner = P2PKH(0x33);
    auto waiting = ContextAt(120002, History::NotStarted, Payee::Absent);
    auto outage = ContextAt(120002, History::Started, Payee::Absent);
    C::Plan a{}, b{};
    BOOST_REQUIRE(C::Build(waiting, miner, a) == Error::Ok);
    BOOST_REQUIRE(C::Build(outage, miner, b) == Error::Ok);
    BOOST_CHECK_EQUAL(a.outputs[0].amount, 2700 * A::COIN);
    BOOST_CHECK_EQUAL(b.outputs[0].amount, 1800 * A::COIN);
    BOOST_CHECK_EQUAL(a.issued, 3000 * A::COIN);
    BOOST_CHECK_EQUAL(b.issued, 2100 * A::COIN);
    BOOST_CHECK(a.next == History::NotStarted);
    BOOST_CHECK(b.next == History::Started);
    Good(waiting, a); Good(outage, b);
    Bad(waiting, b.outputs); Bad(outage, a.outputs);
    auto restored = ContextAt(120003, b.next, Payee::Eligible);
    BOOST_REQUIRE(C::Build(restored, miner, b) == Error::Ok);
    BOOST_CHECK_EQUAL(b.outputs.back().amount, 900 * A::COIN);
    Good(restored, b);
}

BOOST_AUTO_TEST_CASE(malformed_outputs_and_redirects) {
    const auto c = ContextAt(100000, History::NotStarted, Payee::Eligible, 5 * A::COIN);
    C::Plan p{};
    BOOST_REQUIRE(C::Build(c, P2PKH(0x33), p) == Error::Ok);
    Good(c, p);
    for (std::size_t j = 0; j < p.outputs.size(); ++j) {
        auto x = p.outputs; ++x[j].amount; Bad(c, x);
        x = p.outputs; --x[j].amount; Bad(c, x);
        x = p.outputs; x[j].amount = -1; Bad(c, x);
        x = p.outputs; x[j].amount = std::numeric_limits<A::Amount>::max(); Bad(c, x);
        x = p.outputs; x.erase(x.begin() + j); Bad(c, x);
        if (j != 0) {
            x = p.outputs; x[j].script = P2PKH(0x99); Bad(c, x);
            x = p.outputs; ++x[0].amount; --x[j].amount; Bad(c, x);
        }
    }
    auto x = p.outputs; x.push_back({0, P2PKH(0x99)}); Bad(c, x);
    x = p.outputs; x.push_back(p.outputs[1]); Bad(c, x);
    x = p.outputs; std::swap(x[1], x[2]); Bad(c, x);
    x = p.outputs; x[1].script = {0x6a, 0x00}; Bad(c, x);
    x = p.outputs; x[0].amount += c.fees; Bad(c, x);
    x = p.outputs; x[0].script.resize(C::MAX_MINER_SCRIPT + 1); Bad(c, x);
    Bad(c, {});
    auto absent = ContextAt(100000, History::Started, Payee::Absent, c.fees);
    Bad(absent, p.outputs);
}

BOOST_AUTO_TEST_CASE(context_and_fee_bounds) {
    const auto miner = P2PKH(0x33);
    auto c = ContextAt(100000, History::NotStarted, Payee::Absent);
    C::Plan p{};
    BOOST_REQUIRE(C::Build(c, miner, p) == Error::Ok);
    const auto valid = p.outputs;
    for (A::Amount fee : std::vector<A::Amount>{-1, std::numeric_limits<A::Amount>::max(), A::MAX_GROSS_ISSUANCE}) {
        auto x = c; x.fees = fee;
        BOOST_CHECK(C::Build(x, miner, p) == Error::BadFees);
        BOOST_CHECK(p.outputs.empty()); Bad(x, valid);
    }
    auto x = c; x.fees = A::MAX_GROSS_ISSUANCE - 3000 * A::COIN;
    BOOST_REQUIRE(C::Build(x, miner, p) == Error::Ok); Good(x, p);
    ++x.fees; BOOST_CHECK(C::Build(x, miner, p) == Error::BadFees);
    x = c; x.specialFees = 1; Bad(x, valid);
    x = c; x.fund.clear(); Bad(x, valid);
    x = c; x.fund = C::BurnScript(); Bad(x, valid);
    x = c; x.previous = History::Unresolved; Bad(x, valid);
    x = c; x.previous = static_cast<History>(99); Bad(x, valid);
    x = c; x.payee = Payee::Unresolved; Bad(x, valid);
    x = c; x.payee = static_cast<Payee>(99); Bad(x, valid);
    x = c; x.smartnode = P2PKH(0x22); Bad(x, valid);
    x = c; x.payee = Payee::Eligible; Bad(x, valid);
    x.smartnode = C::BurnScript(); Bad(x, valid);
    for (int64_t h : {-1, 0, 99999}) { x = c; x.height = h; Bad(x, valid); }
    x = ContextAt(1, History::Started, Payee::NotApplicable); Bad(x, valid);
}

BOOST_AUTO_TEST_CASE(all_subsidy_eras_and_terminal_history) {
    const auto miner = P2PKH(0x33);
    for (int64_t era = 0; era <= 116; ++era) {
        const int64_t h = era == 0 ? 100000 : era * A::REDUCTION_INTERVAL;
        for (History prior : {History::NotStarted, History::Started}) {
            for (Payee payee : {Payee::Absent, Payee::Eligible}) {
                const auto c = ContextAt(h, prior, payee, 7);
                const auto scheduled = A::ScheduledAllocation(h);
                C::Plan p{};
                BOOST_REQUIRE(C::Build(c, miner, p) == Error::Ok);
                A::Amount total = 0;
                for (const auto& output : p.outputs) total += output.amount;
                const auto unissued = prior == History::Started && payee == Payee::Absent ? scheduled.smartnode : 0;
                BOOST_CHECK_EQUAL(p.issued + unissued, A::SubsidyAtHeight(h));
                BOOST_CHECK_EQUAL(total, p.issued + c.fees);
                BOOST_CHECK(p.next == (prior == History::Started || (payee == Payee::Eligible && scheduled.smartnode > 0) ? History::Started : History::NotStarted));
                Good(c, p);
                auto bad = p.outputs; ++bad[0].amount; Bad(c, bad);
            }
        }
    }
    auto c = ContextAt(63888825, History::NotStarted, Payee::Eligible);
    C::Plan p{};
    BOOST_REQUIRE(C::Build(c, miner, p) == Error::Ok);
    BOOST_REQUIRE_EQUAL(p.outputs.size(), 1U);
    BOOST_CHECK_EQUAL(p.outputs[0].amount, 0);
    BOOST_CHECK(p.next == History::NotStarted);
    Good(c, p);
}
BOOST_AUTO_TEST_SUITE_END()

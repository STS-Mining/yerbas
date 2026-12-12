// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_smartnodes.h"
#ifdef AUSTRABYTE_STANDALONE_TEST
#define BOOST_TEST_MODULE AustrabyteSmartnodes
#include <boost/test/included/unit_test.hpp>
#else
#include <boost/test/unit_test.hpp>
#endif
#include <map>

namespace A = AustrabyteConsensus;
namespace S = AustrabyteConsensus::Smartnodes;
namespace C = AustrabyteConsensus::Coinbase;
using S::Error;
using S::Payee;
using S::CoinState;

namespace {
S::Hash H(unsigned char n) { S::Hash h{}; h[0] = n; return h; }
C::Script P2SH(unsigned char n) { C::Script s{0xa9, 0x14}; s.insert(s.end(), 20, n); s.push_back(0x87); return s; }
S::Record Parent(int64_t height = 8799, int64_t first = 0) { return {H(1), H(2), height, first}; }
S::Node Node(unsigned char id, int64_t reg = 8700, int64_t created = 8700) {
    const auto amount = A::RequiredCollateral(reg);
    return {H(id), H(id + 80), 0, reg, 0, -1, false, amount, CoinState::Unspent, amount, created, P2SH(id), 0};
}
S::Snapshot Snap(const S::Record& r, std::vector<S::Node> nodes = {}) { return {r.block, r.height, true, std::move(nodes)}; }
S::ValidatedReward Child(const S::Record& r, const S::Snapshot& snap, unsigned char id) {
    S::Prepared p{};
    BOOST_REQUIRE(S::Prepare(r, snap, 7, 0, P2SH(70), P2SH(71), p) == Error::Ok);
    S::ValidatedReward result{};
    BOOST_REQUIRE(S::ValidateChild(r, snap, H(id), 7, 0, P2SH(70), p.plan.outputs, result) == Error::Ok);
    BOOST_CHECK(S::Extends(r, result.record));
    return result;
}
}

BOOST_AUTO_TEST_SUITE(austrabyte_smartnode_tests)
BOOST_AUTO_TEST_CASE(all_collateral_tiers_and_grace_boundaries) {
    BOOST_CHECK(!S::RegistrationAmount(0, 100000 * A::COIN));
    BOOST_CHECK(!S::CollateralPayable(1, 1, 100000 * A::COIN));
    const int64_t deadlines[] = {68800, 86800, 107800, 134800, 168800, 209800};
    const int64_t starts[] = {47200, 65200, 86200, 113200, 147200, 188200};
    for (int year = 1; year <= 6; ++year) {
        const auto h = starts[year - 1];
        BOOST_CHECK_EQUAL(A::CollateralUpgradeStart(year - 1), h);
        BOOST_CHECK_EQUAL(A::COLLATERAL_UPGRADE_DEADLINES[year - 1], deadlines[year - 1]);
        const auto old = A::RequiredCollateral(h - 1), next = A::RequiredCollateral(h);
        BOOST_CHECK(S::RegistrationAmount(h - 1, old));
        BOOST_CHECK(!S::RegistrationAmount(h, old));
        BOOST_CHECK(S::RegistrationAmount(h, next));
        BOOST_CHECK(!S::RegistrationAmount(h, next + 1));
        BOOST_CHECK(S::CollateralPayable(h - 1, h - 2, old));
        BOOST_CHECK(S::CollateralPayable(h, h - 1, old));
        BOOST_CHECK(S::CollateralPayable(h + 21599, h - 1, old));
        BOOST_CHECK(!S::CollateralPayable(h + 21600, h - 1, old));
        BOOST_CHECK(!S::CollateralPayable(h + 1, h, old));
        BOOST_CHECK(S::CollateralPayable(h + 1, h, next));
        // An overlapping previous grace window survives until its own deadline.
        if (year > 1) {
            const auto olderReg = starts[year - 2] - 1;
            const auto older = A::RequiredCollateral(olderReg);
            BOOST_CHECK_EQUAL(S::CollateralPayable(h, olderReg, older), h < deadlines[year - 2]);
            BOOST_CHECK(!S::CollateralPayable(deadlines[year - 2], olderReg, older));
        }
    }
    const auto h = int64_t{209800};
    BOOST_CHECK(S::CollateralPayable(h, h - 1, 1800000 * A::COIN));
    BOOST_CHECK(!S::CollateralPayable(h, 147200, 1200000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(std::numeric_limits<int64_t>::max(), h, 1800000 * A::COIN));
    // All six upgrades expire the outgoing tier at its own deadline.
    // Overlapping grace windows expire independently.
    BOOST_CHECK(S::RegistrationAmount(8800, 100000 * A::COIN));
    BOOST_CHECK(!S::RegistrationAmount(8800, 200000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(65200, 47199, 100000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(65200, 65199, 200000 * A::COIN));
    BOOST_CHECK(S::RegistrationAmount(65200, 350000 * A::COIN));
    BOOST_CHECK(!S::CollateralPayable(68800, 47199, 100000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(68800, 65199, 200000 * A::COIN));
    BOOST_CHECK(!S::RegistrationAmount(68800, 200000 * A::COIN));
    BOOST_CHECK(S::RegistrationAmount(68800, 350000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(86200, 65199, 200000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(86200, 86199, 350000 * A::COIN));
    BOOST_CHECK(S::RegistrationAmount(86200, 500000 * A::COIN));
    BOOST_CHECK(!S::CollateralPayable(86800, 65199, 200000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(86800, 86199, 350000 * A::COIN));
    BOOST_CHECK(!S::CollateralPayable(107800, 86199, 350000 * A::COIN));
    BOOST_CHECK(S::CollateralPayable(107800, 86200, 500000 * A::COIN));
}

BOOST_AUTO_TEST_CASE(activation_and_fifty_confirmations) {
    S::Selection s{};
    auto parent = Parent(8798);
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {Node(3)}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::NotApplicable);
    parent = Parent();
    auto n = Node(3, 8799, 8751); // 49 confirmations at parent.
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {n}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Absent);
    n.created = 8750; // Exactly 50, even if registered in the parent.
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {n}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Eligible && s.id == n.id);
    n.banned = true;
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {n}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Absent);
    n.banned = false; n.coin = CoinState::Spent;
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {n}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Absent);
}

BOOST_AUTO_TEST_CASE(payee_order_and_grace_in_selection) {
    auto parent = Parent(10000, 8800);
    auto a = Node(3, 8700, 8700), b = Node(4, 8700, 8700), c = Node(5, 8701, 8701);
    S::Selection s{};
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {c, b, a}), s) == Error::Ok);
    BOOST_CHECK(s.id == a.id);
    a.lastPaid = 8801;
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {a, b, c}), s) == Error::Ok);
    BOOST_CHECK(s.id == b.id);
    b.revived = 8802;
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {b, c, a}), s) == Error::Ok);
    BOOST_CHECK(s.id == c.id);
    parent = Parent(47199, 8800);
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {a}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Eligible);
    parent = Parent(68799, 8800);
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {a}), s) == Error::Ok);
    BOOST_CHECK(s.payee == Payee::Absent);
    auto upgraded = Node(6, 47200, 47200);
    BOOST_REQUIRE(S::Select(parent, Snap(parent, {a, upgraded}), s) == Error::Ok);
    BOOST_CHECK(s.id == upgraded.id);
}

BOOST_AUTO_TEST_CASE(incomplete_and_inconsistent_parent_state_fails_closed) {
    auto r = Parent(); auto snap = Snap(r, {Node(3)}); S::Selection s{};
    auto bad = snap; bad.complete = false;
    BOOST_CHECK(S::Select(r, bad, s) == Error::BadSnapshot);
    BOOST_CHECK(s.payee == Payee::Unresolved);
    bad = snap; bad.parent = H(99); BOOST_CHECK(S::Select(r, bad, s) == Error::BadSnapshot);
    bad = snap; --bad.height; BOOST_CHECK(S::Select(r, bad, s) == Error::BadSnapshot);
    bad = snap; bad.nodes[0].coin = CoinState::Unknown; BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes[0].actualAmount++; BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes[0].created = 8800; BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes[0].lastPaid = 8799; BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes[0].payout = {0x6a}; BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes.push_back(bad.nodes[0]); BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; auto n = Node(4); n.collateralTx = bad.nodes[0].collateralTx;
    bad.nodes.push_back(n); BOOST_CHECK(S::Select(r, bad, s) == Error::BadNode);
    bad = snap; bad.nodes[0].operatorRewardBps = 1; bad.nodes.push_back(Node(4));
    BOOST_CHECK(S::Select(r, bad, s) == Error::OperatorSplitPending);
    BOOST_CHECK(s.payee == Payee::Unresolved);
    r.firstPaidHeight = 8800; BOOST_CHECK(S::Select(r, snap, s) == Error::BadParent);
    r = Parent(std::numeric_limits<int64_t>::max()); BOOST_CHECK(S::Select(r, Snap(r), s) == Error::BadParent);
}

BOOST_AUTO_TEST_CASE(competing_branches_and_invalid_coinbase) {
    const auto common = Parent(8798);
    const auto pa0 = Child(common, Snap(common), 8).record;
    const auto pb0 = Child(common, Snap(common), 9).record;
    // The two parent blocks may contain different valid registrations or
    // collateral spends. A single authenticated parent has only one snapshot.
    std::map<S::Hash, S::Record> records;
    records.emplace(common.block, common);
    records.emplace(pa0.block, pa0); records.emplace(pb0.block, pb0);
    const auto a = Child(pa0, Snap(pa0, {Node(3, 8799, 8700)}), 10);
    const auto b = Child(pb0, Snap(pb0), 11);
    BOOST_CHECK_EQUAL(a.record.firstPaidHeight, 8800);
    BOOST_CHECK(a.paidNode == H(3));
    BOOST_CHECK_EQUAL(b.record.firstPaidHeight, 0);
    BOOST_CHECK(b.paidNode == S::Hash{});
    records.emplace(a.record.block, a.record); records.emplace(b.record.block, b.record);
    const auto& ar = records.at(H(10)); const auto& br = records.at(H(11));
    S::Prepared pa{}, pb{};
    BOOST_REQUIRE(S::Prepare(ar, Snap(ar), 7, 0, P2SH(70), P2SH(71), pa) == Error::Ok);
    BOOST_REQUIRE(S::Prepare(br, Snap(br), 7, 0, P2SH(70), P2SH(71), pb) == Error::Ok);
    BOOST_CHECK_EQUAL(pa.plan.outputs[0].amount, 1800 * A::COIN + 7);
    BOOST_CHECK_EQUAL(pb.plan.outputs[0].amount, 2700 * A::COIN + 7);
    S::ValidatedReward invalid{};
    BOOST_CHECK(S::ValidateChild(ar, Snap(ar), H(12), 7, 0, P2SH(70), pb.plan.outputs, invalid) == Error::BadReward);
    BOOST_CHECK(invalid.record.block == S::Hash{});
    BOOST_CHECK(S::ValidateChild(br, Snap(ar), H(12), 7, 0, P2SH(70), pb.plan.outputs, invalid) == Error::BadSnapshot);
    const auto outage = Child(ar, Snap(ar), 12);
    const auto delayed = Child(br, Snap(br, {Node(3)}), 13);
    BOOST_CHECK_EQUAL(outage.record.firstPaidHeight, 8800);
    BOOST_CHECK_EQUAL(delayed.record.firstPaidHeight, 8801);
    BOOST_CHECK(!S::Extends(br, outage.record));
    auto corrupt = outage.record; corrupt.firstPaidHeight = 0;
    BOOST_CHECK(!S::Extends(ar, corrupt));
    BOOST_CHECK(S::ValidateChild(ar, Snap(ar), ar.block, 7, 0, P2SH(70), pa.plan.outputs, invalid) == Error::BadChild);
}

BOOST_AUTO_TEST_CASE(terminal_zero_share_does_not_start_history) {
    auto r = Parent(63888824);
    const auto n = Node(3, 60000000, 60000000);
    const auto child = Child(r, Snap(r, {n}), 10);
    auto impossible = child.record; impossible.firstPaidHeight = impossible.height;
    BOOST_CHECK(!S::ValidRecord(impossible));
    BOOST_CHECK_EQUAL(child.record.firstPaidHeight, 0);
    BOOST_CHECK(child.paidNode == S::Hash{});
}
BOOST_AUTO_TEST_SUITE_END()

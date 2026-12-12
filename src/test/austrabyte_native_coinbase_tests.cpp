// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_coinbase_native.h"
#include "streams.h"
#include "version.h"
#include "test/test_austrabyte.h"

#include <boost/test/unit_test.hpp>
#include <limits>

namespace A = AustrabyteConsensus;
namespace C = AustrabyteConsensus::Coinbase;

namespace {
CMutableTransaction Skeleton(int64_t height)
{
    CMutableTransaction tx;
    tx.nVersion = 1;
    tx.nType = TRANSACTION_NORMAL;
    tx.nLockTime = 0;
    tx.vin.resize(1);
    tx.vin[0].prevout.SetNull();
    tx.vin[0].scriptSig = CScript() << CScriptNum(height) << OP_0;
    return tx;
}
CScript MinerScript() { return CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 0x33) << OP_EQUALVERIFY << OP_CHECKSIG; }
C::Context Fixture(int64_t h, C::History history, C::Payee payee)
{
    // Synthetic fixture hashes only, never use as live fund destinations.
    const auto fund = CScript() << OP_HASH160 << std::vector<unsigned char>(20, 0x11) << OP_EQUAL;
    const auto node = CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 0x22) << OP_EQUALVERIFY << OP_CHECKSIG;
    return {h, history, payee, 2 * A::COIN, 0, C::ScriptBytes(fund),
            payee == C::Payee::Eligible ? C::ScriptBytes(node) : C::Script{}};
}
}

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_coinbase_tests, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(serialized_coinbase_outputs)
{
    auto c = Fixture(120001, C::History::NotStarted, C::Payee::Eligible);
    auto tx = Skeleton(c.height);
    C::History next = C::History::Unresolved;
    BOOST_REQUIRE(C::BuildNative(c, MinerScript(), tx, next) == C::Error::Ok);
    BOOST_REQUIRE_EQUAL(tx.vout.size(), 4U);
    BOOST_CHECK_EQUAL(tx.vout[0].nValue, 1802 * A::COIN);
    BOOST_CHECK_EQUAL(tx.vout[1].nValue, 150 * A::COIN);
    BOOST_CHECK(tx.vout[1].scriptPubKey == (CScript() << OP_RETURN));
    BOOST_CHECK(tx.vout[1].scriptPubKey.IsUnspendable());
    BOOST_CHECK_EQUAL(tx.vout[2].nValue, 150 * A::COIN);
    BOOST_CHECK(C::ScriptBytes(tx.vout[2].scriptPubKey) == c.fund);
    BOOST_CHECK_EQUAL(tx.vout[3].nValue, 900 * A::COIN);
    BOOST_CHECK(C::ScriptBytes(tx.vout[3].scriptPubKey) == c.smartnode);
    BOOST_CHECK(next == C::History::Started);
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << tx;
    CMutableTransaction decoded;
    stream >> decoded;
    BOOST_CHECK(stream.empty());
    next = C::History::Unresolved;
    BOOST_CHECK(C::ValidateNative(c, CTransaction(decoded), next) == C::Error::Ok);
    BOOST_CHECK(next == C::History::Started);
}

BOOST_AUTO_TEST_CASE(invalid_native_transactions)
{
    auto c = Fixture(120001, C::History::NotStarted, C::Payee::Eligible);
    auto tx = Skeleton(c.height);
    C::History next = C::History::Unresolved;
    BOOST_REQUIRE(C::BuildNative(c, MinerScript(), tx, next) == C::Error::Ok);
    auto bad = tx;
    bad.vout[1].scriptPubKey = MinerScript();
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) != C::Error::Ok);
    BOOST_CHECK(next == C::History::Unresolved);
    bad = tx; bad.vout[2].nValue -= 1; bad.vout[0].nValue += 1;
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) != C::Error::Ok);
    bad = tx; bad.vout[0].nValue = std::numeric_limits<A::Amount>::max();
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) != C::Error::Ok);
    bad = tx; bad.vout.push_back(CTxOut(0, MinerScript()));
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) != C::Error::Ok);
    bad = tx; bad.vin[0].prevout.n = 0;
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) == C::Error::BadCoinbase);
    bad = tx; bad.vin[0].scriptSig.clear();
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) == C::Error::BadCoinbase);
    bad = tx; bad.nVersion = 3;
    BOOST_CHECK(C::ValidateNative(c, CTransaction(bad), next) == C::Error::BadCoinbase);
    c.payee = C::Payee::Unresolved;
    BOOST_CHECK(C::ValidateNative(c, CTransaction(tx), next) == C::Error::BadContext);
    BOOST_CHECK(next == C::History::Unresolved);
}
BOOST_AUTO_TEST_SUITE_END()

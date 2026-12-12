// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_fund.h"
#include "key.h"
#include "primitives/transaction.h"
#include "script/interpreter.h"
#include "test/test_austrabyte.h"
#include "utilstrencodings.h"

#include <boost/test/unit_test.hpp>

namespace F = AustrabyteConsensus::Fund;

BOOST_FIXTURE_TEST_SUITE(austrabyte_fund_tests, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(canonical_script_and_bad_keys)
{
    // Public fixtures with well-known private scalars: never fund these.
    std::vector<CPubKey> keys{
        CPubKey(ParseHex("0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798")),
        CPubKey(ParseHex("02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5")),
        CPubKey(ParseHex("02f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9"))
    };
    CScript redeem, output;
    BOOST_REQUIRE(F::BuildScripts(keys, redeem, output));
    BOOST_CHECK_EQUAL(redeem.size(), 105U);
    BOOST_CHECK_EQUAL(HexStr(output.begin(), output.end()), "a91415fc0754e73eb85d1cbce08786fadb7320ecb8dc87");
    const CScript expected = redeem;
    const CScript expectedOutput = output;
    do {
        BOOST_REQUIRE(F::BuildScripts(keys, redeem, output));
        BOOST_CHECK(redeem == expected);
        BOOST_CHECK(output == expectedOutput);
    } while (std::next_permutation(keys.begin(), keys.end()));
    auto bad = keys;
    bad[1] = bad[0];
    BOOST_CHECK(!F::BuildScripts(bad, redeem, output));
    BOOST_CHECK(redeem.empty() && output.empty());
    bad = keys;
    auto negated = std::vector<unsigned char>(bad[0].begin(), bad[0].end());
    negated[0] ^= 1;
    bad[1] = CPubKey(negated);
    BOOST_CHECK(!F::BuildScripts(bad, redeem, output));
    bad = keys; bad[0] = CPubKey();
    BOOST_CHECK(!F::BuildScripts(bad, redeem, output));
    bad = keys; bad.pop_back();
    BOOST_CHECK(!F::BuildScripts(bad, redeem, output));
}

BOOST_AUTO_TEST_CASE(actual_p2sh_two_signature_threshold)
{
    // Ephemeral in-memory unit-test keys only, never an actual fund.
    std::vector<CKey> keys(3);
    for (auto& key : keys) key.MakeNewKey(true);
    std::sort(keys.begin(), keys.end(), [](const CKey& a, const CKey& b) {
        return a.GetPubKey() < b.GetPubKey();
    });
    std::vector<CPubKey> pubkeys;
    for (const auto& key : keys) pubkeys.push_back(key.GetPubKey());
    CScript redeem, output;
    BOOST_REQUIRE(F::BuildScripts(pubkeys, redeem, output));
    CMutableTransaction funding;
    funding.vout.emplace_back(100000, output);
    CMutableTransaction spend;
    spend.vin.resize(1);
    spend.vin[0].prevout.hash = funding.GetHash();
    spend.vin[0].prevout.n = 0;
    spend.vout.emplace_back(99000, GetScriptForRawPubKey(pubkeys[0]));
    const auto hash = SignatureHash(redeem, CTransaction(spend), 0, SIGHASH_ALL, 100000, SIGVERSION_BASE);
    auto scriptSig = [&](const std::vector<unsigned int>& signers) {
        CScript result;
        result << OP_0;
        for (auto signer : signers) {
            std::vector<unsigned char> signature;
            if (!keys.at(signer).Sign(hash, signature)) throw std::runtime_error("fixture signing failed");
            signature.push_back(SIGHASH_ALL);
            result << signature;
        }
        result << std::vector<unsigned char>(redeem.begin(), redeem.end());
        return result;
    };
    const unsigned int flags = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_STRICTENC | SCRIPT_VERIFY_NULLDUMMY;
    for (unsigned int i = 0; i < 3; ++i) {
        BOOST_CHECK(!VerifyScript(scriptSig({i}), output, flags,
                                 MutableTransactionSignatureChecker(&spend, 0, 100000)));
        BOOST_CHECK(!VerifyScript(scriptSig({i, i}), output, flags,
                                 MutableTransactionSignatureChecker(&spend, 0, 100000)));
        for (unsigned int j = i + 1; j < 3; ++j) {
            BOOST_CHECK(VerifyScript(scriptSig({i, j}), output, flags,
                                    MutableTransactionSignatureChecker(&spend, 0, 100000)));
        }
    }
    BOOST_CHECK(!VerifyScript(scriptSig({}), output, flags,
                             MutableTransactionSignatureChecker(&spend, 0, 100000)));
}
BOOST_AUTO_TEST_SUITE_END()

// Distributed under the MIT software license, see COPYING.
#include "chainparams_austrabyte.h"
#include "coins.h"
#include "consensus/austrabyte_native_money.h"
#include "consensus/consensus.h"
#include "consensus/merkle.h"
#include "consensus/tx_verify.h"
#include "consensus/validation.h"
#include "miner.h"
#include "test/test_austrabyte.h"
#include "validation.h"

#include <boost/test/unit_test.hpp>
#include <limits>
#include <stdexcept>

namespace A = AustrabyteConsensus;
namespace N = AustrabyteConsensus::Network;

namespace {
CMutableTransaction Spend(const COutPoint& outpoint, CAmount amount)
{
    CMutableTransaction tx;
    tx.nVersion = 1;
    tx.nType = TRANSACTION_NORMAL;
    tx.vin.emplace_back(outpoint);
    tx.vout.emplace_back(amount, CScript() << OP_TRUE);
    return tx;
}
bool CheckOutput(const CMutableTransaction& tx, const Consensus::Params& params)
{
    CValidationState state;
    return CheckTransaction(CTransaction(tx), state, 0, 0, false, false, params);
}
}

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_money_tests, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(native_subsidy_and_profile_isolation)
{
    const N::DevelopmentChainParams candidate;
    const auto& params = candidate.GetConsensus();
    BOOST_CHECK(params.fAustraByteMonetaryRules);
    BOOST_CHECK_EQUAL(Consensus::NativeMoneyLimit(params), 8400000000LL * COIN);
    BOOST_CHECK_EQUAL(GetCoinbaseMaturity(params), 50);
    for (int prev : {-2, -1, 0, 8798, 8799, 555553, 555554, 555555,
                     1111109, 63888823, 63888824, std::numeric_limits<int>::max()}) {
        const auto height = static_cast<int64_t>(prev) + 1;
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1, prev, params), A::SubsidyAtHeight(height));
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1, prev, params, true), 0);
    }
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1, 0, params), 3000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1, 555554, params), 2400 * COIN);
    for (const auto& id : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::REGTEST}) {
        const auto legacy = CreateChainParams(id);
        const auto& p = legacy->GetConsensus();
        BOOST_CHECK(!p.fAustraByteMonetaryRules);
        BOOST_CHECK_EQUAL(Consensus::NativeMoneyLimit(p), MAX_MONEY);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1, 420, p), 100 * COIN);
    }
    BOOST_CHECK_EQUAL(GetCoinbaseMaturity(), 100);
    BOOST_CHECK_EQUAL(MAX_ASSET_MONEY, 21000000000LL * COIN);
}

BOOST_AUTO_TEST_CASE(checked_amount_accumulation)
{
    const CAmount limit = A::MAX_GROSS_ISSUANCE;
    CAmount total = limit - 1;
    BOOST_CHECK(CheckedMoneyAdd(total, 1, limit));
    BOOST_CHECK_EQUAL(total, limit);
    for (CAmount bad : {CAmount{1}, CAmount{-1}, std::numeric_limits<CAmount>::max(),
                       std::numeric_limits<CAmount>::min()}) {
        BOOST_CHECK(!CheckedMoneyAdd(total, bad, limit));
        BOOST_CHECK_EQUAL(total, limit);
    }
    total = -1;
    BOOST_CHECK(!CheckedMoneyAdd(total, 1, limit));
    BOOST_CHECK_EQUAL(total, -1);
    total = 0;
    BOOST_CHECK(!CheckedMoneyAdd(total, limit + 1, limit));
    BOOST_CHECK_EQUAL(total, 0);
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
    BOOST_CHECK(MoneyRange(MAX_MONEY + 1, limit));
    BOOST_CHECK(!MoneyRange(limit + 1, limit));
}

BOOST_AUTO_TEST_CASE(native_output_and_block_checks)
{
    const N::DevelopmentChainParams candidate;
    const auto& p = candidate.GetConsensus();
    const CAmount limit = Consensus::NativeMoneyLimit(p);
    auto tx = Spend(COutPoint(uint256S("01"), 0), MAX_MONEY + 1);
    BOOST_CHECK(CheckOutput(tx, p));
    BOOST_CHECK(!CheckOutput(tx, Params().GetConsensus()));
    BOOST_CHECK_THROW(CTransaction(tx).GetValueOut(), std::runtime_error);
    BOOST_CHECK_EQUAL(CTransaction(tx).GetValueOut(limit), MAX_MONEY + 1);
    tx.vout[0].nValue = limit;
    BOOST_CHECK(CheckOutput(tx, p));
    BOOST_CHECK_EQUAL(CTransaction(tx).GetValueOut(limit), limit);
    tx.vout.emplace_back(1, CScript() << OP_TRUE);
    BOOST_CHECK(!CheckOutput(tx, p));
    BOOST_CHECK_THROW(CTransaction(tx).GetValueOut(limit), std::runtime_error);
    for (CAmount invalid : {limit + 1, CAmount{-1}, std::numeric_limits<CAmount>::max(),
                           std::numeric_limits<CAmount>::min()}) {
        tx.vout.resize(1);
        tx.vout[0].nValue = invalid;
        BOOST_CHECK(!CheckOutput(tx, p));
        BOOST_CHECK_THROW(CTransaction(tx).GetValueOut(limit), std::runtime_error);
    }

    // Structural checks can accept amounts in range, but are NOT permission
    // to mint them. Contextual coinbase/UTXO checks are separate.
    CMutableTransaction cb;
    cb.nVersion = 1;
    cb.nType = TRANSACTION_NORMAL;
    cb.vin.resize(1);
    cb.vin[0].prevout.SetNull();
    cb.vin[0].scriptSig = CScript() << 1 << OP_0;
    cb.vout.emplace_back(MAX_MONEY + 1, CScript() << OP_TRUE);
    CBlock block;
    block.vtx.push_back(MakeTransactionRef(cb));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    CValidationState ab;
    BOOST_CHECK(CheckBlock(block, ab, p, 1, false, true));
    CValidationState legacy;
    BOOST_CHECK(!CheckBlock(block, legacy, Params().GetConsensus(), 1, false, true));
    cb.vout[0].nValue = limit + 1;
    block.vtx[0] = MakeTransactionRef(cb);
    block.hashMerkleRoot = BlockMerkleRoot(block);
    block.fChecked = true; // even a legacy cache hit must not bypass ABYTE limits
    CValidationState cached;
    BOOST_CHECK(!CheckBlock(block, cached, p, 1, false, true));
}

BOOST_AUTO_TEST_CASE(native_input_maturity_and_fees)
{
    const N::DevelopmentChainParams candidate;
    const auto& p = candidate.GetConsensus();
    const CAmount limit = Consensus::NativeMoneyLimit(p);
    CCoinsView base;
    CCoinsViewCache view(&base);
    const COutPoint outpoint(uint256S("02"), 0);
    view.AddCoin(outpoint, Coin(CTxOut(MAX_MONEY + 2, CScript() << OP_TRUE), 100, true), false);
    const auto tx = Spend(outpoint, MAX_MONEY + 1);
    CAmount fee = 0, special = 0;
    CValidationState immature;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(tx), immature, view, 149, fee, special, false, p));
    BOOST_CHECK_EQUAL(immature.GetRejectReason(), "bad-txns-premature-spend-of-coinbase");
    CValidationState mature;
    BOOST_REQUIRE(Consensus::CheckTxInputs(CTransaction(tx), mature, view, 150, fee, special, false, p));
    BOOST_CHECK_EQUAL(fee, 1);
    BOOST_CHECK_EQUAL(special, 0);
    CValidationState wrong;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(tx), wrong, view, 150, fee, special, false));
    BOOST_CHECK_EQUAL(wrong.GetRejectReason(), "bad-txns-premature-spend-of-coinbase");
    CValidationState old;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(tx), old, view, 200, fee, special, false));
    BOOST_CHECK_EQUAL(old.GetRejectReason(), "bad-txns-inputvalues-outofrange");

    const COutPoint big(uint256S("03"), 0), one(uint256S("04"), 0);
    view.AddCoin(big, Coin(CTxOut(limit, CScript() << OP_TRUE), 1, false), false);
    view.AddCoin(one, Coin(CTxOut(1, CScript() << OP_TRUE), 1, false), false);
    auto bad = Spend(big, limit);
    CValidationState exact;
    BOOST_CHECK(Consensus::CheckTxInputs(CTransaction(bad), exact, view, 150, fee, special, false, p));
    BOOST_CHECK_EQUAL(fee, 0);
    bad.vin.emplace_back(one);
    CValidationState excess;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(bad), excess, view, 150, fee, special, false, p));
    BOOST_CHECK_EQUAL(excess.GetRejectReason(), "bad-txns-inputvalues-outofrange");

    bad = Spend(one, 2);
    CValidationState inflation;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(bad), inflation, view, 150, fee, special, false, p));
    BOOST_CHECK_EQUAL(inflation.GetRejectReason(), "bad-txns-in-belowout");
    bad.vout[0].nValue = limit + 1;
    CValidationState malformed;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(bad), malformed, view, 150, fee, special, false, p));
    bad = Spend(one, 0);
    bad.nVersion = 3;
    bad.nType = TRANSACTION_QUORUM_COMMITMENT;
    CValidationState unsupported;
    BOOST_CHECK(!Consensus::CheckTxInputs(CTransaction(bad), unsupported, view, 150, fee, special, false, p));
    BOOST_CHECK(unsupported.IsError());
}

BOOST_AUTO_TEST_CASE(live_paths_remain_disabled)
{
    const N::DevelopmentChainParams candidate;
    CValidationState state;
    BOOST_CHECK(!CheckBlockFounderPayment(candidate.GenesisBlock(), state, candidate.GetConsensus(), 0));
    BOOST_CHECK(state.IsError());
    BOOST_CHECK_THROW(BlockAssembler(candidate).CreateNewBlock(CScript() << OP_TRUE), std::runtime_error);
    BOOST_CHECK_THROW(CreateChainParams(N::DEVELOPMENT_ID), std::runtime_error);
    BOOST_CHECK_THROW(CreateBaseChainParams(N::DEVELOPMENT_ID), std::runtime_error);
    BOOST_CHECK(!N::RUNTIME_ENABLED);
}
BOOST_AUTO_TEST_SUITE_END()

// Distributed under the MIT software license, see COPYING.
#include "chainparams_austrabyte.h"
#include "consensus/austrabyte_native_payments.h"
#include "consensus/merkle.h"
#include "consensus/tx_verify.h"
#include "test/test_austrabyte.h"
#include "validation.h"

#include <boost/test/unit_test.hpp>
#include <limits>

namespace A = AustrabyteConsensus;
namespace P = AustrabyteConsensus::Payments;
namespace C = AustrabyteConsensus::Coinbase;
namespace S = AustrabyteConsensus::Smartnodes;

namespace {
Consensus::Params FixtureParams()
{
    // Disposable in-memory signer keys. Do not pin these in the network or
    // use the resulting address outside the fixture.
    A::Network::DevelopmentChainParams chain;
    auto params = chain.GetConsensus();
    std::vector<CPubKey> keys;
    for (int i = 0; i < 3; ++i) {
        CKey key;
        key.MakeNewKey(true);
        keys.push_back(key.GetPubKey());
    }
    CScript redeem, output;
    BOOST_REQUIRE(A::Fund::BuildScripts(keys, redeem, output));
    params.austrabyteFundRedeemScript = C::ScriptBytes(redeem);
    return params;
}

CScript Payout(unsigned char byte)
{
    return CScript() << OP_HASH160 << std::vector<unsigned char>(20, byte) << OP_EQUAL;
}

void Index(CBlockIndex& index, const uint256& hash, int height, CBlockIndex* prev)
{
    index.phashBlock = &hash;
    index.nHeight = height;
    index.pprev = prev;
}

// Synthetic, isolated ancestry fixture. This is not a connected real chain.
struct ParentFixture {
    CEvoDB db{1 << 20, true, true};
    const uint256 priorHash = uint256S("11");
    const uint256 parentHash = uint256S("12");
    CBlockIndex prior, index;
    CCoinsView base;
    CCoinsViewCache view{&base};
    CDeterministicMNList list;
    ParentFixture() : list(parentHash, 8799, 0)
    {
        Index(prior, priorHash, 8798, nullptr);
        Index(index, parentHash, 8799, &prior);
        view.SetBestBlock(parentHash);
    }
    void SeedHistory()
    {
        S::DiskRewardRecord disk;
        disk.parent = priorHash;
        disk.height = 8799;
        auto txn = db.BeginTransaction();
        db.Write(S::RewardRecordKey(parentHash), disk);
        txn->Commit();
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    void AddEligibleNode()
    {
        auto dmn = std::make_shared<CDeterministicMN>();
        dmn->proTxHash = uint256S("21");
        dmn->internalId = 0;
        dmn->collateralOutpoint = COutPoint(uint256S("22"), 0);
        dmn->nOperatorReward = 0;
        auto state = std::make_shared<CDeterministicMNState>();
        state->nRegisteredHeight = 8799;
        state->nCollateralAmount = 100000 * A::COIN;
        CKey owner;
        owner.MakeNewKey(true);
        state->keyIDOwner = owner.GetPubKey().GetID();
        state->scriptPayout = Payout(42);
        dmn->pdmnState = state;
        list.AddMN(dmn);
        list.SetTotalRegisteredCount(1);
        // Exactly 50 inclusive collateral confirmations on height 8799.
        view.AddCoin(dmn->collateralOutpoint, Coin(CTxOut(state->nCollateralAmount, Payout(43)), 8750, false), false);
    }
};

CMutableTransaction Build(const Consensus::Params& params, const P::ParentContext& parent, CAmount fees = 0)
{
    CMutableTransaction cb;
    CValidationState state;
    BOOST_REQUIRE(P::BuildCandidateCoinbase(params, parent, fees, 0, Payout(41), cb, state));
    return cb;
}

CBlock Candidate(const uint256& parent, const CMutableTransaction& cb)
{
    CBlock block;
    block.nVersion = 4;
    block.hashPrevBlock = parent;
    block.nTime = A::DEVELOPMENT_GENESIS_TIME + 120;
    block.nBits = 0x20001fff;
    block.vtx.push_back(MakeTransactionRef(cb));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    return block;
}

void ReplaceCoinbase(CBlock& block, const CMutableTransaction& cb)
{
    block.vtx[0] = MakeTransactionRef(cb);
    block.hashMerkleRoot = BlockMerkleRoot(block);
}

bool PaymentsValid(const Consensus::Params& params, const P::ParentContext& parent,
                   const CBlock& block, CAmount fees, S::ValidatedReward& reward)
{
    CValidationState state;
    return P::CheckCandidatePayments(params, parent, block, fees, 0, reward, state);
}
}

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_payment_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(pinned_fund_and_genesis_parent)
{
    const A::Network::DevelopmentChainParams profile;
    const auto& unpinned = profile.GetConsensus();
    auto params = FixtureParams();
    C::Script fund;
    BOOST_CHECK(!P::ResolveFund(unpinned, fund));
    BOOST_REQUIRE(P::ResolveFund(params, fund));
    BOOST_CHECK(C::IsP2SH(fund));
    auto bad = params;
    bad.austrabyteFundRedeemScript[0] = OP_1;
    BOOST_CHECK(!P::ResolveFund(bad, fund));
    bad = params;
    bad.austrabyteFundRedeemScript.pop_back();
    BOOST_CHECK(!P::ResolveFund(bad, fund));
    bad = params;
    std::swap_ranges(bad.austrabyteFundRedeemScript.begin() + 2,
                     bad.austrabyteFundRedeemScript.begin() + 35,
                     bad.austrabyteFundRedeemScript.begin() + 36);
    BOOST_CHECK(!P::ResolveFund(bad, fund));
    bad = params;
    bad.hashGenesisBlock.SetNull();
    BOOST_CHECK(!P::ResolveFund(bad, fund));

    CEvoDB db(1 << 20, true, true);
    const uint256 genesisHash = profile.GenesisBlock().GetHash();
    CBlockIndex genesis;
    Index(genesis, genesisHash, 0, nullptr);
    CDeterministicMNList list(genesisHash, 0, 0);
    CCoinsView base;
    CCoinsViewCache view(&base);
    view.SetBestBlock(genesisHash);
    P::ParentContext parent;
    BOOST_CHECK(!parent.Load(db, genesis, list, view, false, true));
    BOOST_CHECK(!parent.Ready());
    BOOST_REQUIRE(parent.Load(db, genesis, list, view, true, true));
    CMutableTransaction untouched;
    untouched.nLockTime = 123;
    CValidationState missingFund;
    BOOST_CHECK(!P::BuildCandidateCoinbase(unpinned, parent, 0, 0, Payout(41), untouched, missingFund));
    BOOST_CHECK(missingFund.IsError());
    BOOST_CHECK_EQUAL(untouched.nLockTime, 123U);

    const auto cb = Build(params, parent);
    BOOST_REQUIRE_EQUAL(cb.vout.size(), 3U);
    BOOST_CHECK_EQUAL(cb.vout[0].nValue, 2700 * A::COIN);
    BOOST_CHECK_EQUAL(cb.vout[1].nValue, 150 * A::COIN);
    BOOST_CHECK(cb.vout[1].scriptPubKey == (CScript() << OP_RETURN));
    BOOST_CHECK_EQUAL(cb.vout[2].nValue, 150 * A::COIN);
    BOOST_REQUIRE(P::ResolveFund(params, fund));
    BOOST_CHECK(C::ScriptBytes(cb.vout[2].scriptPubKey) == fund);
    const auto block = Candidate(genesisHash, cb);
    CValidationState structural, mandatory, disabled;
    BOOST_CHECK(CheckBlock(block, structural, params, 1, false, true));
    BOOST_CHECK(P::CheckMandatory(params, block, 1, mandatory));
    BOOST_CHECK(!CheckBlockFounderPayment(block, disabled, params, 1));
    BOOST_CHECK(disabled.IsError());
    S::ValidatedReward reward{};
    BOOST_REQUIRE(PaymentsValid(params, parent, block, 0, reward));
    BOOST_CHECK_EQUAL(reward.record.height, 1);
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 0);
    BOOST_CHECK(reward.record.block == S::HashBytes(block.GetHash()));
    BOOST_CHECK(!db.Exists(S::RewardRecordKey(block.GetHash())));
    view.SetBestBlock(uint256S("99"));
    BOOST_CHECK(!parent.Load(db, genesis, list, view, true, true));
    BOOST_CHECK(!parent.Ready());
    BOOST_CHECK(!PaymentsValid(params, parent, block, 0, reward));
    BOOST_CHECK(reward.record.block == S::Hash{});
}

BOOST_AUTO_TEST_CASE(real_transaction_fees_and_burn)
{
    const auto params = FixtureParams();
    ParentFixture f;
    f.SeedHistory();
    const COutPoint input(uint256S("31"), 0);
    f.view.AddCoin(input, Coin(CTxOut(11 * A::COIN, CScript() << OP_TRUE), 8700, false), false);
    CMutableTransaction spend;
    spend.nVersion = 1;
    spend.nType = TRANSACTION_NORMAL;
    spend.vin.emplace_back(input);
    spend.vout.emplace_back(10 * A::COIN, Payout(40));
    CAmount fee = 0, special = 0;
    CValidationState inputs;
    BOOST_REQUIRE(Consensus::CheckTxInputs(CTransaction(spend), inputs, f.view, 8800, fee, special, false, params));
    BOOST_CHECK_EQUAL(fee, A::COIN);
    BOOST_CHECK_EQUAL(special, 0);
    P::ParentContext parent;
    BOOST_REQUIRE(parent.Load(f.db, f.index, f.list, f.view, true, true));
    const auto cb = Build(params, parent, fee);
    BOOST_REQUIRE_EQUAL(cb.vout.size(), 3U);
    BOOST_CHECK_EQUAL(cb.vout[0].nValue, 2701 * A::COIN);
    auto block = Candidate(f.parentHash, cb);
    block.vtx.push_back(MakeTransactionRef(spend));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    CValidationState structure;
    BOOST_REQUIRE(CheckBlock(block, structure, params, 8800, false, true));
    S::ValidatedReward reward{};
    BOOST_REQUIRE(PaymentsValid(params, parent, block, fee, reward));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 0);
    BOOST_CHECK(!PaymentsValid(params, parent, block, 0, reward));
    BOOST_CHECK(reward.record.block == S::Hash{});
    auto over = cb;
    over.vout[0].nValue++;
    ReplaceCoinbase(block, over);
    BOOST_CHECK(!PaymentsValid(params, parent, block, fee, reward));
    // Exercise the actual UTXO cache behavior for the unspendable output.
    CCoinsView base;
    CCoinsViewCache coins(&base);
    const uint256 txid = CTransaction(cb).GetHash();
    coins.AddCoin(COutPoint(txid, 1), Coin(cb.vout[1], 8800, true), false);
    coins.AddCoin(COutPoint(txid, 2), Coin(cb.vout[2], 8800, true), false);
    BOOST_CHECK(!coins.HaveCoin(COutPoint(txid, 1)));
    BOOST_CHECK(coins.HaveCoin(COutPoint(txid, 2)));
}

BOOST_AUTO_TEST_CASE(first_payment_and_branch_specific_outage)
{
    const auto params = FixtureParams();
    ParentFixture f;
    P::ParentContext parent;
    BOOST_CHECK(!parent.Load(f.db, f.index, f.list, f.view, true, true));
    f.SeedHistory();
    f.AddEligibleNode();
    BOOST_REQUIRE(parent.Load(f.db, f.index, f.list, f.view, true, true));
    const auto cb = Build(params, parent);
    BOOST_REQUIRE_EQUAL(cb.vout.size(), 4U);
    BOOST_CHECK_EQUAL(cb.vout[0].nValue, 1800 * A::COIN);
    BOOST_CHECK_EQUAL(cb.vout[3].nValue, 900 * A::COIN);
    BOOST_CHECK(cb.vout[3].scriptPubKey == Payout(42));
    auto block = Candidate(f.parentHash, cb);
    // This fixture models a subsequent disappearance of the first payee;
    // it does not simulate complete deterministic-list block processing.
    S::ValidatedReward reward{};
    BOOST_REQUIRE(PaymentsValid(params, parent, block, 0, reward));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 8800);
    BOOST_CHECK(reward.paidNode == S::HashBytes(uint256S("21")));
    const uint256 childHash = block.GetHash();
    CBlockIndex child;
    Index(child, childHash, 8800, &f.index);
    // Model a successful full block validation in the synthetic fixture.
    // The reward-only checker itself never commits any history.
    BOOST_CHECK(!f.db.Exists(S::RewardRecordKey(childHash)));
    {
        auto txn = f.db.BeginTransaction();
        BOOST_REQUIRE(S::StageRewardRecord(f.db, child, reward));
        txn->Commit();
    }
    BOOST_REQUIRE(f.db.CommitRootTransaction());
    CDeterministicMNList empty(childHash, 8800, 1);
    f.view.SetBestBlock(childHash);
    P::ParentContext outage;
    BOOST_REQUIRE(outage.Load(f.db, child, empty, f.view, true, true));
    const auto outageCb = Build(params, outage);
    BOOST_REQUIRE_EQUAL(outageCb.vout.size(), 3U);
    BOOST_CHECK_EQUAL(outageCb.vout[0].nValue, 1800 * A::COIN);
    BOOST_CHECK_EQUAL(CTransaction(outageCb).GetValueOut(A::MAX_GROSS_ISSUANCE), 2100 * A::COIN);
    BOOST_REQUIRE(PaymentsValid(params, outage, Candidate(childHash, outageCb), 0, reward));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 8800);
    BOOST_CHECK(reward.paidNode == S::Hash{});

    // Fork BEFORE the first possible payout, from the common height-8798
    // ancestor. The distinct height-8799 parent has no registered payee.
    // Do not manufacture conflicting reward histories for one parent.
    const uint256 alternateHash = uint256S("23");
    CBlockIndex alternate;
    Index(alternate, alternateHash, 8799, &f.prior);
    S::DiskRewardRecord alternateRecord;
    alternateRecord.height = 8799;
    alternateRecord.parent = f.priorHash;
    {
        auto txn = f.db.BeginTransaction();
        f.db.Write(S::RewardRecordKey(alternateHash), alternateRecord);
        txn->Commit();
    }
    BOOST_REQUIRE(f.db.CommitRootTransaction());
    CDeterministicMNList alternateList(alternateHash, 8799, 0);
    CCoinsView siblingBase;
    CCoinsViewCache siblingView(&siblingBase);
    siblingView.SetBestBlock(alternateHash);
    P::ParentContext alternateParent;
    BOOST_REQUIRE(alternateParent.Load(f.db, alternate, alternateList, siblingView, true, true));
    const auto initialWaitingCb = Build(params, alternateParent);
    const auto siblingBlock = Candidate(alternateHash, initialWaitingCb);
    BOOST_REQUIRE(PaymentsValid(params, alternateParent, siblingBlock, 0, reward));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 0);
    const uint256 siblingHash = siblingBlock.GetHash();
    CBlockIndex sibling;
    Index(sibling, siblingHash, 8800, &alternate);
    {
        auto txn = f.db.BeginTransaction();
        BOOST_REQUIRE(S::StageRewardRecord(f.db, sibling, reward));
        txn->Commit();
    }
    BOOST_REQUIRE(f.db.CommitRootTransaction());
    CDeterministicMNList siblingList(siblingHash, 8800, 0);
    siblingView.SetBestBlock(siblingHash);
    P::ParentContext waiting;
    BOOST_REQUIRE(waiting.Load(f.db, sibling, siblingList, siblingView, true, true));
    const auto waitingCb = Build(params, waiting);
    BOOST_CHECK_EQUAL(waitingCb.vout[0].nValue, 2700 * A::COIN);
    BOOST_REQUIRE(PaymentsValid(params, waiting, Candidate(siblingHash, waitingCb), 0, reward));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 0);
    BOOST_CHECK(!PaymentsValid(params, outage, Candidate(siblingHash, waitingCb), 0, reward));
    BOOST_CHECK(!PaymentsValid(params, outage, Candidate(childHash, waitingCb), 0, reward));
}

BOOST_AUTO_TEST_CASE(malformed_native_candidate_payments)
{
    const auto params = FixtureParams();
    ParentFixture f;
    f.SeedHistory();
    f.AddEligibleNode();
    P::ParentContext parent;
    BOOST_REQUIRE(parent.Load(f.db, f.index, f.list, f.view, true, true));
    const auto cb = Build(params, parent, 7);
    auto block = Candidate(f.parentHash, cb);
    S::ValidatedReward reward{};
    BOOST_REQUIRE(PaymentsValid(params, parent, block, 7, reward));
    const auto reject = [&](const CMutableTransaction& bad) {
        ReplaceCoinbase(block, bad);
        BOOST_CHECK(!PaymentsValid(params, parent, block, 7, reward));
        BOOST_CHECK(reward.record.block == S::Hash{});
    };
    auto bad = cb;
    bad.vout[1].scriptPubKey = Payout(41);
    reject(bad);
    bad = cb;
    bad.vout[2].scriptPubKey = Payout(99);
    reject(bad);
    bad = cb;
    bad.vout[3].scriptPubKey = Payout(99);
    ReplaceCoinbase(block, bad);
    CValidationState early;
    BOOST_CHECK(P::CheckMandatory(params, block, 8800, early));
    reject(bad);
    bad = cb;
    bad.vout.pop_back();
    reject(bad);
    bad = cb;
    bad.vout[0].nValue += 900 * A::COIN;
    reject(bad);
    bad = cb;
    bad.vout[0].nValue = std::numeric_limits<CAmount>::max();
    reject(bad);
    bad = cb;
    bad.vin[0].scriptSig = CScript() << 8801 << OP_0;
    reject(bad);
    bad = cb;
    bad.nVersion = 3;
    reject(bad);
    ReplaceCoinbase(block, cb);
    block.hashMerkleRoot.SetNull();
    BOOST_CHECK(!PaymentsValid(params, parent, block, 7, reward));
    BOOST_CHECK(reward.record.block == S::Hash{});
    ReplaceCoinbase(block, cb);
    CValidationState special;
    BOOST_CHECK(!P::CheckCandidatePayments(params, parent, block, 7, 1, reward, special));
    BOOST_CHECK(special.IsError());
}
BOOST_AUTO_TEST_SUITE_END()

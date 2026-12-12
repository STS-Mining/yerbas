// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_native_connect.h"
#include "consensus/austrabyte_native_startup.h"
#include "consensus/austrabyte_native_mempool.h"
#include "wallet/austrabyte_development_wallet.h"
#include "wallet/austrabyte_development_balances.h"
#include "wallet/austrabyte_development_signing.h"
#include "key.h"
#include "test/test_austrabyte.h"
#include "utilstrencodings.h"

#include <boost/test/unit_test.hpp>
#include <array>
#include <iostream>

namespace A = AustrabyteConsensus;
namespace X = AustrabyteConsensus::Development;
namespace D = AustrabyteConsensus::Smartnodes::Persistence;

namespace {
// Public known-key fixture only. Never use for public or real-value funds.
// Fixed keys and OP_TRUE miner script make the smoke candidate reproducible.
A::Coinbase::Script TestFund()
{
    const std::vector<CPubKey> keys{
        CPubKey(ParseHex("0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798")),
        CPubKey(ParseHex("02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5")),
        CPubKey(ParseHex("02f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9"))
    };
    CScript redeem, output;
    BOOST_REQUIRE(A::Fund::BuildScripts(keys, redeem, output));
    return A::Coinbase::ScriptBytes(redeem);
}

void Index(CBlockIndex& index, const CBlock& block, const uint256& hash, int height, CBlockIndex* prev)
{
    index = CBlockIndex(block.GetBlockHeader());
    index.phashBlock = &hash;
    index.nHeight = height;
    index.pprev = prev;
}

CBlock BodyCandidate(const Consensus::Params& params, const CBlockIndex& parent,
                     const std::vector<CMutableTransaction>& txs, CAmount claimedFees)
{
    A::Coinbase::Script fund;
    BOOST_REQUIRE(A::Payments::ResolveFund(params, fund));
    const int height = parent.nHeight + 1;
    CMutableTransaction cb;
    cb.nVersion = 1;
    cb.nType = TRANSACTION_NORMAL;
    cb.vin.resize(1);
    cb.vin[0].prevout.SetNull();
    cb.vin[0].scriptSig = CScript() << height << OP_0;
    cb.vout.emplace_back(2700 * A::COIN + claimedFees, CScript() << OP_TRUE);
    cb.vout.emplace_back(150 * A::COIN, CScript() << OP_RETURN);
    cb.vout.emplace_back(150 * A::COIN, CScript(fund.begin(), fund.end()));
    CBlock block;
    block.nVersion = 4;
    block.hashPrevBlock = parent.GetBlockHash();
    block.nTime = A::DEVELOPMENT_GENESIS_TIME + height * 120;
    block.nBits = A::DEVELOPMENT_GENESIS_BITS;
    block.vtx.push_back(MakeTransactionRef(cb));
    for (const auto& tx : txs) block.vtx.push_back(MakeTransactionRef(tx));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    return block;
}

CMutableTransaction Spend(const COutPoint& input, CAmount amount,
                          const CScript& destination = CScript() << OP_TRUE)
{
    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nType = TRANSACTION_NORMAL;
    tx.vin.emplace_back(input);
    tx.vout.emplace_back(amount, destination);
    return tx;
}

struct BodyFixture {
    Consensus::Params params{X::Parameters(TestFund())};
    const uint256 priorHash{uint256S("e1")}, parentHash{uint256S("e2")};
    CBlockIndex prior, parent;
    CCoinsView base;
    CCoinsViewCache coins{&base};
    explicit BodyFixture(int parentHeight = 50)
    {
        prior.phashBlock = &priorHash;
        prior.nHeight = parentHeight - 1;
        prior.nTime = A::DEVELOPMENT_GENESIS_TIME + (parentHeight - 1) * 120;
        parent.phashBlock = &parentHash;
        parent.nHeight = parentHeight;
        parent.pprev = &prior;
        parent.nTime = A::DEVELOPMENT_GENESIS_TIME + parentHeight * 120;
        coins.SetBestBlock(parentHash);
    }
    bool Prepare(const CBlock& block, X::PreparedBody& result, CValidationState& state)
    {
        const auto hash = block.GetHash();
        CBlockIndex child;
        Index(child, block, hash, parent.nHeight + 1, &parent);
        return X::PrepareBody(params, block, child, coins, result, state);
    }
    bool Prepare(const std::vector<CMutableTransaction>& txs, X::PreparedBody& result, CAmount fee = 0)
    {
        CValidationState state;
        return Prepare(BodyCandidate(params, parent, txs, fee), result, state);
    }
};

struct GenesisFixture {
    const A::Coinbase::Script fund{TestFund()};
    const Consensus::Params params{X::Parameters(fund)};
    CEvoDB db{1 << 20, true, true};
    const CBlock block{A::BuildDevelopmentGenesis()};
    const uint256 hash{block.GetHash()};
    CBlockIndex index;
    CCoinsView base;
    CCoinsViewCache coins{&base};
    GenesisFixture()
    {
        Index(index, block, hash, 0, nullptr);
        coins.SetBestBlock(hash);
    }
    void Initialize()
    {
        auto txn = db.BeginTransaction();
        CValidationState state;
        BOOST_REQUIRE(X::Initialize(db, fund, block, index, coins, state));
        txn->Commit();
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    CBlock FirstCandidate()
    {
        D::StoredState parent;
        BOOST_REQUIRE(D::ReadTip(db, index, coins, true, parent));
        A::Payments::ParentContext ctx;
        BOOST_REQUIRE(ctx.Load(db, index, parent.list, coins, true, true));
        CMutableTransaction cb;
        CValidationState state;
        BOOST_REQUIRE(A::Payments::BuildCandidateCoinbase(params, ctx, 0, 0,
            CScript() << OP_TRUE, cb, state));
        CBlock candidate;
        candidate.nVersion = 4;
        candidate.hashPrevBlock = hash;
        candidate.nTime = block.nTime + A::TARGET_SPACING;
        candidate.nBits = GetNextWorkRequired(&index, &candidate, params);
        candidate.vtx.push_back(MakeTransactionRef(cb));
        candidate.hashMerkleRoot = BlockMerkleRoot(candidate);
        return candidate;
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_connect_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(signed_spends_fees_and_private_overlay)
{
    BodyFixture f;
    CKey key;
    key.MakeNewKey(true);
    const CScript lock = GetScriptForRawPubKey(key.GetPubKey());
    const COutPoint input(uint256S("21"), 0);
    f.coins.AddCoin(input, Coin(CTxOut(100, lock), 20, false), false);
    auto spend = Spend(input, 90);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(key.Sign(SignatureHash(lock, CTransaction(spend), 0,
        SIGHASH_ALL, 100, SIGVERSION_BASE), sig));
    sig.push_back(SIGHASH_ALL);
    spend.vin[0].scriptSig = CScript() << sig;
    auto child = Spend(COutPoint(spend.GetHash(), 0), 83);
    const auto block = BodyCandidate(f.params, f.parent, {spend, child}, 17);
    X::PreparedBody prepared;
    CValidationState valid;
    BOOST_REQUIRE(f.Prepare(block, prepared, valid));
    BOOST_REQUIRE(prepared.coins);
    BOOST_CHECK_EQUAL(prepared.fees, 17);
    BOOST_CHECK(prepared.coins->GetBestBlock() == block.GetHash());
    BOOST_CHECK(!prepared.coins->HaveCoin(input));
    BOOST_CHECK(!prepared.coins->HaveCoin(COutPoint(spend.GetHash(), 0)));
    BOOST_CHECK(prepared.coins->HaveCoin(COutPoint(child.GetHash(), 0)));
    const auto cbid = block.vtx[0]->GetHash();
    BOOST_CHECK(prepared.coins->HaveCoin(COutPoint(cbid, 0)));
    BOOST_CHECK(!prepared.coins->HaveCoin(COutPoint(cbid, 1)));
    BOOST_CHECK(prepared.coins->HaveCoin(COutPoint(cbid, 2)));
    BOOST_CHECK(f.coins.HaveCoin(input));
    BOOST_CHECK(f.coins.GetBestBlock() == f.parentHash);
    BOOST_CHECK(!f.coins.HaveCoin(COutPoint(child.GetHash(), 0)));
    BOOST_CHECK(!f.coins.HaveCoin(COutPoint(cbid, 0)));

    auto forged = spend;
    forged.vout[0].nValue = 89; // signed output changed
    BOOST_CHECK(!f.Prepare({forged}, prepared, 11));
    BOOST_CHECK(!prepared.coins && prepared.fees == 0);
    forged = spend;
    forged.vin[0].scriptSig.clear();
    BOOST_CHECK(!f.Prepare({forged}, prepared, 10));
    BOOST_CHECK(!f.Prepare({child, spend}, prepared, 17));
    BOOST_CHECK(!f.Prepare({spend, spend}, prepared, 20));
    auto duplicate = spend;
    duplicate.vin.push_back(duplicate.vin[0]);
    BOOST_CHECK(!f.Prepare({duplicate}, prepared, 10));
    BOOST_CHECK(!f.Prepare({Spend(COutPoint(uint256S("99"), 0), 1)}, prepared));
    auto inflated = Spend(input, 101);
    BOOST_CHECK(!f.Prepare({inflated}, prepared));
    BOOST_CHECK(f.coins.HaveCoin(input));
    BOOST_CHECK(f.coins.GetBestBlock() == f.parentHash);
}

BOOST_AUTO_TEST_CASE(maturity_relative_locks_and_asset_exclusion)
{
    BodyFixture f;
    const COutPoint matured(uint256S("31"), 0), immature(uint256S("32"), 0),
        regular(uint256S("33"), 0);
    f.coins.AddCoin(matured, Coin(CTxOut(100, CScript() << OP_TRUE), 1, true), false);
    f.coins.AddCoin(immature, Coin(CTxOut(100, CScript() << OP_TRUE), 2, true), false);
    f.coins.AddCoin(regular, Coin(CTxOut(100, CScript() << OP_TRUE), 50, false), false);
    X::PreparedBody out;
    BOOST_REQUIRE(f.Prepare({Spend(matured, 99)}, out, 1));
    BOOST_CHECK_EQUAL(out.fees, 1);
    BOOST_CHECK(!f.Prepare({Spend(immature, 99)}, out, 1));
    BOOST_CHECK(!out.coins);
    auto relative = Spend(regular, 99);
    relative.vin[0].nSequence = 1;
    BOOST_CHECK(f.Prepare({relative}, out, 1));
    relative.vin[0].nSequence = 2;
    BOOST_CHECK(!f.Prepare({relative}, out, 1));
    relative.nLockTime = 51;
    relative.vin[0].nSequence = 0;
    BOOST_CHECK(!f.Prepare({relative}, out, 1));
    relative.nLockTime = 50;
    BOOST_CHECK(f.Prepare({relative}, out, 1));
    relative.nLockTime = 0;
    relative.vin[0].nSequence = CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG | 1;
    BOOST_CHECK(!f.Prepare({relative}, out, 1));
    relative.vin[0].nSequence = CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG;
    BOOST_CHECK(f.Prepare({relative}, out, 1));
    BOOST_CHECK(!f.Prepare({Spend(regular, 99, CScript() << OP_YERB_ASSET << OP_TRUE)}, out, 1));
    // Data containing byte 0xc0 is not an executed asset opcode.
    const CScript data = CScript() << OP_RETURN << std::vector<unsigned char>{0xc0};
    BOOST_CHECK(f.Prepare({Spend(regular, 99, data)}, out, 1));
    const CScript redeem = CScript() << OP_YERB_ASSET << OP_TRUE;
    const COutPoint p2sh(uint256S("34"), 0);
    f.coins.AddCoin(p2sh, Coin(CTxOut(10, GetScriptForDestination(CScriptID(redeem))), 50, false), false);
    auto p2shSpend = Spend(p2sh, 9);
    p2shSpend.vin[0].scriptSig = CScript() << std::vector<unsigned char>(redeem.begin(), redeem.end());
    BOOST_CHECK(!f.Prepare({p2shSpend}, out, 1));
    auto unsupported = Spend(regular, 99);
    unsupported.nVersion = 3;
    unsupported.nType = TRANSACTION_ASSET_REGISTER;
    unsupported.vExtraPayload = {1};
    BOOST_CHECK(!f.Prepare({unsupported}, out, 1));
    const auto coinbaseOnly = BodyCandidate(f.params, f.parent, {}, 0);
    const auto cbid = coinbaseOnly.vtx[0]->GetHash();
    BOOST_CHECK(!f.Prepare({Spend(COutPoint(cbid, 0), 2700 * A::COIN)}, out));
    auto corrupted = coinbaseOnly;
    corrupted.hashMerkleRoot.SetNull();
    CValidationState invalid;
    BOOST_CHECK(!f.Prepare(corrupted, out, invalid));
}

BOOST_AUTO_TEST_CASE(isolated_genesis_and_reject_unmined_candidate)
{
    GenesisFixture f;
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        BOOST_CHECK(!X::Initialize(f.db, {}, f.block, f.index, f.coins, state));
        BOOST_CHECK(!f.db.Exists(D::TipKey()));
        txn->Rollback();
    }
    f.Initialize();
    D::StoredState stored;
    BOOST_REQUIRE(D::ReadTip(f.db, f.index, f.coins, true, stored));
    BOOST_CHECK_EQUAL(stored.list.GetAllMNsCount(), 0U);
    BOOST_CHECK(!f.coins.HaveCoin(COutPoint(f.block.vtx[0]->GetHash(), 0)));
    auto candidate = f.FirstCandidate();
    auto checkReject = [&](const CBlock& bad, const std::string& expected) {
        const auto hash = bad.GetHash();
        CBlockIndex child;
        Index(child, bad, hash, 1, &f.index);
        X::ConnectedCandidate result;
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        BOOST_CHECK(!X::Connect(f.db, f.fund, bad, child, f.coins,
            f.block.GetBlockTime() + 120, false, result, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), expected);
        BOOST_CHECK(!result.body.coins);
        BOOST_CHECK(!f.db.Exists(D::StateKey(hash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(hash)));
        txn->Rollback();
    };
    auto badBits = candidate;
    ++badBits.nBits;
    checkReject(badBits, "bad-abyte-difficulty");
    auto badTime = candidate;
    badTime.nTime = f.block.nTime;
    checkReject(badTime, "bad-abyte-header-time-or-version");
    badTime.nTime = f.block.nTime + 8000;
    checkReject(badTime, "bad-abyte-header-time-or-version");
    // Deterministically locate an invalid proof. Do not assume nonce zero fails.
    for (uint32_t i = 0; i < 32; ++i) {
        candidate.nNonce = i;
        if (!CheckProofOfWork(candidate.ComputeHash(), candidate.nBits, f.params)) break;
    }
    BOOST_REQUIRE(!CheckProofOfWork(candidate.ComputeHash(), candidate.nBits, f.params));
    checkReject(candidate, "bad-abyte-proof-of-work");
    BOOST_CHECK(D::ReadTip(f.db, f.index, f.coins, true, stored));
    BOOST_CHECK(f.coins.GetBestBlock() == f.hash);
}

BOOST_AUTO_TEST_CASE(first_real_ghostrider_block_smoke)
{
    GenesisFixture f;
    f.Initialize();
    auto block = f.FirstCandidate();
    // Recorded by the successful isolated build gate run 48927423916.
    // Verify both hashes and the actual GhostRider proof on every test run.
    // This is a disposable fixture, not public network genesis or funding.
    block.nNonce = 1094;
    const auto proof = block.ComputeHash();
    BOOST_REQUIRE_EQUAL(block.GetHash().GetHex(),
        "9c2fae4bbcf3ab7510d29213d10221f8fb8faefc9a6e9c51b5538035d68322b3");
    BOOST_REQUIRE_EQUAL(proof.GetHex(),
        "000d021f1d030f1141a4a687e9be2d651e3fbbf5ff54457f375c1f69354333fb");
    BOOST_REQUIRE(CheckProofOfWork(proof, block.nBits, f.params));
    const auto hash = block.GetHash();
    CBlockIndex child;
    Index(child, block, hash, 1, &f.index);
    X::ConnectedCandidate result;
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        BOOST_REQUIRE(X::Connect(f.db, f.fund, block, child, f.coins,
            block.GetBlockTime(), true, result, state));
        BOOST_REQUIRE(result.body.coins);
        BOOST_CHECK(!f.db.Exists(D::StateKey(hash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(hash)));
        BOOST_CHECK(!f.db.Exists(X::UndoKey(hash)));
        BOOST_CHECK(!f.db.Exists(X::BlockKey(hash)));
        txn->Rollback();
    }
    result = {};
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        BOOST_REQUIRE(X::Connect(f.db, f.fund, block, child, f.coins,
            block.GetBlockTime(), false, result, state));
        BOOST_REQUIRE(result.body.coins);
        BOOST_CHECK_EQUAL(result.body.fees, 0);
        BOOST_CHECK_EQUAL(block.vtx[0]->vout[0].nValue, 2700 * A::COIN);
        BOOST_CHECK_EQUAL(block.vtx[0]->vout[1].nValue, 150 * A::COIN);
        BOOST_CHECK_EQUAL(block.vtx[0]->vout[2].nValue, 150 * A::COIN);
        BOOST_CHECK(result.body.coins->HaveCoin(COutPoint(block.vtx[0]->GetHash(), 0)));
        BOOST_CHECK(!result.body.coins->HaveCoin(COutPoint(block.vtx[0]->GetHash(), 1)));
        BOOST_CHECK(result.body.coins->HaveCoin(COutPoint(block.vtx[0]->GetHash(), 2)));
        BOOST_CHECK(f.db.Exists(D::StateKey(hash)));
        BOOST_CHECK(f.coins.GetBestBlock() == f.hash);
        BOOST_REQUIRE(result.body.coins->Flush());
        txn->Commit();
    }
    BOOST_REQUIRE(f.db.CommitRootTransaction());
    D::StoredState stored;
    BOOST_REQUIRE(D::ReadTip(f.db, child, f.coins, true, stored));
    BOOST_REQUIRE(D::AuditAncestry(f.db, child));
    BOOST_CHECK_EQUAL(stored.reward.record.height, 1);
    BOOST_CHECK_EQUAL(stored.reward.record.firstPaidHeight, 0);
    CDataStream bytes(SER_NETWORK, PROTOCOL_VERSION);
    bytes << block;
    std::cout << "AUSTRABYTE_FIRST_BLOCK_NONCE=" << block.nNonce << std::endl;
    std::cout << "AUSTRABYTE_FIRST_BLOCK_HASH=" << hash.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_FIRST_BLOCK_GHOSTRIDER=" << proof.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_FIRST_BLOCK_HEX=" << HexStr(bytes.begin(), bytes.end()) << std::endl;
    std::cout << "AUSTRABYTE_FIRST_BLOCK_CONNECTED=1" << std::endl;

    const COutPoint firstReward(block.vtx[0]->GetHash(), 0);
    BOOST_REQUIRE(f.coins.HaveCoin(firstReward));
    BOOST_CHECK_EQUAL(f.coins.AccessCoin(firstReward).nHeight, 1U);
    BOOST_CHECK(f.coins.AccessCoin(firstReward).IsCoinBase());

    // The actual connected block-one reward must not be spendable in block two.
    // PrepareBody runs before header validation; this candidate need not be mined.
    const auto immature = BodyCandidate(f.params, child,
        {Spend(firstReward, 2699 * A::COIN)}, A::COIN);
    const auto immatureHash = immature.GetHash();
    CBlockIndex immatureIndex;
    Index(immatureIndex, immature, immatureHash, 2, &child);
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        X::ConnectedCandidate rejected;
        BOOST_CHECK(!X::Connect(f.db, f.fund, immature, immatureIndex, f.coins,
            immature.GetBlockTime(), false, rejected, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-premature-spend-of-coinbase");
        BOOST_CHECK(!rejected.body.coins);
        BOOST_CHECK(!f.db.Exists(D::StateKey(immatureHash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(immatureHash)));
        txn->Rollback();
    }
    BOOST_REQUIRE(D::ReadTip(f.db, child, f.coins, true, stored));
    BOOST_CHECK(f.coins.HaveCoin(firstReward));

    // Replay the second offline proof captured by successful build gate 48928767902.
    // Every invocation checks the real hash, target and connection; no nonce search.
    auto second = BodyCandidate(f.params, child, {}, 0);
    second.nBits = GetNextWorkRequired(&child, &second, f.params);
    second.nNonce = 802;
    const auto secondProof = second.ComputeHash();
    BOOST_REQUIRE_EQUAL(second.GetHash().GetHex(),
        "cd8d36f3bdc8a70f8e408531ffdcfc62765b2979ca687fc6800bd9d0e60e9cf8");
    BOOST_REQUIRE_EQUAL(secondProof.GetHex(),
        "0011eedfe3693a1e5462c5635901c41fc888bfb3448f2aaa185888bac69c5a51");
    BOOST_REQUIRE(CheckProofOfWork(secondProof, second.nBits, f.params));
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &child);
    const COutPoint secondReward(second.vtx[0]->GetHash(), 0);
    BOOST_CHECK(firstReward != secondReward);

    // Stage a valid child, roll back without flushing the UTXO overlay,
    // then prove both the active marker and the spendable-output view are unchanged.
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        X::ConnectedCandidate staged;
        BOOST_REQUIRE(X::Connect(f.db, f.fund, second, secondIndex, f.coins,
            second.GetBlockTime(), false, staged, state));
        BOOST_REQUIRE(staged.body.coins);
        BOOST_CHECK(staged.body.coins->HaveCoin(secondReward));
        BOOST_CHECK(f.db.Exists(D::StateKey(secondHash)));
        BOOST_CHECK(!f.coins.HaveCoin(secondReward));
        txn->Rollback();
    }
    BOOST_CHECK(!f.db.Exists(D::StateKey(secondHash)));
    BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(secondHash)));
    BOOST_REQUIRE(D::ReadTip(f.db, child, f.coins, true, stored));
    const auto firstDigest = stored.digest;
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        X::ConnectedCandidate connected;
        BOOST_REQUIRE(X::Connect(f.db, f.fund, second, secondIndex, f.coins,
            second.GetBlockTime(), false, connected, state));
        BOOST_REQUIRE(connected.body.coins);
        BOOST_CHECK_EQUAL(connected.body.fees, 0);
        BOOST_CHECK(connected.body.coins->HaveCoin(firstReward));
        BOOST_CHECK(connected.body.coins->HaveCoin(secondReward));
        BOOST_CHECK(connected.body.coins->GetBestBlock() == secondHash);
        BOOST_CHECK(!connected.body.coins->HaveCoin(COutPoint(second.vtx[0]->GetHash(), 1)));
        BOOST_CHECK(connected.body.coins->HaveCoin(COutPoint(second.vtx[0]->GetHash(), 2)));
        BOOST_REQUIRE(connected.body.coins->Flush());
        txn->Commit();
    }
    BOOST_REQUIRE(f.db.CommitRootTransaction());
    BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    BOOST_REQUIRE(D::AuditAncestry(f.db, secondIndex));
    BOOST_CHECK(stored.previousDigest == firstDigest);
    BOOST_CHECK_EQUAL(stored.reward.record.height, 2);
    BOOST_CHECK_EQUAL(stored.reward.record.firstPaidHeight, 0);
    BOOST_CHECK_EQUAL(stored.list.GetAllMNsCount(), 0U);
    BOOST_REQUIRE(f.coins.HaveCoin(secondReward));
    BOOST_CHECK_EQUAL(f.coins.AccessCoin(secondReward).nHeight, 2U);
    BOOST_CHECK(f.coins.AccessCoin(secondReward).IsCoinBase());
    {
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        X::ConnectedCandidate duplicate;
        BOOST_CHECK(!X::Connect(f.db, f.fund, second, secondIndex, f.coins,
            second.GetBlockTime(), false, duplicate, state));
        BOOST_CHECK(!duplicate.body.coins);
        txn->Rollback();
    }
    BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    BOOST_CHECK(f.coins.HaveCoin(firstReward));
    BOOST_CHECK(f.coins.HaveCoin(secondReward));
    std::cout << "AUSTRABYTE_SECOND_BLOCK_NONCE=" << second.nNonce << std::endl;
    std::cout << "AUSTRABYTE_SECOND_BLOCK_HASH=" << secondHash.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_SECOND_BLOCK_GHOSTRIDER=" << secondProof.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_SECOND_BLOCK_CONNECTED=1" << std::endl;

    // Body-only maturity replay: use the actual block-one and block-two UTXOs,
    // but do not mine or connect the subsequent headers. PrepareBody validates
    // transactions and the coinbase; it does not establish proof of work or
    // persistent smartnode state. Keep all subsequent writes in a private
    // overlay and leave the verified block-two tip untouched.
    CCoinsViewCache replay(static_cast<CCoinsView*>(&f.coins));
    std::array<uint256, 50> replayHashes;
    std::array<CBlockIndex, 50> replayIndices;
    CBlockIndex* parent = &secondIndex;

    auto rejectBody = [&](const CBlock& bad, const std::string& reason) {
        const auto badHash = bad.GetHash();
        CBlockIndex badIndex;
        Index(badIndex, bad, badHash, parent->nHeight + 1, parent);
        X::PreparedBody rejected;
        CValidationState state;
        BOOST_CHECK(!X::PrepareBody(f.params, bad, badIndex, replay, rejected, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), reason);
        BOOST_CHECK(!rejected.coins);
        BOOST_CHECK(replay.GetBestBlock() == parent->GetBlockHash());
    };
    auto acceptBody = [&](const CBlock& body, CAmount expectedFees) {
        const int height = parent->nHeight + 1;
        const size_t slot = static_cast<size_t>(height - 3);
        BOOST_REQUIRE(slot < replayIndices.size());
        replayHashes[slot] = body.GetHash();
        auto& index = replayIndices[slot];
        Index(index, body, replayHashes[slot], height, parent);
        X::PreparedBody prepared;
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::PrepareBody(f.params, body, index, replay, prepared, state),
                              state.GetRejectReason());
        BOOST_REQUIRE(prepared.coins);
        BOOST_CHECK_EQUAL(prepared.fees, expectedFees);
        BOOST_CHECK_EQUAL(body.vtx[0]->vout[0].nValue, 2700 * A::COIN + expectedFees);
        BOOST_CHECK_EQUAL(body.vtx[0]->vout[1].nValue, 150 * A::COIN);
        BOOST_CHECK_EQUAL(body.vtx[0]->vout[2].nValue, 150 * A::COIN);
        const auto cbid = body.vtx[0]->GetHash();
        BOOST_CHECK(prepared.coins->HaveCoin(COutPoint(cbid, 0)));
        BOOST_CHECK(!prepared.coins->HaveCoin(COutPoint(cbid, 1)));
        BOOST_CHECK(prepared.coins->HaveCoin(COutPoint(cbid, 2)));
        BOOST_CHECK(replay.GetBestBlock() == parent->GetBlockHash());
        BOOST_REQUIRE(prepared.coins->Flush());
        BOOST_CHECK(replay.GetBestBlock() == index.GetBlockHash());
        parent = &index;
    };

    // Reject spending the block-one coinbase at every remaining immature
    // height, then advance the body-only UTXO view by one block.
    CKey recipientKey;
    recipientKey.MakeNewKey(true);
    const auto recipientLock = GetScriptForRawPubKey(recipientKey.GetPubKey());
    const auto spendFirst = Spend(firstReward, 2699 * A::COIN, recipientLock);
    const auto spendSecond = Spend(secondReward, 2699 * A::COIN);
    for (int height = 3; height <= 50; ++height) {
        BOOST_TEST_CONTEXT("immature coinbase at candidate height " << height) {
            BOOST_REQUIRE_EQUAL(parent->nHeight + 1, height);
            rejectBody(BodyCandidate(f.params, *parent, {spendFirst}, A::COIN),
                       "bad-txns-premature-spend-of-coinbase");
            BOOST_REQUIRE(replay.HaveCoin(firstReward));
            acceptBody(BodyCandidate(f.params, *parent, {}, 0), 0);
        }
    }

    // At candidate height 51, block one has depth 50 but block two has 49.
    BOOST_REQUIRE_EQUAL(parent->nHeight, 50);
    rejectBody(BodyCandidate(f.params, *parent, {spendSecond}, A::COIN),
               "bad-txns-premature-spend-of-coinbase");
    acceptBody(BodyCandidate(f.params, *parent, {spendFirst}, A::COIN), A::COIN);
    BOOST_REQUIRE_EQUAL(parent->nHeight, 51);
    BOOST_CHECK(!replay.HaveCoin(firstReward));
    BOOST_REQUIRE(replay.HaveCoin(secondReward));
    const COutPoint received(spendFirst.GetHash(), 0);
    BOOST_REQUIRE(replay.HaveCoin(received));
    BOOST_CHECK_EQUAL(replay.AccessCoin(received).out.nValue, 2699 * A::COIN);
    BOOST_CHECK(!replay.AccessCoin(received).IsCoinBase());
    BOOST_CHECK_EQUAL(replay.AccessCoin(received).nHeight, 51U);

    // Replaying the identical transaction hits the duplicate-output guard
    // before input validation, because its output is still unspent.
    rejectBody(BodyCandidate(f.params, *parent, {spendFirst}, A::COIN),
               "bad-abyte-duplicate-utxo");
    // A distinct transaction spending the same consumed coinbase must
    // reach the missing/spent-input guard, independently of duplicate IDs.
    auto conflictingSpend = spendFirst;
    conflictingSpend.vout[0].nValue -= A::COIN;
    BOOST_REQUIRE(conflictingSpend.GetHash() != spendFirst.GetHash());
    rejectBody(BodyCandidate(f.params, *parent, {conflictingSpend}, 2 * A::COIN),
               "bad-txns-inputs-missingorspent");
    BOOST_CHECK(!replay.HaveCoin(firstReward));
    BOOST_REQUIRE(replay.HaveCoin(received));
    BOOST_CHECK_EQUAL(replay.AccessCoin(received).out.nValue, 2699 * A::COIN);

    // At height 52, spend block two and the ordinary output from height 51.
    // The latter must pass real signature verification but is not subject
    // to coinbase maturity. Fees from both transactions go to the miner.
    auto spendReceived = Spend(received, 2698 * A::COIN);
    std::vector<unsigned char> signature;
    BOOST_REQUIRE(recipientKey.Sign(SignatureHash(recipientLock, CTransaction(spendReceived), 0,
        SIGHASH_ALL, 2699 * A::COIN, SIGVERSION_BASE), signature));
    signature.push_back(SIGHASH_ALL);
    spendReceived.vin[0].scriptSig = CScript() << signature;
    auto forged = spendReceived;
    --forged.vout[0].nValue;
    rejectBody(BodyCandidate(f.params, *parent, {forged}, A::COIN + 1),
               "bad-abyte-input-script");
    BOOST_REQUIRE(replay.HaveCoin(received));
    acceptBody(BodyCandidate(f.params, *parent, {spendSecond, spendReceived}, 2 * A::COIN),
               2 * A::COIN);
    BOOST_REQUIRE_EQUAL(parent->nHeight, 52);
    BOOST_CHECK(!replay.HaveCoin(secondReward));
    BOOST_CHECK(!replay.HaveCoin(received));
    const COutPoint finalOutput(spendReceived.GetHash(), 0);
    BOOST_REQUIRE(replay.HaveCoin(finalOutput));
    BOOST_CHECK_EQUAL(replay.AccessCoin(finalOutput).out.nValue, 2698 * A::COIN);
    BOOST_CHECK(replay.HaveCoin(COutPoint(spendSecond.GetHash(), 0)));

    // The replay must not publish an unmined header or modify the real
    // offline tip, its reward records, or its UTXOs.
    BOOST_CHECK(f.coins.GetBestBlock() == secondHash);
    BOOST_CHECK(f.coins.HaveCoin(firstReward));
    BOOST_CHECK(f.coins.HaveCoin(secondReward));
    BOOST_CHECK(!f.coins.HaveCoin(received));
    BOOST_CHECK(!f.coins.HaveCoin(finalOutput));
    BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    BOOST_REQUIRE(D::AuditAncestry(f.db, secondIndex));
    for (const auto& replayHash : replayHashes) {
        BOOST_CHECK(!f.db.Exists(D::StateKey(replayHash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(replayHash)));
    }
    std::cout << "AUSTRABYTE_MATURITY_BODY_REPLAY=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(connected_disk_reopen_and_mismatched_tip)
{
    // Only disposable directories and the two previously verified offline
    // blocks are used. No daemon, global data-directory change or P2P.
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-connect-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    const auto evoPath = temp.path / "evodb";
    const auto coinPath = temp.path / "chainstate";
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto firstHash = first.GetHash();
    CBlockIndex firstIndex;
    Index(firstIndex, first, firstHash, 1, &f.index);
    auto second = BodyCandidate(f.params, firstIndex, {}, 0);
    second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &firstIndex);
    BOOST_REQUIRE_EQUAL(firstHash.GetHex(),
        "9c2fae4bbcf3ab7510d29213d10221f8fb8faefc9a6e9c51b5538035d68322b3");
    BOOST_REQUIRE_EQUAL(secondHash.GetHex(),
        "cd8d36f3bdc8a70f8e408531ffdcfc62765b2979ca687fc6800bd9d0e60e9cf8");
    const COutPoint firstMiner(first.vtx[0]->GetHash(), 0);
    const COutPoint firstBurn(first.vtx[0]->GetHash(), 1);
    const COutPoint firstFund(first.vtx[0]->GetHash(), 2);
    const COutPoint secondMiner(second.vtx[0]->GetHash(), 0);
    const COutPoint secondBurn(second.vtx[0]->GetHash(), 1);
    const COutPoint secondFund(second.vtx[0]->GetHash(), 2);
    const COutPoint genesisOutput(f.block.vtx[0]->GetHash(), 0);
    uint256 firstDigest, secondDigest;
    D::StoredState stored;
    auto checkCoin = [](const CCoinsView& coins, const COutPoint& out, CAmount amount, unsigned int height) {
        Coin coin;
        BOOST_REQUIRE(coins.GetCoin(out, coin));
        BOOST_CHECK(!coin.IsSpent());
        BOOST_CHECK(coin.IsCoinBase());
        BOOST_CHECK_EQUAL(coin.nHeight, height);
        BOOST_CHECK_EQUAL(coin.out.nValue, amount);
    };
    auto connectAndPersist = [&](CEvoDB& db, CCoinsViewCache& coins,
                                const CBlock& block, const CBlockIndex& index) {
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            X::ConnectedCandidate connected;
            BOOST_REQUIRE_MESSAGE(X::Connect(db, f.fund, block, index, coins,
                block.GetBlockTime(), false, connected, state), state.GetRejectReason());
            BOOST_REQUIRE(connected.body.coins);
            BOOST_REQUIRE(connected.body.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
    };

    // Start both real LevelDB stores from an empty, isolated directory.
    {
        CEvoDB db(evoPath, 1 << 20, false, true);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, true);
        CCoinsViewCache coins(&diskCoins);
        coins.SetBestBlock(f.hash);
        BOOST_REQUIRE(coins.Flush());
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            BOOST_REQUIRE(X::Initialize(db, f.fund, f.block, f.index, coins, state));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        connectAndPersist(db, coins, first, firstIndex);
        BOOST_REQUIRE(D::ReadTip(db, firstIndex, diskCoins, true, stored));
        firstDigest = stored.digest;
        BOOST_REQUIRE(D::AuditAncestry(db, firstIndex));
        BOOST_CHECK(diskCoins.GetBestBlock() == firstHash);
        checkCoin(diskCoins, firstMiner, 2700 * A::COIN, 1);
        checkCoin(diskCoins, firstFund, 150 * A::COIN, 1);
        BOOST_CHECK(!diskCoins.HaveCoin(firstBurn));
        BOOST_CHECK(!diskCoins.HaveCoin(genesisOutput));
    }

    // Reopen both stores without wiping them. A second valid block can be
    // staged, but a rollback without flushing must leave no persisted child.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        CCoinsViewCache coins(&diskCoins);
        BOOST_REQUIRE(D::ReadTip(db, firstIndex, coins, true, stored));
        BOOST_CHECK(stored.digest == firstDigest);
        BOOST_REQUIRE(D::AuditAncestry(db, firstIndex));
        checkCoin(diskCoins, firstMiner, 2700 * A::COIN, 1);
        checkCoin(diskCoins, firstFund, 150 * A::COIN, 1);
        BOOST_CHECK(!diskCoins.HaveCoin(firstBurn));
        BOOST_CHECK(!diskCoins.HaveCoin(genesisOutput));
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            X::ConnectedCandidate staged;
            BOOST_REQUIRE(X::Connect(db, f.fund, second, secondIndex, coins,
                second.GetBlockTime(), false, staged, state));
            BOOST_REQUIRE(staged.body.coins);
            BOOST_CHECK(staged.body.coins->HaveCoin(secondMiner));
            BOOST_CHECK(!diskCoins.HaveCoin(secondMiner));
            txn->Rollback();
        }
        BOOST_REQUIRE(D::ReadTip(db, firstIndex, coins, true, stored));
        BOOST_CHECK(!db.Exists(D::StateKey(secondHash)));
        BOOST_CHECK(!db.Exists(A::Smartnodes::RewardRecordKey(secondHash)));

        // Deliberately persist ONLY the UTXO side of the second connection.
        // This models an interrupted cross-database update, not an actual
        // process kill or a power-loss durability guarantee.
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            X::ConnectedCandidate staged;
            BOOST_REQUIRE(X::Connect(db, f.fund, second, secondIndex, coins,
                second.GetBlockTime(), false, staged, state));
            BOOST_REQUIRE(staged.body.coins);
            secondDigest = staged.state.digest;
            BOOST_REQUIRE(staged.body.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Rollback();
        }
        BOOST_CHECK(diskCoins.GetBestBlock() == secondHash);
        BOOST_CHECK(!db.Exists(D::StateKey(secondHash)));
        BOOST_CHECK(!db.Exists(A::Smartnodes::RewardRecordKey(secondHash)));
    }

    // Reopen the deliberately inconsistent databases. The connector must
    // refuse both tips and a further connection rather than silently repair.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        CCoinsViewCache coins(&diskCoins);
        uint256 evoTip;
        BOOST_REQUIRE(db.Read(D::TipKey(), evoTip));
        BOOST_CHECK(evoTip == firstHash);
        BOOST_CHECK(diskCoins.GetBestBlock() == secondHash);
        BOOST_CHECK(!D::ReadTip(db, firstIndex, coins, true, stored));
        BOOST_CHECK(!D::ReadTip(db, secondIndex, coins, true, stored));
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            X::ConnectedCandidate rejected;
            BOOST_CHECK(!X::Connect(db, f.fund, second, secondIndex, coins,
                second.GetBlockTime(), false, rejected, state));
            BOOST_CHECK(!rejected.body.coins);
            txn->Rollback();
        }
        BOOST_CHECK(!db.Exists(D::StateKey(secondHash)));
        BOOST_CHECK(!db.Exists(A::Smartnodes::RewardRecordKey(secondHash)));
        checkCoin(diskCoins, secondMiner, 2700 * A::COIN, 2);
        checkCoin(diskCoins, secondFund, 150 * A::COIN, 2);
        BOOST_CHECK(!diskCoins.HaveCoin(secondBurn));

        // Fixture-only rewind: the known second block contains only its
        // coinbase. Remove precisely its two spendable outputs and restore
        // the known parent. A general undo/replay recovery engine remains
        // to be implemented; never use this shortcut for arbitrary blocks.
        BOOST_REQUIRE_EQUAL(second.vtx.size(), 1U);
        BOOST_REQUIRE(second.vtx[0]->IsCoinBase());
        BOOST_REQUIRE(coins.SpendCoin(secondMiner));
        BOOST_REQUIRE(coins.SpendCoin(secondFund));
        coins.SetBestBlock(firstHash);
        BOOST_REQUIRE(coins.Flush());
        BOOST_REQUIRE(D::ReadTip(db, firstIndex, diskCoins, true, stored));
        BOOST_CHECK(stored.digest == firstDigest);
        BOOST_CHECK(!diskCoins.HaveCoin(secondMiner));
        BOOST_CHECK(!diskCoins.HaveCoin(secondFund));
        checkCoin(diskCoins, firstMiner, 2700 * A::COIN, 1);

        // Replay the real proof and normal connector; it must reproduce
        // exactly the state digest computed before the interrupted update.
        connectAndPersist(db, coins, second, secondIndex);
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, diskCoins, true, stored));
        BOOST_CHECK(stored.digest == secondDigest);
    }

    // A second clean reopen must see the matching, recovered child state.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, diskCoins, true, stored));
        BOOST_REQUIRE(D::AuditAncestry(db, secondIndex));
        BOOST_CHECK(stored.digest == secondDigest);
        BOOST_CHECK(stored.previousDigest == firstDigest);
        BOOST_CHECK_EQUAL(stored.reward.record.height, 2);
        BOOST_CHECK_EQUAL(stored.reward.record.firstPaidHeight, 0);
        BOOST_CHECK_EQUAL(stored.list.GetAllMNsCount(), 0U);
        BOOST_CHECK(diskCoins.GetBestBlock() == secondHash);
        checkCoin(diskCoins, firstMiner, 2700 * A::COIN, 1);
        checkCoin(diskCoins, firstFund, 150 * A::COIN, 1);
        checkCoin(diskCoins, secondMiner, 2700 * A::COIN, 2);
        checkCoin(diskCoins, secondFund, 150 * A::COIN, 2);
        BOOST_CHECK(!diskCoins.HaveCoin(firstBurn));
        BOOST_CHECK(!diskCoins.HaveCoin(secondBurn));
        BOOST_CHECK(!diskCoins.HaveCoin(genesisOutput));
    }
    std::cout << "AUSTRABYTE_CONNECTED_DISK_REOPEN=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(competing_proof_of_work_branches)
{
    // Private fixture only: replay three previously verified proofs.
    // No network, daemon or selectable chain parameters.
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto firstHash = first.GetHash();
    CBlockIndex firstIndex;
    Index(firstIndex, first, firstHash, 1, &f.index);
    auto second = BodyCandidate(f.params, firstIndex, {}, 0);
    second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &firstIndex);

    auto sibling = second;
    CMutableTransaction siblingCb(*second.vtx[0]);
    siblingCb.vin[0].scriptSig = CScript() << 2 << OP_1;
    sibling.vtx[0] = MakeTransactionRef(siblingCb);
    sibling.hashMerkleRoot = BlockMerkleRoot(sibling);
    sibling.nBits = GetNextWorkRequired(&firstIndex, &sibling, f.params);
    // Recorded by successful build gate 48931211277.
    sibling.nNonce = 1657;
    const auto siblingProof = sibling.ComputeHash();
    BOOST_REQUIRE_EQUAL(sibling.GetHash().GetHex(),
        "668058a5aaf2be3d806ee265543ba9c605933c44d0e1b2f6f2c8f9b2fe0d90c7");
    BOOST_REQUIRE_EQUAL(siblingProof.GetHex(),
        "000fcd12cd3ef5c2b245bfcb935bf0ef03a64f3c8c6a0bf53308e88f8f0fe5d3");
    BOOST_REQUIRE(CheckProofOfWork(siblingProof, sibling.nBits, f.params));
    const auto siblingHash = sibling.GetHash();
    CBlockIndex siblingIndex;
    Index(siblingIndex, sibling, siblingHash, 2, &firstIndex);
    BOOST_REQUIRE(firstHash != secondHash);
    BOOST_REQUIRE(secondHash != siblingHash);
    BOOST_REQUIRE(second.vtx[0]->GetHash() != sibling.vtx[0]->GetHash());
    const COutPoint firstReward(first.vtx[0]->GetHash(), 0);
    const COutPoint secondReward(second.vtx[0]->GetHash(), 0);
    const COutPoint siblingReward(sibling.vtx[0]->GetHash(), 0);
    const COutPoint secondFund(second.vtx[0]->GetHash(), 2);
    const COutPoint siblingFund(sibling.vtx[0]->GetHash(), 2);
    const COutPoint secondBurn(second.vtx[0]->GetHash(), 1);
    const COutPoint siblingBurn(sibling.vtx[0]->GetHash(), 1);
    D::StoredState stored;
    X::BodyUndo activeUndo;
    auto connect = [&](const CBlock& block, const CBlockIndex& index) {
        {
            auto txn = f.db.BeginTransaction();
            X::ConnectedCandidate result;
            CValidationState state;
            BOOST_REQUIRE_MESSAGE(X::Connect(f.db, f.fund, block, index, f.coins,
                block.GetBlockTime(), false, result, state), state.GetRejectReason());
            BOOST_REQUIRE(result.body.coins);
            activeUndo = result.body.undo;
            BOOST_REQUIRE(result.body.coins->Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(f.db.CommitRootTransaction());
        BOOST_REQUIRE(D::ReadTip(f.db, index, f.coins, true, stored));
        BOOST_REQUIRE(D::AuditAncestry(f.db, index));
    };
    // Use the same checked undo path intended for ordinary transactions.
    auto rewind = [&](const CBlock& block, const CBlockIndex& index, bool commit) {
        BOOST_REQUIRE(D::ReadTip(f.db, index, f.coins, true, stored));
        auto txn = f.db.BeginTransaction();
        CValidationState state;
        std::unique_ptr<CCoinsViewCache> restored;
        BOOST_REQUIRE(X::Disconnect(f.db, f.fund, block, index, f.coins,
            activeUndo, false, restored, state));
        BOOST_REQUIRE(restored);
        BOOST_REQUIRE(D::ReadTip(f.db, *index.pprev, *restored, true, stored));
        BOOST_CHECK(f.coins.GetBestBlock() == index.GetBlockHash());
        BOOST_CHECK(restored->HaveCoin(firstReward));
        if (commit) {
            BOOST_REQUIRE(restored->Flush());
            txn->Commit();
            BOOST_REQUIRE(f.db.CommitRootTransaction());
            BOOST_REQUIRE(D::ReadTip(f.db, *index.pprev, f.coins, true, stored));
        } else {
            txn->Rollback();
            BOOST_REQUIRE(D::ReadTip(f.db, index, f.coins, true, stored));
        }
    };
    auto rejectWrongParent = [&](const CBlock& block, const CBlockIndex& index,
                                 const CBlockIndex& current) {
        auto txn = f.db.BeginTransaction();
        X::ConnectedCandidate result;
        CValidationState state;
        BOOST_CHECK(!X::Connect(f.db, f.fund, block, index, f.coins,
            block.GetBlockTime(), false, result, state));
        BOOST_CHECK(!result.body.coins);
        BOOST_CHECK(f.coins.GetBestBlock() == current.GetBlockHash());
        BOOST_REQUIRE(D::ReadTip(f.db, current, f.coins, true, stored));
        txn->Rollback();
    };

    connect(first, firstIndex);
    const auto firstDigest = stored.digest;
    connect(second, secondIndex);
    const auto secondDigest = stored.digest;
    BOOST_CHECK(stored.previousDigest == firstDigest);
    BOOST_CHECK(f.coins.HaveCoin(secondReward));
    BOOST_CHECK(f.coins.HaveCoin(secondFund));
    BOOST_CHECK(!f.coins.HaveCoin(siblingReward));
    BOOST_CHECK(!f.coins.HaveCoin(secondBurn));
    rejectWrongParent(sibling, siblingIndex, secondIndex);
    BOOST_CHECK(!f.db.Exists(D::StateKey(siblingHash)));
    {
        auto txn = f.db.BeginTransaction();
        BOOST_CHECK(!D::StageDisconnect(f.db, f.params, secondIndex, f.coins, true));
        BOOST_CHECK(!D::StageDisconnect(f.db, f.params, siblingIndex, f.coins, true));
        txn->Rollback();
    }
    // Abandon a staged rewind and verify the original tip and coins survive.
    rewind(second, secondIndex, false);
    BOOST_CHECK(stored.digest == secondDigest);
    BOOST_CHECK(f.coins.HaveCoin(secondReward));
    BOOST_CHECK(f.coins.HaveCoin(secondFund));

    rewind(second, secondIndex, true);
    BOOST_CHECK(stored.digest == firstDigest);
    BOOST_CHECK(!f.coins.HaveCoin(secondReward));
    BOOST_CHECK(!f.coins.HaveCoin(secondFund));
    BOOST_CHECK(D::ReadState(f.db, secondIndex, stored));
    BOOST_CHECK(stored.digest == secondDigest);

    connect(sibling, siblingIndex);
    const auto siblingDigest = stored.digest;
    BOOST_CHECK(stored.previousDigest == firstDigest);
    BOOST_CHECK(siblingDigest != secondDigest);
    BOOST_CHECK_EQUAL(stored.reward.record.height, 2);
    BOOST_CHECK_EQUAL(stored.reward.record.firstPaidHeight, 0);
    BOOST_CHECK_EQUAL(stored.list.GetAllMNsCount(), 0U);
    BOOST_CHECK(f.coins.HaveCoin(firstReward));
    BOOST_REQUIRE(f.coins.HaveCoin(siblingReward));
    BOOST_CHECK_EQUAL(f.coins.AccessCoin(siblingReward).out.nValue, 2700 * A::COIN);
    BOOST_REQUIRE(f.coins.HaveCoin(siblingFund));
    BOOST_CHECK_EQUAL(f.coins.AccessCoin(siblingFund).out.nValue, 150 * A::COIN);
    BOOST_CHECK(!f.coins.HaveCoin(siblingBurn));
    BOOST_CHECK(!f.coins.HaveCoin(secondReward));
    BOOST_CHECK(!f.coins.HaveCoin(secondFund));
    BOOST_CHECK(!D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    rejectWrongParent(second, secondIndex, siblingIndex);
    BOOST_REQUIRE(D::ReadState(f.db, secondIndex, stored));
    BOOST_CHECK(stored.digest == secondDigest);

    // Switch back through the common parent. Historical state must be
    // reproduced, not overwritten or borrowed from the competing branch.
    rewind(sibling, siblingIndex, true);
    BOOST_CHECK(stored.digest == firstDigest);
    BOOST_CHECK(!f.coins.HaveCoin(siblingReward));
    BOOST_CHECK(!f.coins.HaveCoin(siblingFund));
    connect(second, secondIndex);
    BOOST_CHECK(stored.digest == secondDigest);
    BOOST_CHECK(stored.previousDigest == firstDigest);
    BOOST_CHECK(f.coins.HaveCoin(firstReward));
    BOOST_CHECK(f.coins.HaveCoin(secondReward));
    BOOST_CHECK(f.coins.HaveCoin(secondFund));
    BOOST_CHECK(!f.coins.HaveCoin(siblingReward));
    BOOST_CHECK(!f.coins.HaveCoin(siblingFund));
    BOOST_CHECK(!f.coins.HaveCoin(secondBurn));
    BOOST_CHECK(!f.coins.HaveCoin(siblingBurn));
    BOOST_REQUIRE(D::ReadState(f.db, siblingIndex, stored));
    BOOST_CHECK(stored.digest == siblingDigest);
    BOOST_REQUIRE(D::AuditAncestry(f.db, siblingIndex));
    BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    std::cout << "AUSTRABYTE_SIBLING_BLOCK_NONCE=" << sibling.nNonce << std::endl;
    std::cout << "AUSTRABYTE_SIBLING_BLOCK_HASH=" << siblingHash.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_SIBLING_BLOCK_GHOSTRIDER=" << siblingProof.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_COMPETING_BRANCH_SWITCH=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(body_undo_restores_spent_inputs)
{
    // Explicit body-only test with synthetic mature funding. No unmined
    // block becomes an accepted chain tip or is written to the EvoDB.
    BodyFixture f;
    CKey key;
    key.MakeNewKey(true);
    const auto lock = GetScriptForRawPubKey(key.GetPubKey());
    const COutPoint original(uint256S("ba01"), 0), other(uint256S("ba02"), 0);
    f.coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
    f.coins.AddCoin(other, Coin(CTxOut(70, CScript() << OP_TRUE), 20, false), false);
    auto first = Spend(original, 90);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(key.Sign(SignatureHash(lock, CTransaction(first), 0,
        SIGHASH_ALL, 100, SIGVERSION_BASE), sig));
    sig.push_back(SIGHASH_ALL);
    first.vin[0].scriptSig = CScript() << sig;
    const COutPoint intermediate(first.GetHash(), 0);
    auto child = Spend(intermediate, 140);
    child.vin.emplace_back(other);
    child.vout.emplace_back(5, CScript() << OP_RETURN);
    const COutPoint finalOutput(child.GetHash(), 0), burn(child.GetHash(), 1);
    const auto block = BodyCandidate(f.params, f.parent, {first, child}, 25);
    const auto hash = block.GetHash();
    CBlockIndex index;
    Index(index, block, hash, 51, &f.parent);
    X::PreparedBody prepared;
    CValidationState valid;
    BOOST_REQUIRE(f.Prepare(block, prepared, valid));
    BOOST_REQUIRE(prepared.coins);
    BOOST_CHECK_EQUAL(prepared.fees, 25);
    const auto undo = prepared.undo;
    BOOST_CHECK(undo.blockHash == hash);
    BOOST_CHECK(undo.parentHash == f.parentHash);
    BOOST_REQUIRE_EQUAL(undo.spent.size(), 3U);
    BOOST_CHECK(undo.spent[0].empty());
    BOOST_REQUIRE_EQUAL(undo.spent[1].size(), 1U);
    BOOST_REQUIRE_EQUAL(undo.spent[2].size(), 2U);
    BOOST_CHECK_EQUAL(undo.spent[1][0].out.nValue, 100);
    BOOST_CHECK(undo.spent[1][0].IsCoinBase());
    BOOST_CHECK_EQUAL(undo.spent[2][0].nHeight, 51U);
    BOOST_CHECK_EQUAL(undo.spent[2][1].out.nValue, 70);
    BOOST_CHECK(!prepared.coins->HaveCoin(original));
    BOOST_CHECK(!prepared.coins->HaveCoin(other));
    BOOST_CHECK(!prepared.coins->HaveCoin(intermediate));
    BOOST_CHECK(!prepared.coins->HaveCoin(burn));
    BOOST_CHECK(prepared.coins->HaveCoin(finalOutput));

    // Exercise the versioned codec with ordinary (nonempty) input records.
    // This body-only fixture is not inserted into a validated block database.
    D::DiskEnvelope encoded;
    BOOST_REQUIRE(X::EncodeUndo(block, index, undo, encoded));
    X::BodyUndo decoded;
    BOOST_REQUIRE(X::DecodeUndo(block, index, encoded, decoded));
    BOOST_CHECK(decoded.digest == undo.digest);
    BOOST_REQUIRE_EQUAL(decoded.spent.size(), 3U);
    BOOST_REQUIRE_EQUAL(decoded.spent[2].size(), 2U);
    BOOST_CHECK(decoded.spent[1][0].out.scriptPubKey == lock);
    BOOST_CHECK(decoded.spent[1][0].IsCoinBase());
    BOOST_CHECK_EQUAL(decoded.spent[2][0].nHeight, 51U);
    D::DiskEnvelope corrupt = encoded;
    corrupt.payload.push_back(0);
    corrupt.digest = ::Hash(corrupt.payload.begin(), corrupt.payload.end());
    BOOST_CHECK(!X::DecodeUndo(block, index, corrupt, decoded));
    corrupt = encoded;
    corrupt.payload[0] = 2;
    corrupt.digest = ::Hash(corrupt.payload.begin(), corrupt.payload.end());
    BOOST_CHECK(!X::DecodeUndo(block, index, corrupt, decoded));
    BOOST_REQUIRE(X::DecodeUndo(block, index, encoded, decoded));

    // Failed undo checks never change the current logical UTXO view.
    auto reject = [&](const X::BodyUndo& bad, CCoinsViewCache& coins) {
        CValidationState state;
        std::unique_ptr<CCoinsViewCache> restored;
        BOOST_CHECK(!X::PrepareDisconnectBody(f.params, block, index, coins, bad, restored, state));
        BOOST_CHECK(!restored);
        BOOST_CHECK(coins.GetBestBlock() == hash);
    };
    auto bad = undo;
    bad.spent[1][0].out.nValue += 1;
    reject(bad, *prepared.coins);
    bad = undo;
    bad.blockHash = f.parentHash;
    reject(bad, *prepared.coins);
    bad = undo;
    bad.spent[2].pop_back();
    reject(bad, *prepared.coins);
    bad = undo;
    bad.spent[1][0].Clear();
    reject(bad, *prepared.coins);
    // Even with a newly computed checksum, an intra-block input with the
    // wrong amount must fail against the original transaction output.
    bad = undo;
    bad.spent[2][0].out.nValue -= 1;
    bad.digest = X::UndoDigest(bad);
    reject(bad, *prepared.coins);
    CCoinsViewCache incomplete(static_cast<CCoinsView*>(prepared.coins.get()));
    BOOST_REQUIRE(incomplete.SpendCoin(finalOutput));
    reject(undo, incomplete);
    BOOST_CHECK(prepared.coins->HaveCoin(finalOutput));

    BOOST_REQUIRE(prepared.coins->Flush());
    BOOST_CHECK(f.coins.GetBestBlock() == hash);
    std::unique_ptr<CCoinsViewCache> restored;
    CValidationState disconnectState;
    BOOST_REQUIRE(X::PrepareDisconnectBody(f.params, block, index, f.coins,
        decoded, restored, disconnectState));
    BOOST_REQUIRE(restored);
    BOOST_CHECK(restored->GetBestBlock() == f.parentHash);
    BOOST_REQUIRE(restored->HaveCoin(original));
    BOOST_CHECK_EQUAL(restored->AccessCoin(original).out.nValue, 100);
    BOOST_CHECK(restored->AccessCoin(original).out.scriptPubKey == lock);
    BOOST_CHECK(restored->AccessCoin(original).IsCoinBase());
    BOOST_CHECK_EQUAL(restored->AccessCoin(original).nHeight, 1U);
    BOOST_REQUIRE(restored->HaveCoin(other));
    BOOST_CHECK_EQUAL(restored->AccessCoin(other).out.nValue, 70);
    BOOST_CHECK_EQUAL(restored->AccessCoin(other).nHeight, 20U);
    BOOST_CHECK(!restored->AccessCoin(other).IsCoinBase());
    BOOST_CHECK(!restored->HaveCoin(finalOutput));
    BOOST_CHECK(!restored->HaveCoin(intermediate));
    BOOST_CHECK(!restored->HaveCoin(burn));
    for (size_t n = 0; n < block.vtx[0]->vout.size(); ++n)
        BOOST_CHECK(!restored->HaveCoin(COutPoint(block.vtx[0]->GetHash(), n)));
    BOOST_CHECK(f.coins.GetBestBlock() == hash);
    BOOST_CHECK(!f.coins.HaveCoin(original));
    BOOST_CHECK(f.coins.HaveCoin(finalOutput));
    BOOST_REQUIRE(restored->Flush());
    BOOST_CHECK(f.coins.GetBestBlock() == f.parentHash);
    BOOST_CHECK(f.coins.HaveCoin(original));
    BOOST_CHECK(f.coins.HaveCoin(other));
    BOOST_CHECK(!f.coins.HaveCoin(finalOutput));

    X::PreparedBody replay;
    CValidationState replayState;
    BOOST_REQUIRE(f.Prepare(block, replay, replayState));
    BOOST_CHECK_EQUAL(replay.fees, 25);
    BOOST_CHECK(replay.undo.digest == undo.digest);
    BOOST_REQUIRE(replay.coins);
    BOOST_CHECK(!replay.coins->HaveCoin(original));
    BOOST_CHECK(!replay.coins->HaveCoin(other));
    BOOST_CHECK(replay.coins->HaveCoin(finalOutput));
    std::cout << "AUSTRABYTE_BODY_UNDO_REPLAY=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(best_work_branch_selection_and_rollback)
{
    // Offline fixture: replay four previously verified GhostRider proofs.
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto firstHash = first.GetHash();
    CBlockIndex firstIndex;
    Index(firstIndex, first, firstHash, 1, &f.index);
    auto second = BodyCandidate(f.params, firstIndex, {}, 0);
    second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &firstIndex);
    auto sibling = second;
    CMutableTransaction siblingCb(*second.vtx[0]);
    siblingCb.vin[0].scriptSig = CScript() << 2 << OP_1;
    sibling.vtx[0] = MakeTransactionRef(siblingCb);
    sibling.hashMerkleRoot = BlockMerkleRoot(sibling);
    sibling.nBits = GetNextWorkRequired(&firstIndex, &sibling, f.params);
    sibling.nNonce = 1657;
    const auto siblingHash = sibling.GetHash();
    CBlockIndex siblingIndex;
    Index(siblingIndex, sibling, siblingHash, 2, &firstIndex);
    BOOST_REQUIRE_EQUAL(siblingHash.GetHex(),
        "668058a5aaf2be3d806ee265543ba9c605933c44d0e1b2f6f2c8f9b2fe0d90c7");

    auto third = BodyCandidate(f.params, siblingIndex, {}, 0);
    third.nBits = GetNextWorkRequired(&siblingIndex, &third, f.params);
    // Recorded by successful build gate 48932428747.
    third.nNonce = 1265;
    const auto thirdProof = third.ComputeHash();
    BOOST_REQUIRE_EQUAL(third.GetHash().GetHex(),
        "4301032ee68ca5a8cf3eaeef1163d7b39ba3a87d04e58e4c38510d8096ecb770");
    BOOST_REQUIRE_EQUAL(thirdProof.GetHex(),
        "0010688b7370e4fbb5ef9e28584df6fbdde47fd258012d2eb22681f4fa30021a");
    BOOST_REQUIRE(CheckProofOfWork(thirdProof, third.nBits, f.params));
    const auto thirdHash = third.GetHash();
    CBlockIndex thirdIndex;
    Index(thirdIndex, third, thirdHash, 3, &siblingIndex);
    const int64_t now = third.GetBlockTime();

    const COutPoint firstReward(first.vtx[0]->GetHash(), 0);
    const COutPoint secondReward(second.vtx[0]->GetHash(), 0);
    const COutPoint siblingReward(sibling.vtx[0]->GetHash(), 0);
    const COutPoint thirdReward(third.vtx[0]->GetHash(), 0);
    D::StoredState stored;
    auto connect = [&](const CBlock& block, const CBlockIndex& index, X::BodyUndo& undo) {
        auto txn = f.db.BeginTransaction();
        X::ConnectedCandidate connected;
        CValidationState state;
        BOOST_REQUIRE(X::Connect(f.db, f.fund, block, index, f.coins,
            now, false, connected, state));
        BOOST_REQUIRE(connected.body.coins);
        undo = connected.body.undo;
        BOOST_REQUIRE(connected.body.coins->Flush());
        txn->Commit();
        BOOST_REQUIRE(f.db.CommitRootTransaction());
    };
    X::BodyUndo firstUndo, secondUndo;
    connect(first, firstIndex, firstUndo);
    connect(second, secondIndex, secondUndo);
    BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
    const auto originalDigest = stored.digest;

    // Deliberately misleading cached chainwork must not influence selection.
    secondIndex.nChainWork = arith_uint256(999999999);
    siblingIndex.nChainWork = arith_uint256(9999999999ULL);
    thirdIndex.nChainWork = arith_uint256(0);
    const std::vector<X::BranchBlock> active{{&second, &secondIndex, &secondUndo}};
    const std::vector<X::BranchBlock> equal{{&sibling, &siblingIndex, nullptr}};
    const std::vector<X::BranchBlock> longer{
        {&sibling, &siblingIndex, nullptr}, {&third, &thirdIndex, nullptr}};

    auto assertOriginal = [&]() {
        BOOST_REQUIRE(D::ReadTip(f.db, secondIndex, f.coins, true, stored));
        BOOST_CHECK(stored.digest == originalDigest);
        BOOST_CHECK(f.coins.GetBestBlock() == secondHash);
        BOOST_CHECK(f.coins.HaveCoin(firstReward));
        BOOST_CHECK(f.coins.HaveCoin(secondReward));
        BOOST_CHECK(!f.coins.HaveCoin(siblingReward));
        BOOST_CHECK(!f.coins.HaveCoin(thirdReward));
        BOOST_CHECK(!f.db.Exists(D::StateKey(siblingHash)));
        BOOST_CHECK(!f.db.Exists(D::StateKey(thirdHash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(siblingHash)));
        BOOST_CHECK(!f.db.Exists(A::Smartnodes::RewardRecordKey(thirdHash)));
    };

    // Equal work and shorter chains leave the original tip in place.
    for (const auto& proposed : {equal, std::vector<X::BranchBlock>{}}) {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_REQUIRE(X::PrepareBetterBranch(f.db, f.fund, firstIndex, active,
            proposed, f.coins, now, result, state));
        BOOST_CHECK(!result.switched);
        BOOST_CHECK(!result.coins);
        BOOST_CHECK(result.undo.empty());
        BOOST_CHECK(result.candidateWork <= result.activeWork);
        if (!proposed.empty()) BOOST_CHECK(result.candidateWork == result.activeWork);
        txn->Rollback();
        assertOriginal();
    }

    // A non-contiguous path or incorrect difficulty is rejected.
    auto wrongBits = third;
    ++wrongBits.nBits;
    const auto wrongHash = wrongBits.GetHash();
    CBlockIndex wrongIndex;
    Index(wrongIndex, wrongBits, wrongHash, 3, &siblingIndex);
    const std::vector<X::BranchBlock> noncontiguous{{&third, &thirdIndex, nullptr}};
    const std::vector<X::BranchBlock> badDifficulty{
        {&sibling, &siblingIndex, nullptr}, {&wrongBits, &wrongIndex, nullptr}};
    for (const auto& proposed : {noncontiguous, badDifficulty}) {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_CHECK(!X::PrepareBetterBranch(f.db, f.fund, firstIndex, active,
            proposed, f.coins, now, result, state));
        BOOST_CHECK(!result.switched);
        BOOST_CHECK(!result.coins);
        txn->Rollback();
        assertOriginal();
    }

    // A valid higher-work header chain with an altered third body must not
    // activate. The sibling can be staged before that failure, so rollback
    // must cover the entire attempted switch, not just the final block.
    auto tampered = third;
    CMutableTransaction badCb(*third.vtx[0]);
    --badCb.vout[0].nValue;
    tampered.vtx[0] = MakeTransactionRef(badCb);
    BOOST_REQUIRE(tampered.GetHash() == thirdHash);
    const std::vector<X::BranchBlock> badBody{
        {&sibling, &siblingIndex, nullptr}, {&tampered, &thirdIndex, nullptr}};
    {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_CHECK(!X::PrepareBetterBranch(f.db, f.fund, firstIndex, active,
            badBody, f.coins, now, result, state));
        BOOST_CHECK(!result.switched);
        BOOST_CHECK(!result.coins);
        BOOST_CHECK(f.coins.GetBestBlock() == secondHash);
        BOOST_CHECK(f.coins.HaveCoin(secondReward));
        BOOST_CHECK(!f.coins.HaveCoin(siblingReward));
        txn->Rollback();
        assertOriginal();
    }

    // A successful preparation can also be abandoned without publishing it.
    {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_REQUIRE(X::PrepareBetterBranch(f.db, f.fund, firstIndex, active,
            longer, f.coins, now, result, state));
        BOOST_REQUIRE(result.switched);
        BOOST_REQUIRE(result.coins);
        BOOST_CHECK(result.candidateWork > result.activeWork);
        BOOST_CHECK(result.coins->GetBestBlock() == thirdHash);
        BOOST_CHECK(f.coins.GetBestBlock() == secondHash);
        txn->Rollback();
        assertOriginal();
    }

    // Commit only the fully validated higher-work branch.
    std::vector<X::BodyUndo> newUndo;
    {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::PrepareBetterBranch(f.db, f.fund, firstIndex, active,
            longer, f.coins, now, result, state), state.GetRejectReason());
        BOOST_REQUIRE(result.switched);
        BOOST_REQUIRE(result.coins);
        BOOST_REQUIRE_EQUAL(result.undo.size(), 2U);
        BOOST_CHECK(result.activeWork == GetBlockProof(secondIndex));
        const arith_uint256 expectedWork = GetBlockProof(siblingIndex) + GetBlockProof(thirdIndex);
        BOOST_CHECK(result.candidateWork == expectedWork);
        BOOST_CHECK(result.coins->HaveCoin(firstReward));
        BOOST_CHECK(result.coins->HaveCoin(siblingReward));
        BOOST_CHECK(result.coins->HaveCoin(thirdReward));
        BOOST_CHECK(!result.coins->HaveCoin(secondReward));
        newUndo = std::move(result.undo);
        BOOST_REQUIRE(result.coins->Flush());
        txn->Commit();
        BOOST_REQUIRE(f.db.CommitRootTransaction());
    }
    BOOST_REQUIRE(D::ReadTip(f.db, thirdIndex, f.coins, true, stored));
    BOOST_REQUIRE(D::AuditAncestry(f.db, thirdIndex));
    BOOST_CHECK_EQUAL(stored.reward.record.height, 3);
    const auto newDigest = stored.digest;
    BOOST_CHECK(f.coins.HaveCoin(firstReward));
    BOOST_CHECK(f.coins.HaveCoin(siblingReward));
    BOOST_CHECK(f.coins.HaveCoin(thirdReward));
    BOOST_CHECK(!f.coins.HaveCoin(secondReward));
    BOOST_REQUIRE(D::ReadState(f.db, secondIndex, stored));
    BOOST_CHECK(stored.digest == originalDigest);

    // Do not revert to a lower-work branch, even when its cached score
    // claims to be larger and its historical records remain available.
    const std::vector<X::BranchBlock> current{
        {&sibling, &siblingIndex, &newUndo[0]}, {&third, &thirdIndex, &newUndo[1]}};
    {
        auto txn = f.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        BOOST_REQUIRE(X::PrepareBetterBranch(f.db, f.fund, firstIndex, current,
            active, f.coins, now, result, state));
        BOOST_CHECK(!result.switched);
        BOOST_CHECK(!result.coins);
        BOOST_CHECK(result.activeWork > result.candidateWork);
        txn->Rollback();
    }
    BOOST_REQUIRE(D::ReadTip(f.db, thirdIndex, f.coins, true, stored));
    BOOST_CHECK(stored.digest == newDigest);
    std::cout << "AUSTRABYTE_BRANCH_EXTENSION_NONCE=" << third.nNonce << std::endl;
    std::cout << "AUSTRABYTE_BRANCH_EXTENSION_HASH=" << thirdHash.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_BRANCH_EXTENSION_GHOSTRIDER=" << thirdProof.GetHex() << std::endl;
    std::cout << "AUSTRABYTE_BEST_WORK_BRANCH=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(independent_nodes_serialized_block_sync)
{
    // In-process transport fixture only. Each node owns its own coin view,
    // EvoDB, block index and undo. Only serialized block bytes cross the
    // simulated transport. No sockets, peer protocol, daemon or public chain.
    using Bytes = std::vector<unsigned char>;
    using Payloads = std::vector<Bytes>;
    struct LocalBlock {
        CBlock block;
        uint256 hash;
        CBlockIndex index;
        X::BodyUndo undo;
    };
    using LocalChain = std::vector<std::unique_ptr<LocalBlock>>;

    GenesisFixture a, b;
    a.Initialize();
    b.Initialize();
    BOOST_REQUIRE(a.hash == b.hash);
    BOOST_REQUIRE(&a.db != &b.db);
    BOOST_REQUIRE(&a.coins != &b.coins);

    auto encode = [](const CBlock& block) -> Bytes {
        CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
        stream << block;
        return Bytes(stream.begin(), stream.end());
    };
    const auto first = [&]() {
        auto block = a.FirstCandidate();
        block.nNonce = 1094;
        return block;
    }();
    const auto firstHash = first.GetHash();
    CBlockIndex fixtureFirst;
    Index(fixtureFirst, first, firstHash, 1, &a.index);
    auto second = BodyCandidate(a.params, fixtureFirst, {}, 0);
    second.nBits = GetNextWorkRequired(&fixtureFirst, &second, a.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    auto sibling = second;
    CMutableTransaction siblingCb(*second.vtx[0]);
    siblingCb.vin[0].scriptSig = CScript() << 2 << OP_1;
    sibling.vtx[0] = MakeTransactionRef(siblingCb);
    sibling.hashMerkleRoot = BlockMerkleRoot(sibling);
    sibling.nBits = GetNextWorkRequired(&fixtureFirst, &sibling, a.params);
    sibling.nNonce = 1657;
    const auto siblingHash = sibling.GetHash();
    CBlockIndex fixtureSibling;
    Index(fixtureSibling, sibling, siblingHash, 2, &fixtureFirst);
    auto third = BodyCandidate(a.params, fixtureSibling, {}, 0);
    third.nBits = GetNextWorkRequired(&fixtureSibling, &third, a.params);
    third.nNonce = 1265;
    const auto thirdHash = third.GetHash();
    BOOST_REQUIRE_EQUAL(thirdHash.GetHex(),
        "4301032ee68ca5a8cf3eaeef1163d7b39ba3a87d04e58e4c38510d8096ecb770");
    const int64_t now = third.GetBlockTime();

    // The receiver reconstructs every block/index locally. Candidate
    // validation and branch selection are the production-independent
    // development helpers, not an assertion that the sender is trusted.
    // The returned chain must be retained by the receiver for index lifetime.
    // This fixture uses complete bounded batches, not a P2P message parser.
    auto receive = [&](GenesisFixture& node, CBlockIndex& fork,
                       const std::vector<X::BranchBlock>& active,
                       const Payloads& payloads, LocalChain& accepted,
                       bool& switched) -> bool {
        switched = false;
        BOOST_REQUIRE(accepted.empty());
        LocalChain decoded;
        std::vector<X::BranchBlock> candidate;
        CBlockIndex* parent = &fork;
        for (const auto& payload : payloads) {
            if (payload.empty() || payload.size() > MaxBlockSize(true)) return false;
            auto entry = std::make_unique<LocalBlock>();
            try {
                CDataStream stream(payload, SER_NETWORK, PROTOCOL_VERSION);
                stream >> entry->block;
                if (!stream.empty() || encode(entry->block) != payload) return false;
            } catch (const std::ios_base::failure&) {
                return false;
            }
            if (entry->block.hashPrevBlock != parent->GetBlockHash()) return false;
            entry->hash = entry->block.GetHash();
            Index(entry->index, entry->block, entry->hash, parent->nHeight + 1, parent);
            candidate.push_back({&entry->block, &entry->index, nullptr});
            parent = &entry->index;
            decoded.push_back(std::move(entry));
        }
        auto txn = node.db.BeginTransaction();
        X::PreparedBranch result;
        CValidationState state;
        if (!X::PrepareBetterBranch(node.db, node.fund, fork, active, candidate,
                                    node.coins, now, result, state)) {
            txn->Rollback();
            return false;
        }
        if (!result.switched) {
            BOOST_CHECK(!result.coins);
            BOOST_CHECK(result.undo.empty());
            txn->Rollback();
            return true;
        }
        BOOST_REQUIRE(result.coins);
        BOOST_REQUIRE_EQUAL(result.undo.size(), decoded.size());
        for (size_t i = 0; i < decoded.size(); ++i)
            decoded[i]->undo = std::move(result.undo[i]);
        BOOST_REQUIRE(result.coins->Flush());
        txn->Commit();
        BOOST_REQUIRE(node.db.CommitRootTransaction());
        accepted = std::move(decoded);
        switched = true;
        return true;
    };

    const auto firstBytes = encode(first);
    const auto secondBytes = encode(second);
    const auto siblingBytes = encode(sibling);
    const auto thirdBytes = encode(third);
    bool switched = false;
    LocalChain aOriginal, bOriginal;
    BOOST_REQUIRE(receive(a, a.index, {}, {firstBytes, secondBytes}, aOriginal, switched));
    BOOST_REQUIRE(switched);
    BOOST_REQUIRE_EQUAL(aOriginal.size(), 2U);
    BOOST_REQUIRE(receive(b, b.index, {}, {firstBytes, siblingBytes, thirdBytes}, bOriginal, switched));
    BOOST_REQUIRE(switched);
    BOOST_REQUIRE_EQUAL(bOriginal.size(), 3U);
    BOOST_CHECK(aOriginal[0]->index.pprev == &a.index);
    BOOST_CHECK(bOriginal[0]->index.pprev == &b.index);
    BOOST_CHECK(&aOriginal[0]->index != &bOriginal[0]->index);
    BOOST_CHECK(aOriginal[1]->index.pprev == &aOriginal[0]->index);
    BOOST_CHECK(bOriginal[2]->index.pprev == &bOriginal[1]->index);
    BOOST_CHECK(a.coins.GetBestBlock() == secondHash);
    BOOST_CHECK(b.coins.GetBestBlock() == thirdHash);

    D::StoredState stateA, stateB;
    BOOST_REQUIRE(D::ReadTip(a.db, aOriginal[1]->index, a.coins, true, stateA));
    const auto aDigest = stateA.digest;
    BOOST_REQUIRE(D::ReadTip(b.db, bOriginal[2]->index, b.coins, true, stateB));
    const auto bDigest = stateB.digest;
    BOOST_CHECK(aDigest != bDigest);

    const COutPoint oldReward(second.vtx[0]->GetHash(), 0);
    const COutPoint newReward(sibling.vtx[0]->GetHash(), 0);
    const COutPoint extensionReward(third.vtx[0]->GetHash(), 0);
    const std::vector<X::BranchBlock> aActive{
        {&aOriginal[1]->block, &aOriginal[1]->index, &aOriginal[1]->undo}};
    auto assertUnchanged = [&]() {
        BOOST_REQUIRE(D::ReadTip(a.db, aOriginal[1]->index, a.coins, true, stateA));
        BOOST_CHECK(stateA.digest == aDigest);
        BOOST_CHECK(a.coins.GetBestBlock() == secondHash);
        BOOST_CHECK(a.coins.HaveCoin(oldReward));
        BOOST_CHECK(!a.coins.HaveCoin(newReward));
        BOOST_CHECK(!a.coins.HaveCoin(extensionReward));
        BOOST_CHECK(!a.db.Exists(D::StateKey(siblingHash)));
        BOOST_CHECK(!a.db.Exists(D::StateKey(thirdHash)));
        BOOST_CHECK(!a.db.Exists(A::Smartnodes::RewardRecordKey(siblingHash)));
        BOOST_REQUIRE(D::ReadTip(b.db, bOriginal[2]->index, b.coins, true, stateB));
        BOOST_CHECK(stateB.digest == bDigest);
    };

    // Bytes must come from the sending node's own locally decoded blocks.
    const auto sentSibling = encode(bOriginal[1]->block);
    const auto sentThird = encode(bOriginal[2]->block);
    auto truncated = sentThird;
    BOOST_REQUIRE(truncated.size() > 1);
    truncated.pop_back();
    auto trailing = sentThird;
    trailing.push_back(0);
    auto tampered = bOriginal[2]->block;
    CMutableTransaction badCb(*tampered.vtx[0]);
    --badCb.vout[0].nValue;
    tampered.vtx[0] = MakeTransactionRef(badCb);
    BOOST_REQUIRE(tampered.GetHash() == thirdHash);
    const std::vector<Payloads> invalid{
        {Bytes{}}, {sentSibling, truncated}, {sentSibling, trailing},
        {sentThird, sentSibling}, {sentSibling, encode(tampered)}};
    LocalChain aReceived;
    for (const auto& payloads : invalid) {
        BOOST_CHECK(!receive(a, aOriginal[0]->index, aActive, payloads, aReceived, switched));
        BOOST_CHECK(!switched);
        BOOST_CHECK(aReceived.empty());
        assertUnchanged();
    }

    // An equal-work announcement does not replace the active chain.
    BOOST_REQUIRE(receive(a, aOriginal[0]->index, aActive, {sentSibling}, aReceived, switched));
    BOOST_CHECK(!switched);
    BOOST_CHECK(aReceived.empty());
    assertUnchanged();

    // A receives B's higher-work branch without copying any trusted state.
    BOOST_REQUIRE(receive(a, aOriginal[0]->index, aActive,
        {sentSibling, sentThird}, aReceived, switched));
    BOOST_REQUIRE(switched);
    BOOST_REQUIRE_EQUAL(aReceived.size(), 2U);
    BOOST_CHECK(aReceived[0]->index.pprev == &aOriginal[0]->index);
    BOOST_CHECK(aReceived[1]->index.pprev == &aReceived[0]->index);
    BOOST_CHECK(&aReceived[1]->index != &bOriginal[2]->index);
    BOOST_REQUIRE(D::ReadTip(a.db, aReceived[1]->index, a.coins, true, stateA));
    BOOST_REQUIRE(D::ReadTip(b.db, bOriginal[2]->index, b.coins, true, stateB));
    BOOST_CHECK(stateA.digest == bDigest);
    BOOST_CHECK(stateA.digest == stateB.digest);
    BOOST_CHECK_EQUAL(stateA.reward.record.height, 3);
    BOOST_CHECK(aReceived[0]->undo.digest == bOriginal[1]->undo.digest);
    BOOST_CHECK(aReceived[1]->undo.digest == bOriginal[2]->undo.digest);
    BOOST_REQUIRE(D::AuditAncestry(a.db, aReceived[1]->index));
    BOOST_REQUIRE(D::AuditAncestry(b.db, bOriginal[2]->index));
    BOOST_CHECK(!a.coins.HaveCoin(oldReward));
    BOOST_CHECK(!b.coins.HaveCoin(oldReward));
    BOOST_CHECK(a.coins.HaveCoin(newReward));
    BOOST_CHECK(a.coins.HaveCoin(extensionReward));

    // Compare every fixture output, including burned and orphaned rewards.
    for (const CBlock* block : {&first, static_cast<const CBlock*>(&second),
                               static_cast<const CBlock*>(&sibling), static_cast<const CBlock*>(&third)}) {
        for (size_t n = 0; n < block->vtx[0]->vout.size(); ++n) {
            const COutPoint out(block->vtx[0]->GetHash(), n);
            Coin coinA, coinB;
            const bool haveA = a.coins.GetCoin(out, coinA);
            const bool haveB = b.coins.GetCoin(out, coinB);
            BOOST_CHECK_EQUAL(haveA, haveB);
            if (haveA && haveB) {
                BOOST_CHECK(coinA.out == coinB.out);
                BOOST_CHECK_EQUAL(coinA.nHeight, coinB.nHeight);
                BOOST_CHECK_EQUAL(coinA.IsCoinBase(), coinB.IsCoinBase());
            }
        }
    }
    BOOST_REQUIRE(D::ReadState(a.db, aOriginal[1]->index, stateA));
    BOOST_CHECK(stateA.digest == aDigest);

    // B rejects a stale lower-work announcement from A's old history.
    const std::vector<X::BranchBlock> bActive{
        {&bOriginal[1]->block, &bOriginal[1]->index, &bOriginal[1]->undo},
        {&bOriginal[2]->block, &bOriginal[2]->index, &bOriginal[2]->undo}};
    LocalChain stale;
    BOOST_REQUIRE(receive(b, bOriginal[0]->index, bActive,
        {encode(aOriginal[1]->block)}, stale, switched));
    BOOST_CHECK(!switched);
    BOOST_CHECK(stale.empty());
    BOOST_REQUIRE(D::ReadTip(b.db, bOriginal[2]->index, b.coins, true, stateB));
    BOOST_CHECK(stateB.digest == bDigest);
    BOOST_REQUIRE(D::ReadTip(a.db, aReceived[1]->index, a.coins, true, stateA));
    BOOST_CHECK(stateA.digest == stateB.digest);
    std::cout << "AUSTRABYTE_INDEPENDENT_NODE_SYNC=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(persistent_undo_restart_branch_switch)
{
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-undo-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    const auto evoPath = temp.path / "evodb";
    const auto coinPath = temp.path / "chainstate";
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto firstHash = first.GetHash();
    CBlockIndex firstIndex;
    Index(firstIndex, first, firstHash, 1, &f.index);
    auto second = BodyCandidate(f.params, firstIndex, {}, 0);
    second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &firstIndex);
    auto sibling = second;
    CMutableTransaction siblingCb(*second.vtx[0]);
    siblingCb.vin[0].scriptSig = CScript() << 2 << OP_1;
    sibling.vtx[0] = MakeTransactionRef(siblingCb);
    sibling.hashMerkleRoot = BlockMerkleRoot(sibling);
    sibling.nBits = GetNextWorkRequired(&firstIndex, &sibling, f.params);
    sibling.nNonce = 1657;
    const auto siblingHash = sibling.GetHash();
    CBlockIndex siblingIndex;
    Index(siblingIndex, sibling, siblingHash, 2, &firstIndex);
    auto third = BodyCandidate(f.params, siblingIndex, {}, 0);
    third.nBits = GetNextWorkRequired(&siblingIndex, &third, f.params);
    third.nNonce = 1265;
    const auto thirdHash = third.GetHash();
    CBlockIndex thirdIndex;
    Index(thirdIndex, third, thirdHash, 3, &siblingIndex);
    const int64_t now = third.GetBlockTime();
    const COutPoint oldReward(second.vtx[0]->GetHash(), 0);
    const COutPoint newReward(sibling.vtx[0]->GetHash(), 0);
    const COutPoint thirdReward(third.vtx[0]->GetHash(), 0);
    const std::vector<X::BranchBlock> original{
        {&first, &firstIndex, nullptr}, {&second, &secondIndex, nullptr}};
    const std::vector<X::BranchBlock> active{{&second, &secondIndex, nullptr}};
    const std::vector<X::BranchBlock> replacement{
        {&sibling, &siblingIndex, nullptr}, {&third, &thirdIndex, nullptr}};
    uint256 savedState, savedUndo, replacementState;
    D::StoredState stored;
    {
        CEvoDB db(evoPath, 1 << 20, false, true);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, true);
        CCoinsViewCache coins(&diskCoins);
        coins.SetBestBlock(f.hash);
        BOOST_REQUIRE(coins.Flush());
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            BOOST_REQUIRE(X::Initialize(db, f.fund, f.block, f.index, coins, state));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        {
            auto txn = db.BeginTransaction();
            X::PreparedBranch result;
            CValidationState state;
            BOOST_REQUIRE_MESSAGE(X::PrepareBetterBranch(db, f.fund, f.index, {},
                original, coins, now, result, state), state.GetRejectReason());
            BOOST_REQUIRE(result.switched);
            BOOST_REQUIRE(result.coins);
            BOOST_REQUIRE_EQUAL(result.undo.size(), 2U);
            savedUndo = result.undo[1].digest;
            BOOST_REQUIRE(result.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, diskCoins, true, stored));
        savedState = stored.digest;
    }

    // Both stores are reopened. Block/index fixtures remain available, but
    // no in-memory undo objects from the previous connection are retained.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        CCoinsViewCache coins(&diskCoins);
        X::BodyUndo restored;
        BOOST_REQUIRE(X::ReadUndo(db, second, secondIndex, restored));
        BOOST_CHECK(restored.digest == savedUndo);
        BOOST_CHECK(!X::ReadUndo(db, f.block, f.index, restored));
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, coins, true, stored));
        BOOST_CHECK(stored.digest == savedState);
        D::DiskEnvelope originalRecord;
        BOOST_REQUIRE(db.Read(X::UndoKey(secondHash), originalRecord));
        auto corrupt = originalRecord;
        corrupt.payload.back() ^= 1;
        // Test missing, checksum corruption, and a record from another block.
        D::DiskEnvelope otherRecord;
        BOOST_REQUIRE(db.Read(X::UndoKey(firstHash), otherRecord));
        for (int mode = 0; mode < 3; ++mode) {
            auto txn = db.BeginTransaction();
            if (mode == 0) db.Erase(X::UndoKey(secondHash));
            else db.Write(X::UndoKey(secondHash), mode == 1 ? corrupt : otherRecord);
            X::PreparedBranch result;
            CValidationState state;
            BOOST_CHECK(!X::PrepareBetterBranch(db, f.fund, firstIndex, active,
                replacement, coins, now, result, state));
            BOOST_CHECK(!result.coins);
            BOOST_CHECK(!result.switched);
            BOOST_CHECK(!db.Exists(X::UndoKey(siblingHash)));
            BOOST_CHECK(coins.HaveCoin(oldReward));
            BOOST_CHECK(!coins.HaveCoin(newReward));
            txn->Rollback();
            BOOST_REQUIRE(D::ReadTip(db, secondIndex, coins, true, stored));
            BOOST_CHECK(stored.digest == savedState);
        }

        // A fully staged switch can be abandoned without publishing undo
        // records, reward records or UTXOs for the candidate branch.
        {
            auto txn = db.BeginTransaction();
            X::PreparedBranch result;
            CValidationState state;
            BOOST_REQUIRE(X::PrepareBetterBranch(db, f.fund, firstIndex, active,
                replacement, coins, now, result, state));
            BOOST_REQUIRE(result.switched);
            BOOST_CHECK(db.Exists(X::UndoKey(siblingHash)));
            BOOST_CHECK(db.Exists(X::UndoKey(thirdHash)));
            txn->Rollback();
        }
        BOOST_CHECK(!db.Exists(X::UndoKey(siblingHash)));
        BOOST_CHECK(!db.Exists(X::UndoKey(thirdHash)));
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, coins, true, stored));
        BOOST_CHECK(stored.digest == savedState);

        {
            auto txn = db.BeginTransaction();
            X::PreparedBranch result;
            CValidationState state;
            BOOST_REQUIRE_MESSAGE(X::PrepareBetterBranch(db, f.fund, firstIndex, active,
                replacement, coins, now, result, state), state.GetRejectReason());
            BOOST_REQUIRE(result.switched);
            BOOST_REQUIRE(result.coins);
            BOOST_REQUIRE(result.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        BOOST_REQUIRE(D::ReadTip(db, thirdIndex, diskCoins, true, stored));
        replacementState = stored.digest;
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        CCoinsViewCache coins(&diskCoins);
        BOOST_REQUIRE(D::ReadTip(db, thirdIndex, coins, true, stored));
        BOOST_REQUIRE(D::AuditAncestry(db, thirdIndex));
        BOOST_CHECK(stored.digest == replacementState);
        BOOST_CHECK(!coins.HaveCoin(oldReward));
        BOOST_CHECK(coins.HaveCoin(newReward));
        BOOST_CHECK(coins.HaveCoin(thirdReward));
        X::BodyUndo loaded;
        BOOST_REQUIRE(X::ReadUndo(db, second, secondIndex, loaded));
        BOOST_CHECK(loaded.digest == savedUndo);
        BOOST_REQUIRE(X::ReadUndo(db, sibling, siblingIndex, loaded));
        BOOST_REQUIRE(X::ReadUndo(db, third, thirdIndex, loaded));
        // A loaded record is sufficient for a checked rewind after restart.
        auto txn = db.BeginTransaction();
        std::unique_ptr<CCoinsViewCache> parent;
        CValidationState state;
        BOOST_REQUIRE(X::Disconnect(db, f.fund, third, thirdIndex, coins,
            loaded, false, parent, state));
        BOOST_REQUIRE(parent);
        BOOST_REQUIRE(D::ReadTip(db, siblingIndex, *parent, true, stored));
        BOOST_CHECK(!parent->HaveCoin(thirdReward));
        BOOST_CHECK(parent->HaveCoin(newReward));
        txn->Rollback();
        BOOST_REQUIRE(D::ReadTip(db, thirdIndex, coins, true, stored));
        BOOST_CHECK(stored.digest == replacementState);
    }
    std::cout << "AUSTRABYTE_PERSISTENT_UNDO_RESTART=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(persistent_block_history_reconstruction)
{
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-history-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    const auto evoPath = temp.path / "evodb";
    const auto coinPath = temp.path / "chainstate";
    const auto fund = TestFund();
    const int64_t now = A::DEVELOPMENT_GENESIS_TIME + 360;
    uint256 oldTip, newTip, common, newParent, oldDigest, newDigest;
    arith_uint256 expectedWork;
    // All block and index fixtures are destroyed before the first reopen.
    {
        GenesisFixture f;
        f.Initialize();
        auto first = f.FirstCandidate();
        first.nNonce = 1094;
        const auto firstHash = first.GetHash();
        common = firstHash;
        CBlockIndex firstIndex;
        Index(firstIndex, first, firstHash, 1, &f.index);
        auto second = BodyCandidate(f.params, firstIndex, {}, 0);
        second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
        second.nNonce = 802;
        const auto secondHash = second.GetHash();
        oldTip = secondHash;
        CBlockIndex secondIndex;
        Index(secondIndex, second, secondHash, 2, &firstIndex);
        auto sibling = second;
        CMutableTransaction siblingCb(*second.vtx[0]);
        siblingCb.vin[0].scriptSig = CScript() << 2 << OP_1;
        sibling.vtx[0] = MakeTransactionRef(siblingCb);
        sibling.hashMerkleRoot = BlockMerkleRoot(sibling);
        sibling.nBits = GetNextWorkRequired(&firstIndex, &sibling, f.params);
        sibling.nNonce = 1657;
        const auto siblingHash = sibling.GetHash();
        newParent = siblingHash;
        CBlockIndex siblingIndex;
        Index(siblingIndex, sibling, siblingHash, 2, &firstIndex);
        auto third = BodyCandidate(f.params, siblingIndex, {}, 0);
        third.nBits = GetNextWorkRequired(&siblingIndex, &third, f.params);
        third.nNonce = 1265;
        const auto thirdHash = third.GetHash();
        newTip = thirdHash;
        CBlockIndex thirdIndex;
        Index(thirdIndex, third, thirdHash, 3, &siblingIndex);
        expectedWork = GetBlockProof(f.index) + GetBlockProof(firstIndex) +
                       GetBlockProof(siblingIndex) + GetBlockProof(thirdIndex);
        CEvoDB db(evoPath, 1 << 20, false, true);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, true);
        CCoinsViewCache coins(&diskCoins);
        coins.SetBestBlock(f.hash);
        BOOST_REQUIRE(coins.Flush());
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            BOOST_REQUIRE(X::Initialize(db, fund, f.block, f.index, coins, state));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        const std::vector<X::BranchBlock> original{{&first, &firstIndex, nullptr},
                                                    {&second, &secondIndex, nullptr}};
        const std::vector<X::BranchBlock> active{{&second, &secondIndex, nullptr}};
        const std::vector<X::BranchBlock> candidate{{&sibling, &siblingIndex, nullptr},
                                                     {&third, &thirdIndex, nullptr}};
        auto commitBranch = [&](const CBlockIndex& fork,
                                const std::vector<X::BranchBlock>& from,
                                const std::vector<X::BranchBlock>& to) {
            auto txn = db.BeginTransaction();
            X::PreparedBranch result;
            CValidationState state;
            BOOST_REQUIRE_MESSAGE(X::PrepareBetterBranch(db, fund, fork, from, to,
                coins, now, result, state), state.GetRejectReason());
            BOOST_REQUIRE(result.switched);
            BOOST_REQUIRE(result.coins);
            BOOST_REQUIRE(result.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
            BOOST_REQUIRE(db.CommitRootTransaction());
        };
        commitBranch(f.index, {}, original);
        D::StoredState stored;
        BOOST_REQUIRE(D::ReadTip(db, secondIndex, coins, true, stored));
        oldDigest = stored.digest;
        // A rolled back branch must not leave block records behind.
        {
            auto txn = db.BeginTransaction();
            X::PreparedBranch result;
            CValidationState state;
            BOOST_REQUIRE(X::PrepareBetterBranch(db, fund, firstIndex, active,
                candidate, coins, now, result, state));
            BOOST_REQUIRE(result.switched);
            BOOST_CHECK(db.Exists(X::BlockKey(siblingHash)));
            BOOST_CHECK(db.Exists(X::BlockKey(thirdHash)));
            txn->Rollback();
        }
        BOOST_CHECK(!db.Exists(X::BlockKey(siblingHash)));
        BOOST_CHECK(!db.Exists(X::BlockKey(thirdHash)));
        commitBranch(firstIndex, active, candidate);
        BOOST_REQUIRE(D::ReadTip(db, thirdIndex, coins, true, stored));
        newDigest = stored.digest;
    }

    // Rebuild both paths solely from the reopened databases and pinned
    // genesis, without any caller-supplied block, height or index objects.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(coinPath, 1 << 20, false, false);
        CCoinsViewCache coins(&diskCoins);
        X::StoredHistory active, historical;
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::LoadActiveHistory(db, fund, coins, now, 4,
            active, state), state.GetRejectReason());
        BOOST_REQUIRE_EQUAL(active.size(), 4U);
        BOOST_CHECK(active[1]->hash == common);
        BOOST_CHECK(active[2]->hash == newParent);
        BOOST_CHECK(active[3]->hash == newTip);
        BOOST_CHECK(active.back()->index.nChainWork == expectedWork);
        for (size_t i = 0; i < active.size(); ++i) {
            BOOST_CHECK_EQUAL(active[i]->index.nHeight, static_cast<int>(i));
            BOOST_CHECK_EQUAL(active[i]->index.nChainTx, i + 1);
            BOOST_CHECK(active[i]->index.phashBlock == &active[i]->hash);
            BOOST_CHECK(active[i]->index.GetAncestor(0) == &active[0]->index);
            if (i) {
                BOOST_CHECK(active[i]->index.pprev == &active[i - 1]->index);
                BOOST_CHECK(active[i]->undo.blockHash == active[i]->hash);
            }
        }
        D::StoredState stored;
        BOOST_REQUIRE(D::ReadTip(db, active.back()->index, coins, true, stored));
        BOOST_CHECK(stored.digest == newDigest);
        CValidationState historicalState;
        BOOST_REQUIRE(X::LoadStoredHistory(db, fund, oldTip, now, 4,
            historical, historicalState));
        BOOST_REQUIRE_EQUAL(historical.size(), 3U);
        BOOST_CHECK(historical.back()->hash == oldTip);
        BOOST_CHECK(historical[1]->hash == common);
        BOOST_CHECK(historical.back()->index.nChainWork < expectedWork);
        BOOST_REQUIRE(D::ReadState(db, historical.back()->index, stored));
        BOOST_CHECK(stored.digest == oldDigest);
        BOOST_CHECK(!coins.HaveCoin(COutPoint(historical.back()->block.vtx[0]->GetHash(), 0)));
        BOOST_CHECK(coins.HaveCoin(COutPoint(active.back()->block.vtx[0]->GetHash(), 0)));

        auto reject = [&](size_t limit, const CCoinsView& view) {
            X::StoredHistory failed;
            CValidationState invalid;
            BOOST_CHECK(!X::LoadActiveHistory(db, fund, view, now, limit, failed, invalid));
            BOOST_CHECK(failed.empty());
        };
        reject(3, coins);
        CCoinsViewCache wrongTip(static_cast<CCoinsView*>(&coins));
        wrongTip.SetBestBlock(oldTip);
        reject(4, wrongTip);
        D::DiskEnvelope record, other;
        BOOST_REQUIRE(db.Read(X::BlockKey(newParent), record));
        BOOST_REQUIRE(db.Read(X::BlockKey(common), other));
        for (int mode = 0; mode < 5; ++mode) {
            auto txn = db.BeginTransaction();
            if (mode == 0) db.Erase(X::BlockKey(newParent));
            else if (mode == 1) db.Write(X::BlockKey(newParent), other);
            else if (mode == 2) {
                auto bad = record;
                bad.payload.back() ^= 1;
                db.Write(X::BlockKey(newParent), bad);
            } else if (mode == 3) {
                D::DiskEnvelope bad;
                // Valid checksum and encoding but wrong stored height.
                BOOST_REQUIRE(X::EncodeBlockRecord(active[2]->block, 7, bad));
                db.Write(X::BlockKey(newParent), bad);
            } else {
                auto bad = record;
                bad.payload.push_back(0);
                bad.digest = ::Hash(bad.payload.begin(), bad.payload.end());
                db.Write(X::BlockKey(newParent), bad);
            }
            reject(4, coins);
            txn->Rollback();
        }
        {
            auto txn = db.BeginTransaction();
            db.Erase(X::UndoKey(newParent));
            reject(4, coins);
            txn->Rollback();
        }
        {
            auto txn = db.BeginTransaction();
            db.Erase(D::StateKey(newParent));
            reject(4, coins);
            txn->Rollback();
        }

        // A reconstructed block and its local undo can be used directly
        // for a checked disconnect. Abandon it, leaving disk state intact.
        {
            auto txn = db.BeginTransaction();
            std::unique_ptr<CCoinsViewCache> restored;
            CValidationState disconnect;
            BOOST_REQUIRE(X::Disconnect(db, fund, active.back()->block,
                active.back()->index, coins, active.back()->undo, false,
                restored, disconnect));
            BOOST_REQUIRE(restored);
            BOOST_CHECK(restored->GetBestBlock() == newParent);
            BOOST_REQUIRE(D::ReadTip(db, active[2]->index, *restored, true, stored));
            txn->Rollback();
        }
        BOOST_REQUIRE(D::ReadTip(db, active.back()->index, coins, true, stored));
        BOOST_CHECK(stored.digest == newDigest);
        BOOST_CHECK(coins.GetBestBlock() == newTip);
    }
    std::cout << "AUSTRABYTE_PERSISTENT_BLOCK_HISTORY=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(committed_replay_recovers_coin_database)
{
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-replay-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    // Reproduce the inherited coin DB's interrupted batch marker, in a
    // disposable fixture only. This does not kill the test process.
    struct InterruptedCoins : CCoinsViewDB {
        using CCoinsViewDB::CCoinsViewDB;
        bool MarkInterrupted(const uint256& next, const uint256& previous) {
            CDBBatch batch(db);
            batch.Erase('B');
            batch.Write('H', std::vector<uint256>{next, previous});
            return db.WriteBatch(batch, true);
        }
    };
    const auto evoPath = temp.path / "evodb";
    const auto originalPath = temp.path / "chainstate";
    const auto aheadRecoveryPath = temp.path / "recovered-ahead";
    const auto behindRecoveryPath = temp.path / "recovered-behind";
    const auto finalRecoveryPath = temp.path / "recovered-same-tip";
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto firstHash = first.GetHash();
    CBlockIndex firstIndex;
    Index(firstIndex, first, firstHash, 1, &f.index);
    auto second = BodyCandidate(f.params, firstIndex, {}, 0);
    second.nBits = GetNextWorkRequired(&firstIndex, &second, f.params);
    second.nNonce = 802;
    const auto secondHash = second.GetHash();
    CBlockIndex secondIndex;
    Index(secondIndex, second, secondHash, 2, &firstIndex);
    const int64_t now = second.GetBlockTime();
    const COutPoint firstReward(first.vtx[0]->GetHash(), 0);
    const COutPoint firstFund(first.vtx[0]->GetHash(), 2);
    const COutPoint secondReward(second.vtx[0]->GetHash(), 0);
    const COutPoint secondFund(second.vtx[0]->GetHash(), 2);
    const COutPoint firstBurn(first.vtx[0]->GetHash(), 1);
    const COutPoint secondBurn(second.vtx[0]->GetHash(), 1);
    const COutPoint fabricated(uint256S("bad123"), 0);
    D::StoredState stored;
    uint256 firstDigest, secondDigest;

    auto prepare = [&](CEvoDB& db, const CCoinsViewDB& diskCoins,
                       X::PreparedRecovery& recovered, bool replacement) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::PrepareRecovery(db, f.fund, diskCoins,
            now, 3, recovered, state), state.GetRejectReason());
        BOOST_REQUIRE(recovered.coins);
        BOOST_CHECK_EQUAL(recovered.needsReplacement, replacement);
        BOOST_CHECK(recovered.coins->GetHeadBlocks().empty());
        BOOST_CHECK(!recovered.coins->HaveCoin(firstBurn));
        BOOST_CHECK(!recovered.coins->HaveCoin(secondBurn));
        BOOST_CHECK(!recovered.coins->HaveCoin(fabricated));
        BOOST_REQUIRE(recovered.coins->HaveCoin(firstReward));
        BOOST_REQUIRE(recovered.coins->HaveCoin(firstFund));
        Coin reward;
        BOOST_REQUIRE(recovered.coins->GetCoin(firstReward, reward));
        BOOST_CHECK_EQUAL(reward.out.nValue, 2700 * A::COIN);
        BOOST_CHECK_EQUAL(reward.nHeight, 1U);
        BOOST_CHECK(reward.IsCoinBase());
    };
    auto writeFresh = [&](const X::PreparedRecovery& recovered, const fs::path& path) {
        CCoinsViewDB fresh(path, 1 << 20, false, false);
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::WriteRecoveryToFreshCoins(recovered, fresh, state),
                              state.GetRejectReason());
        BOOST_CHECK(X::SameCoinDatabase(*recovered.coins, fresh));
        CValidationState again;
        BOOST_CHECK(!X::WriteRecoveryToFreshCoins(recovered, fresh, again));
        BOOST_CHECK(X::SameCoinDatabase(*recovered.coins, fresh));
    };

    // UTXOs ahead of the committed state: flush block two's coins, but roll
    // back its block/undo/reward records. Also simulate a partial batch.
    {
        CEvoDB db(evoPath, 1 << 20, false, true);
        InterruptedCoins diskCoins(originalPath, 1 << 20, false, true);
        CCoinsViewCache coins(&diskCoins);
        coins.SetBestBlock(f.hash);
        BOOST_REQUIRE(coins.Flush());
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            BOOST_REQUIRE(X::Initialize(db, f.fund, f.block, f.index, coins, state));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        {
            auto txn = db.BeginTransaction();
            X::ConnectedCandidate connected;
            CValidationState state;
            BOOST_REQUIRE(X::Connect(db, f.fund, first, firstIndex, coins,
                now, false, connected, state));
            firstDigest = connected.state.digest;
            BOOST_REQUIRE(connected.body.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        {
            auto txn = db.BeginTransaction();
            X::ConnectedCandidate connected;
            CValidationState state;
            BOOST_REQUIRE(X::Connect(db, f.fund, second, secondIndex, coins,
                now, false, connected, state));
            secondDigest = connected.state.digest;
            BOOST_REQUIRE(connected.body.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Rollback();
        }
        BOOST_CHECK(diskCoins.GetBestBlock() == secondHash);
        BOOST_CHECK(!db.Exists(X::BlockKey(secondHash)));
        X::PreparedRecovery ahead;
        prepare(db, diskCoins, ahead, true);
        BOOST_CHECK(ahead.coins->GetBestBlock() == firstHash);
        BOOST_CHECK(!ahead.coins->HaveCoin(secondReward));
        BOOST_CHECK(diskCoins.HaveCoin(secondReward));
        BOOST_REQUIRE(diskCoins.MarkInterrupted(secondHash, firstHash));
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB original(originalPath, 1 << 20, false, false);
        BOOST_CHECK(original.GetBestBlock().IsNull());
        BOOST_REQUIRE_EQUAL(original.GetHeadBlocks().size(), 2U);
        X::StoredHistory active;
        CValidationState invalid;
        BOOST_CHECK(!X::LoadActiveHistory(db, f.fund, original, now, 3, active, invalid));
        X::PreparedRecovery recovered;
        prepare(db, original, recovered, true);
        BOOST_REQUIRE_EQUAL(recovered.history.size(), 2U);
        BOOST_CHECK(recovered.coins->GetBestBlock() == firstHash);
        BOOST_CHECK(!recovered.coins->HaveCoin(secondReward));
        BOOST_CHECK(!recovered.coins->HaveCoin(secondFund));
        BOOST_REQUIRE(D::ReadTip(db, recovered.history.back()->index, *recovered.coins, true, stored));
        BOOST_CHECK(stored.digest == firstDigest);
        BOOST_CHECK(original.HaveCoin(secondReward));
        BOOST_CHECK(original.GetBestBlock().IsNull());
        BOOST_CHECK(!db.Exists(X::BlockKey(secondHash)));
        writeFresh(recovered, aheadRecoveryPath);
    }

    // Opposite interruption: commit the second block's complete state but
    // deliberately do not flush its coin overlay. Reopen and recover it.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(aheadRecoveryPath, 1 << 20, false, false);
        X::PreparedRecovery clean;
        prepare(db, diskCoins, clean, false);
        BOOST_CHECK(diskCoins.GetBestBlock() == firstHash);
        CCoinsViewCache coins(&diskCoins);
        {
            auto txn = db.BeginTransaction();
            X::ConnectedCandidate connected;
            CValidationState state;
            BOOST_REQUIRE(X::Connect(db, f.fund, second, secondIndex, coins,
                now, false, connected, state));
            BOOST_CHECK(connected.state.digest == secondDigest);
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        BOOST_CHECK(diskCoins.GetBestBlock() == firstHash);
        BOOST_CHECK(!diskCoins.HaveCoin(secondReward));
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(aheadRecoveryPath, 1 << 20, false, false);
        X::PreparedRecovery recovered;
        prepare(db, diskCoins, recovered, true);
        BOOST_REQUIRE_EQUAL(recovered.history.size(), 3U);
        BOOST_CHECK(recovered.coins->GetBestBlock() == secondHash);
        BOOST_CHECK(recovered.coins->HaveCoin(secondReward));
        BOOST_CHECK(recovered.coins->HaveCoin(secondFund));
        BOOST_REQUIRE(D::ReadTip(db, recovered.history.back()->index, *recovered.coins, true, stored));
        BOOST_CHECK(stored.digest == secondDigest);
        BOOST_CHECK(diskCoins.GetBestBlock() == firstHash);
        BOOST_CHECK(!diskCoins.HaveCoin(secondReward));
        writeFresh(recovered, behindRecoveryPath);
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB diskCoins(behindRecoveryPath, 1 << 20, false, false);
        X::PreparedRecovery clean;
        prepare(db, diskCoins, clean, false);
        // Same tip, but one missing coin, one extra coin and a changed
        // amount: a marker-only check would incorrectly accept this DB.
        CCoinsViewCache coins(&diskCoins);
        // Flush uses the cache's hashBlock directly, and does not lazily
        // load it from the backing DB. Keep the verified tip unchanged
        // while deliberately corrupting only the test fixture's coin set.
        BOOST_REQUIRE(diskCoins.GetBestBlock() == secondHash);
        coins.SetBestBlock(diskCoins.GetBestBlock());
        BOOST_REQUIRE(coins.GetBestBlock() == secondHash);
        BOOST_REQUIRE(coins.SpendCoin(firstReward));
        BOOST_REQUIRE(coins.SpendCoin(secondFund));
        coins.AddCoin(secondFund, Coin(CTxOut(149 * A::COIN,
            second.vtx[0]->vout[2].scriptPubKey), 2, true), false);
        coins.AddCoin(fabricated, Coin(CTxOut(17, CScript() << OP_TRUE), 1, false), false);
        BOOST_REQUIRE(coins.Flush());
        BOOST_CHECK(diskCoins.GetBestBlock() == secondHash);
        BOOST_CHECK(diskCoins.GetHeadBlocks().empty());
        BOOST_CHECK(!diskCoins.HaveCoin(firstReward));
        BOOST_CHECK(diskCoins.HaveCoin(fabricated));
        Coin damagedFund;
        BOOST_REQUIRE(diskCoins.GetCoin(secondFund, damagedFund));
        BOOST_CHECK_EQUAL(damagedFund.out.nValue, 149 * A::COIN);
        X::PreparedRecovery recovered;
        prepare(db, diskCoins, recovered, true);
        BOOST_CHECK(!diskCoins.HaveCoin(firstReward));
        BOOST_CHECK(diskCoins.HaveCoin(fabricated));
        Coin restoredFund;
        BOOST_REQUIRE(recovered.coins->GetCoin(secondFund, restoredFund));
        BOOST_CHECK_EQUAL(restoredFund.out.nValue, 150 * A::COIN);
        writeFresh(recovered, finalRecoveryPath);
        // Fail closed if authoritative history is missing or the replay
        // budget is insufficient; don't return a partially recovered view.
        auto reject = [&](size_t limit) {
            X::PreparedRecovery failed;
            CValidationState state;
            BOOST_CHECK(!X::PrepareRecovery(db, f.fund, diskCoins, now,
                limit, failed, state));
            BOOST_CHECK(!failed.coins);
            BOOST_CHECK(failed.history.empty());
        };
        reject(2);
        {
            auto txn = db.BeginTransaction();
            db.Erase(X::BlockKey(secondHash));
            reject(3);
            txn->Rollback();
        }
        {
            auto txn = db.BeginTransaction();
            db.Erase(X::UndoKey(firstHash));
            reject(3);
            txn->Rollback();
        }
        BOOST_CHECK(diskCoins.HaveCoin(fabricated));
        BOOST_CHECK(!diskCoins.HaveCoin(firstReward));
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        CCoinsViewDB finalCoins(finalRecoveryPath, 1 << 20, false, false);
        X::PreparedRecovery clean;
        prepare(db, finalCoins, clean, false);
        BOOST_CHECK(finalCoins.GetBestBlock() == secondHash);
        BOOST_CHECK(finalCoins.HaveCoin(secondReward));
        BOOST_REQUIRE(D::ReadTip(db, clean.history.back()->index, finalCoins, true, stored));
        BOOST_CHECK(stored.digest == secondDigest);
    }
    std::cout << "AUSTRABYTE_COMMITTED_REPLAY_RECOVERY=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(startup_selects_verified_coin_generation)
{
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-startup-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    const auto evoPath = temp.path / "evodb";
    const auto initial = X::CoinGenerationPath(temp.path, 0);
    const auto abandoned = X::CoinGenerationPath(temp.path, 1);
    const auto replacement = X::CoinGenerationPath(temp.path, 2);
    const auto missing = X::CoinGenerationPath(temp.path, 3);
    GenesisFixture f;
    f.Initialize();
    auto first = f.FirstCandidate();
    first.nNonce = 1094;
    const auto hash = first.GetHash();
    CBlockIndex child;
    Index(child, first, hash, 1, &f.index);
    const auto now = first.GetBlockTime();
    const COutPoint reward(first.vtx[0]->GetHash(), 0);
    const COutPoint fake(uint256S("f00d"), 0);

    auto open = [&](CEvoDB& db, size_t budget, X::OpenedChainstate& opened) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(X::OpenRecoveredChainstate(db, temp.path, f.fund,
            now, budget, opened, state), state.GetRejectReason());
        BOOST_REQUIRE(opened.coins);
        BOOST_REQUIRE_EQUAL(opened.history.size(), 2U);
        BOOST_CHECK(opened.coins->GetBestBlock() == hash);
        Coin coin;
        BOOST_REQUIRE(opened.coins->GetCoin(reward, coin));
        BOOST_CHECK_EQUAL(coin.out.nValue, 2700 * A::COIN);
        BOOST_CHECK(!opened.coins->HaveCoin(fake));
    };

    // Provision initial isolated stores. Start with a valid committed block
    // and no generation marker (the initial generation is zero).
    {
        CEvoDB db(evoPath, 1 << 20, false, true);
        CCoinsViewDB disk(initial, 1 << 20, false, false);
        CCoinsViewCache coins(&disk);
        coins.SetBestBlock(f.hash);
        BOOST_REQUIRE(coins.Flush());
        {
            auto txn = db.BeginTransaction();
            CValidationState state;
            BOOST_REQUIRE(X::Initialize(db, f.fund, f.block, f.index, coins, state));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        {
            auto txn = db.BeginTransaction();
            X::ConnectedCandidate connected;
            CValidationState state;
            BOOST_REQUIRE(X::Connect(db, f.fund, first, child, coins, now,
                false, connected, state));
            BOOST_REQUIRE(connected.body.coins->Flush());
            BOOST_REQUIRE(coins.Flush());
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        X::OpenedChainstate opened;
        open(db, 2, opened);
        BOOST_CHECK_EQUAL(opened.generation, 0U);
        BOOST_CHECK(!opened.recovered);
        BOOST_CHECK(!db.Exists(X::ActiveCoinGenerationKey()));
        BOOST_CHECK(!fs::exists(abandoned));
        // An incomplete operation from a prior session must not publish.
        auto txn = db.BeginTransaction();
        db.Erase(X::BlockKey(hash));
        X::OpenedChainstate failed;
        CValidationState state;
        BOOST_CHECK(!X::OpenRecoveredChainstate(db, temp.path, f.fund, now, 2, failed, state));
        BOOST_CHECK(!failed.coins);
        txn->Rollback();
        // Simulate same-tip coin corruption, then close the store.
        CCoinsViewCache coins(opened.coins.get());
        coins.SetBestBlock(hash);
        BOOST_REQUIRE(coins.SpendCoin(reward));
        coins.AddCoin(fake, Coin(CTxOut(17, CScript() << OP_TRUE), 1, false), false);
        BOOST_REQUIRE(coins.Flush());
    }
    // Simulate a crashed recovery attempt that left an unpublished directory.
    BOOST_REQUIRE(fs::create_directory(abandoned));
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        X::OpenedChainstate failed;
        CValidationState tooSmall;
        BOOST_CHECK(!X::OpenRecoveredChainstate(db, temp.path, f.fund, now, 1,
            failed, tooSmall));
        BOOST_CHECK(!failed.coins);
        BOOST_CHECK(!fs::exists(replacement));
        uint64_t selected;
        BOOST_REQUIRE(X::ReadActiveCoinGeneration(db, selected));
        BOOST_CHECK_EQUAL(selected, 0U);

        X::OpenedChainstate opened;
        open(db, 2, opened);
        BOOST_CHECK(opened.recovered);
        BOOST_CHECK_EQUAL(opened.generation, 2U);
        BOOST_REQUIRE(X::ReadActiveCoinGeneration(db, selected));
        BOOST_CHECK_EQUAL(selected, 2U);
        BOOST_CHECK(fs::is_directory(abandoned));
        BOOST_CHECK(fs::is_directory(initial));
        BOOST_CHECK(fs::is_directory(replacement));
        CCoinsViewDB old(initial, 1 << 20, false, false);
        BOOST_CHECK(old.HaveCoin(fake));
        BOOST_CHECK(!old.HaveCoin(reward));
    }
    // A clean restart uses the recorded generation, not the old or the
    // abandoned directory. No extra generation should be allocated.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        X::OpenedChainstate opened;
        open(db, 2, opened);
        BOOST_CHECK(!opened.recovered);
        BOOST_CHECK_EQUAL(opened.generation, 2U);
        BOOST_CHECK(!fs::exists(missing));
    }
    // Model a marker surviving while its selected directory did not. A
    // fresh verified generation is selected without touching older ones.
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        BOOST_REQUIRE(db.GetRawDB().Write(X::ActiveCoinGenerationKey(), uint64_t{3}, true));
        X::OpenedChainstate opened;
        open(db, 2, opened);
        BOOST_CHECK(opened.recovered);
        BOOST_CHECK_EQUAL(opened.generation, 4U);
        BOOST_CHECK(!fs::exists(missing));
        BOOST_CHECK(fs::is_directory(replacement));
        uint64_t selected;
        BOOST_REQUIRE(X::ReadActiveCoinGeneration(db, selected));
        BOOST_CHECK_EQUAL(selected, 4U);
    }
    {
        CEvoDB db(evoPath, 1 << 20, false, false);
        X::OpenedChainstate opened;
        open(db, 2, opened);
        BOOST_CHECK(!opened.recovered);
        BOOST_CHECK_EQUAL(opened.generation, 4U);
        BOOST_CHECK(!fs::exists(X::CoinGenerationPath(temp.path, 5)));
    }
    std::cout << "AUSTRABYTE_STARTUP_RECOVERY_GENERATION=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_mempool_admission_and_revalidation)
{
    // Synthetic body-only UTXOs test ordinary spending without mining
    // 50 blocks in CI. No fixture becomes an accepted network state.
    BodyFixture f;
    X::DevelopmentMempool pool;
    std::set<uint256> confirmed;
    CValidationState init;
    BOOST_REQUIRE(pool.Revalidate(f.params, f.parent, f.coins, confirmed, init));
    CKey key;
    key.MakeNewKey(true);
    const CScript lock = GetScriptForRawPubKey(key.GetPubKey());
    const COutPoint original(uint256S("ab01"), 0), immature(uint256S("ab02"), 0),
        regular(uint256S("ab03"), 0), missing(uint256S("ab04"), 0);
    f.coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
    f.coins.AddCoin(immature, Coin(CTxOut(100, CScript() << OP_TRUE), 2, true), false);
    f.coins.AddCoin(regular, Coin(CTxOut(100, CScript() << OP_TRUE), 50, false), false);
    auto first = Spend(original, 90);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(key.Sign(SignatureHash(lock, CTransaction(first), 0,
        SIGHASH_ALL, 100, SIGVERSION_BASE), sig));
    sig.push_back(SIGHASH_ALL);
    first.vin[0].scriptSig = CScript() << sig;
    const auto firstId = first.GetHash();
    const COutPoint intermediate(firstId, 0);
    auto child = Spend(intermediate, 83);
    const auto childId = child.GetHash();
    const COutPoint childOutput(childId, 0);

    auto admit = [&](const CMutableTransaction& tx) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(pool.Admit(f.params, f.parent, f.coins, confirmed,
            MakeTransactionRef(tx), state), state.GetRejectReason());
    };
    auto reject = [&](const CMutableTransaction& tx, const std::string& reason) {
        const auto count = pool.Entries().size();
        const auto bytes = pool.Bytes();
        const auto fees = pool.Fees();
        CValidationState state;
        BOOST_CHECK(!pool.Admit(f.params, f.parent, f.coins, confirmed,
            MakeTransactionRef(tx), state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), reason);
        BOOST_CHECK_EQUAL(pool.Entries().size(), count);
        BOOST_CHECK_EQUAL(pool.Bytes(), bytes);
        BOOST_CHECK_EQUAL(pool.Fees(), fees);
        BOOST_CHECK(f.coins.GetBestBlock() == f.parentHash);
    };
    auto invalidSig = first;
    invalidSig.vin[0].scriptSig = CScript();
    reject(invalidSig, "bad-abyte-input-script");
    reject(Spend(immature, 99), "bad-txns-premature-spend-of-coinbase");
    reject(Spend(missing, 1), "bad-txns-inputs-missingorspent");
    reject(Spend(regular, 101), "bad-txns-in-belowout");
    auto locked = Spend(regular, 99);
    locked.vin[0].nSequence = 2;
    reject(locked, "bad-abyte-relative-lock");
    locked.nLockTime = 51;
    reject(locked, "bad-abyte-transaction-size-or-finality");
    reject(Spend(regular, 99, CScript() << OP_YERB_ASSET << OP_TRUE),
           "bad-abyte-asset-or-output-script");
    auto special = Spend(regular, 99);
    special.nVersion = 3;
    special.nType = TRANSACTION_PROVIDER_REGISTER;
    special.vExtraPayload = {1};
    reject(special, "bad-abyte-mempool-transaction-type");
    const auto coinbase = BodyCandidate(f.params, f.parent, {}, 0);
    reject(CMutableTransaction(*coinbase.vtx[0]), "bad-abyte-mempool-transaction-type");
    reject(child, "bad-txns-inputs-missingorspent");
    admit(first);
    reject(first, "bad-abyte-mempool-duplicate");
    auto conflict = first;
    conflict.vout[0].nValue = 89;
    reject(conflict, "bad-txns-inputs-missingorspent");
    auto lockedChild = child;
    lockedChild.vin[0].nSequence = 1;
    reject(lockedChild, "bad-abyte-relative-lock");
    admit(child);
    BOOST_REQUIRE_EQUAL(pool.Entries().size(), 2U);
    BOOST_CHECK(pool.Entries()[0].tx->GetHash() == firstId);
    BOOST_CHECK(pool.Entries()[1].tx->GetHash() == childId);
    BOOST_CHECK_EQUAL(pool.Fees(), 17);
    BOOST_CHECK_EQUAL(pool.Bytes(), ::GetSerializeSize(CTransaction(first), SER_NETWORK, PROTOCOL_VERSION) +
                                   ::GetSerializeSize(CTransaction(child), SER_NETWORK, PROTOCOL_VERSION));
    BOOST_CHECK(f.coins.HaveCoin(original));
    BOOST_CHECK(!f.coins.HaveCoin(intermediate));
    BOOST_CHECK(!f.coins.HaveCoin(childOutput));

    // The block body connector independently agrees on these two
    // transactions and fees.
    X::PreparedBody together;
    BOOST_REQUIRE(f.Prepare({first, child}, together, 17));
    BOOST_CHECK_EQUAL(together.fees, pool.Fees());
    BOOST_CHECK(together.coins->HaveCoin(childOutput));

    // Confirm only the first transaction. The child is still valid
    // against its now-confirmed input, and must remain in the pool.
    const auto mined = BodyCandidate(f.params, f.parent, {first}, 10);
    const auto minedHash = mined.GetHash();
    CBlockIndex minedIndex;
    Index(minedIndex, mined, minedHash, 51, &f.parent);
    X::PreparedBody minedBody;
    CValidationState validBlock;
    BOOST_REQUIRE(f.Prepare(mined, minedBody, validBlock));
    confirmed.insert(firstId);
    CValidationState stale;
    BOOST_CHECK(!pool.Admit(f.params, minedIndex, *minedBody.coins,
        confirmed, MakeTransactionRef(child), stale));
    CValidationState afterMine;
    BOOST_REQUIRE(pool.Revalidate(f.params, minedIndex, *minedBody.coins, confirmed, afterMine));
    BOOST_REQUIRE_EQUAL(pool.Entries().size(), 1U);
    BOOST_CHECK(pool.Entries()[0].tx->GetHash() == childId);
    BOOST_CHECK_EQUAL(pool.Fees(), 7);
    BOOST_CHECK(minedBody.coins->HaveCoin(intermediate));
    BOOST_CHECK(!minedBody.coins->HaveCoin(childOutput));

    // Model a conflicting active branch: the original input is spent
    // by another transaction and the pending child no longer has input.
    CCoinsViewCache alternate(static_cast<CCoinsView*>(&f.coins));
    BOOST_REQUIRE(alternate.SpendCoin(original));
    const uint256 alternateHash = uint256S("abcd");
    alternate.SetBestBlock(alternateHash);
    CBlockIndex alternateIndex = minedIndex;
    alternateIndex.phashBlock = &alternateHash;
    confirmed.clear();
    CValidationState reorg;
    BOOST_REQUIRE(pool.Revalidate(f.params, alternateIndex, alternate, confirmed, reorg));
    BOOST_CHECK(pool.Entries().empty());
    BOOST_CHECK_EQUAL(pool.Bytes(), 0U);
    BOOST_CHECK_EQUAL(pool.Fees(), 0);
    BOOST_CHECK(f.coins.HaveCoin(original));
    BOOST_CHECK(!alternate.HaveCoin(intermediate));

    // Revalidation also evicts a parent and its dependent child when a
    // previously mature coinbase becomes immature on a shorter branch.
    CValidationState back;
    BOOST_REQUIRE(pool.Revalidate(f.params, f.parent, f.coins, confirmed, back));
    admit(first);
    admit(child);
    BodyFixture shorter(49);
    shorter.coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
    CValidationState shorterState;
    BOOST_REQUIRE(pool.Revalidate(shorter.params, shorter.parent, shorter.coins,
        confirmed, shorterState));
    BOOST_CHECK(pool.Entries().empty());
    BOOST_CHECK(shorter.coins.HaveCoin(original));

    // Bounded admission policy and fee accounting, independent of mining.
    BodyFixture capacity;
    X::DevelopmentMempool capped;
    CValidationState capInit;
    BOOST_REQUIRE(capped.Revalidate(capacity.params, capacity.parent,
        capacity.coins, {}, capInit));
    for (size_t i = 0; i <= X::DEVELOPMENT_MEMPOOL_MAX_TXS; ++i) {
        const COutPoint out(uint256S("ac01"), i);
        capacity.coins.AddCoin(out, Coin(CTxOut(10, CScript() << OP_TRUE), 1, false), false);
        CValidationState state;
        const bool accepted = capped.Admit(capacity.params, capacity.parent, capacity.coins,
            {}, MakeTransactionRef(Spend(out, 9)), state);
        BOOST_CHECK_EQUAL(accepted, i < X::DEVELOPMENT_MEMPOOL_MAX_TXS);
        BOOST_CHECK(capacity.coins.HaveCoin(out));
    }
    BOOST_CHECK_EQUAL(capped.Entries().size(), X::DEVELOPMENT_MEMPOOL_MAX_TXS);
    BOOST_CHECK_EQUAL(capped.Fees(), X::DEVELOPMENT_MEMPOOL_MAX_TXS);
    CValidationState wrongTip;
    BOOST_CHECK(!capped.Revalidate(capacity.params, capacity.parent, alternate, {}, wrongTip));
    BOOST_CHECK_EQUAL(capped.Entries().size(), X::DEVELOPMENT_MEMPOOL_MAX_TXS);
    std::cout << "AUSTRABYTE_MEMPOOL_ADMISSION_REVALIDATION=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_mempool_relay_import)
{
    // Independent synthetic confirmed views: positive signed relay
    // tests without bypassing maturity or PoW in a running node.
    BodyFixture a, b, c;
    CKey key;
    key.MakeNewKey(true);
    const CScript lock = GetScriptForRawPubKey(key.GetPubKey());
    const COutPoint original(uint256S("fa01"), 0), ordinary(uint256S("fa02"), 0);
    for (auto* fixture : {&a, &b, &c}) {
        fixture->coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
        fixture->coins.AddCoin(ordinary, Coin(CTxOut(50, CScript() << OP_TRUE), 20, false), false);
    }
    auto sign = [&](CAmount amount) {
        auto tx = Spend(original, amount);
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(key.Sign(SignatureHash(lock, CTransaction(tx), 0,
            SIGHASH_ALL, 100, SIGVERSION_BASE), sig));
        sig.push_back(SIGHASH_ALL);
        tx.vin[0].scriptSig = CScript() << sig;
        return tx;
    };
    const auto first = sign(90), conflict = sign(89);
    const auto child = Spend(COutPoint(first.GetHash(), 0), 83);
    const auto independent = Spend(ordinary, 48);
    X::DevelopmentMempool source, receiver, competing;
    std::set<uint256> confirmed;
    auto init = [&](X::DevelopmentMempool& pool, BodyFixture& f) {
        CValidationState state;
        BOOST_REQUIRE(pool.Revalidate(f.params, f.parent, f.coins, confirmed, state));
    };
    auto admit = [&](X::DevelopmentMempool& pool, BodyFixture& f, const CMutableTransaction& tx) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(pool.Admit(f.params, f.parent, f.coins, confirmed,
            MakeTransactionRef(tx), state), state.GetRejectReason());
    };
    auto import = [&](X::DevelopmentMempool& pool, BodyFixture& f,
                      const std::vector<std::string>& packet, size_t accepted,
                      size_t known, size_t rejected) {
        const auto decoded = X::DecodeRelayTransactions(packet);
        X::RelayImport counts;
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(pool.Import(f.params, f.parent, f.coins, confirmed,
            decoded, counts, state), state.GetRejectReason());
        BOOST_CHECK_EQUAL(counts.accepted, accepted);
        BOOST_CHECK_EQUAL(counts.known, known);
        BOOST_CHECK_EQUAL(counts.rejected, rejected);
        BOOST_CHECK(f.coins.HaveCoin(original));
        BOOST_CHECK(f.coins.HaveCoin(ordinary));
        BOOST_CHECK(!f.coins.HaveCoin(COutPoint(first.GetHash(), 0)));
    };
    init(source, a);
    init(receiver, b);
    init(competing, c);
    admit(source, a, first);
    admit(source, a, child);
    admit(source, a, independent);
    const auto exported = source.ExportTransactions();
    BOOST_REQUIRE_EQUAL(exported.size(), 3U);
    import(receiver, b, exported, 3, 0, 0);
    BOOST_CHECK(receiver.ExportTransactions() == exported);
    BOOST_CHECK_EQUAL(receiver.Fees(), 19);
    BOOST_CHECK_EQUAL(receiver.Bytes(), source.Bytes());
    import(receiver, b, exported, 0, 3, 0);

    // Malformed batches fail before touching the pool. A valid but
    // conflicting transaction does not displace the first accepted spend.
    auto malformed = exported;
    malformed.back() += "00";
    BOOST_CHECK_THROW(X::DecodeRelayTransactions(malformed), std::exception);
    malformed = exported;
    malformed.push_back(exported.front());
    BOOST_CHECK_THROW(X::DecodeRelayTransactions(malformed), std::exception);
    BOOST_CHECK_THROW(X::DecodeRelayTransactions(std::vector<std::string>(
        X::DEVELOPMENT_MEMPOOL_MAX_TXS + 1, exported.front())), std::exception);
    BOOST_CHECK_THROW(X::DecodeRelayTransactions({std::string(
        2 * X::DEVELOPMENT_MEMPOOL_MAX_TX_BYTES + 2, '0')}), std::exception);
    BOOST_CHECK(receiver.ExportTransactions() == exported);
    admit(competing, c, conflict);
    import(competing, c, exported, 1, 0, 2);
    BOOST_REQUIRE_EQUAL(competing.Entries().size(), 2U);
    BOOST_CHECK(competing.Entries()[0].tx->GetHash() == conflict.GetHash());
    BOOST_CHECK(competing.Entries()[1].tx->GetHash() == independent.GetHash());
    BOOST_CHECK_EQUAL(competing.Fees(), 13);

    // Child-first order rejects the orphan, but a subsequent ordered
    // snapshot can supply it once its parent is available.
    X::DevelopmentMempool ordered;
    init(ordered, b);
    import(ordered, b, {exported[1], exported[0]}, 1, 0, 1);
    import(ordered, b, exported, 2, 1, 0);
    BOOST_CHECK(ordered.ExportTransactions() == exported);
    // Even an already checked transaction cannot enter the same pool
    // twice via a malformed low-level batch.
    const auto parsed = X::DecodeRelayTransactions(exported);
    auto repeated = parsed;
    repeated.push_back(parsed.front());
    X::RelayImport counts;
    CValidationState invalid;
    BOOST_CHECK(!receiver.Import(b.params, b.parent, b.coins, confirmed,
        repeated, counts, invalid));
    BOOST_CHECK_EQUAL(counts.accepted, 0U);
    BOOST_CHECK(receiver.ExportTransactions() == exported);
    const auto mined = BodyCandidate(b.params, b.parent, {first, child}, 17);
    const auto minedHash = mined.GetHash();
    CBlockIndex minedIndex;
    Index(minedIndex, mined, minedHash, 51, &b.parent);
    X::PreparedBody prepared;
    CValidationState blockState;
    BOOST_REQUIRE(b.Prepare(mined, prepared, blockState));
    confirmed.insert(first.GetHash());
    confirmed.insert(child.GetHash());
    CValidationState stale;
    BOOST_CHECK(!receiver.Import(b.params, minedIndex, *prepared.coins, confirmed,
        parsed, counts, stale));
    CValidationState revalidated;
    BOOST_REQUIRE(receiver.Revalidate(b.params, minedIndex, *prepared.coins,
        confirmed, revalidated));
    CValidationState current;
    BOOST_REQUIRE(receiver.Import(b.params, minedIndex, *prepared.coins,
        confirmed, parsed, counts, current));
    BOOST_CHECK_EQUAL(counts.known, 3U);
    BOOST_CHECK_EQUAL(counts.accepted, 0U);
    BOOST_CHECK_EQUAL(counts.rejected, 0U);
    BOOST_REQUIRE_EQUAL(receiver.Entries().size(), 1U);
    BOOST_CHECK(receiver.Entries()[0].tx->GetHash() == independent.GetHash());
    BOOST_CHECK_EQUAL(receiver.Fees(), 2);
    BOOST_CHECK(source.ExportTransactions() == exported);
    std::cout << "AUSTRABYTE_MEMPOOL_RELAY_IMPORT=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_mempool_disk_restore)
{
    // Real disposable LevelDB stores; synthetic body-only funding and
    // fixture tip metadata never become an accepted daemon chain.
    struct TempDir {
        const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-pool-%%%%%%%%-%%%%%%%%")};
        TempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
        ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } temp;
    const auto path = temp.path / "evo";
    BodyFixture f;
    CKey key;
    key.MakeNewKey(true);
    const auto lock = GetScriptForRawPubKey(key.GetPubKey());
    const COutPoint original(uint256S("fd01"), 0), independentInput(uint256S("fd02"), 0);
    f.coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
    f.coins.AddCoin(independentInput, Coin(CTxOut(50, CScript() << OP_TRUE), 20, false), false);
    auto first = Spend(original, 90);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(key.Sign(SignatureHash(lock, CTransaction(first), 0,
        SIGHASH_ALL, 100, SIGVERSION_BASE), sig));
    sig.push_back(SIGHASH_ALL);
    first.vin[0].scriptSig = CScript() << sig;
    const auto child = Spend(COutPoint(first.GetHash(), 0), 83);
    const auto independent = Spend(independentInput, 48);
    std::set<uint256> confirmed;
    std::vector<std::string> snapshot;
    D::DiskEnvelope record;
    auto bind = [&](CEvoDB& db, const uint256& hash) {
        BOOST_REQUIRE(db.GetRawDB().Write(D::TipKey(), hash, true));
    };

    {
        CEvoDB db(path, 1 << 20, false, false);
        bind(db, f.parentHash);
        X::DevelopmentMempool pool;
        X::MempoolRestore restored;
        CValidationState missing;
        BOOST_REQUIRE(X::LoadMempool(db, f.params, f.parent, f.coins,
            confirmed, pool, restored, missing));
        BOOST_CHECK(!restored.found);
        BOOST_CHECK(pool.Entries().empty());
        for (const auto& tx : {first, child, independent}) {
            CValidationState state;
            BOOST_REQUIRE(pool.Admit(f.params, f.parent, f.coins, confirmed,
                MakeTransactionRef(tx), state));
        }
        snapshot = pool.ExportTransactions();
        BOOST_REQUIRE(X::SaveMempool(db, pool));
        BOOST_REQUIRE(db.GetRawDB().Read(X::MempoolKey(), record));
        X::SavedMempool decoded;
        BOOST_REQUIRE(X::DecodeMempoolRecord(record, decoded));
        BOOST_CHECK(decoded.tip == f.parentHash);
        BOOST_CHECK(decoded.transactions == snapshot);
        BOOST_CHECK_EQUAL(pool.Fees(), 19);
        BOOST_CHECK(f.coins.HaveCoin(original));
        BOOST_CHECK(!f.coins.HaveCoin(COutPoint(first.GetHash(), 0)));
        // No saving while the consensus database has staged writes.
        auto txn = db.BeginTransaction();
        db.Write(D::TipKey(), uint256S("fd03"));
        BOOST_CHECK(!X::SaveMempool(db, pool));
        txn->Rollback();
    }
    {
        CEvoDB db(path, 1 << 20, false, false);
        X::DevelopmentMempool pool;
        X::MempoolRestore restored;
        CValidationState clean;
        BOOST_REQUIRE(X::LoadMempool(db, f.params, f.parent, f.coins,
            confirmed, pool, restored, clean));
        BOOST_CHECK(restored.found);
        BOOST_CHECK(!restored.staleTip);
        BOOST_CHECK_EQUAL(restored.restored, 3U);
        BOOST_CHECK_EQUAL(restored.confirmed, 0U);
        BOOST_CHECK_EQUAL(restored.rejected, 0U);
        BOOST_CHECK(pool.ExportTransactions() == snapshot);
        BOOST_CHECK_EQUAL(pool.Fees(), 19);
        auto corrupt = record;
        corrupt.digest.SetNull();
        BOOST_REQUIRE(db.GetRawDB().Write(X::MempoolKey(), corrupt, true));
        CValidationState badChecksum;
        BOOST_CHECK(!X::LoadMempool(db, f.params, f.parent, f.coins,
            confirmed, pool, restored, badChecksum));
        BOOST_CHECK(pool.ExportTransactions() == snapshot);
        D::DiskEnvelope unchanged;
        BOOST_REQUIRE(db.GetRawDB().Read(X::MempoolKey(), unchanged));
        BOOST_CHECK(unchanged.digest.IsNull());
        corrupt = record;
        corrupt.payload.push_back(0);
        corrupt.digest = ::Hash(corrupt.payload.begin(), corrupt.payload.end());
        BOOST_REQUIRE(db.GetRawDB().Write(X::MempoolKey(), corrupt, true));
        CValidationState trailing;
        BOOST_CHECK(!X::LoadMempool(db, f.params, f.parent, f.coins,
            confirmed, pool, restored, trailing));
        BOOST_CHECK(pool.ExportTransactions() == snapshot);
        corrupt = record;
        corrupt.payload[0] = 2;
        corrupt.digest = ::Hash(corrupt.payload.begin(), corrupt.payload.end());
        BOOST_REQUIRE(db.GetRawDB().Write(X::MempoolKey(), corrupt, true));
        CValidationState version;
        BOOST_CHECK(!X::LoadMempool(db, f.params, f.parent, f.coins,
            confirmed, pool, restored, version));
        BOOST_REQUIRE(db.GetRawDB().Write(X::MempoolKey(), record, true));
    }

    // Simulate a committed tip change before its mempool snapshot was
    // updated. The original transaction is confirmed, but its pending
    // child and independent transaction remain valid.
    const auto mined = BodyCandidate(f.params, f.parent, {first}, 10);
    const auto minedHash = mined.GetHash();
    CBlockIndex minedIndex;
    Index(minedIndex, mined, minedHash, 51, &f.parent);
    X::PreparedBody body;
    CValidationState validBlock;
    BOOST_REQUIRE(f.Prepare(mined, body, validBlock));
    confirmed.insert(first.GetHash());
    {
        CEvoDB db(path, 1 << 20, false, false);
        bind(db, minedHash);
        X::DevelopmentMempool pool;
        X::MempoolRestore restored;
        CValidationState stale;
        BOOST_REQUIRE(X::LoadMempool(db, f.params, minedIndex, *body.coins,
            confirmed, pool, restored, stale));
        BOOST_CHECK(restored.found);
        BOOST_CHECK(restored.staleTip);
        BOOST_CHECK_EQUAL(restored.restored, 2U);
        BOOST_CHECK_EQUAL(restored.confirmed, 1U);
        BOOST_CHECK_EQUAL(restored.rejected, 0U);
        BOOST_REQUIRE_EQUAL(pool.Entries().size(), 2U);
        BOOST_CHECK(pool.Entries()[0].tx->GetHash() == child.GetHash());
        BOOST_CHECK_EQUAL(pool.Fees(), 9);
        BOOST_REQUIRE(X::SaveMempool(db, pool));
    }
    {
        CEvoDB db(path, 1 << 20, false, false);
        X::DevelopmentMempool pool;
        X::MempoolRestore restored;
        CValidationState current;
        BOOST_REQUIRE(X::LoadMempool(db, f.params, minedIndex, *body.coins,
            confirmed, pool, restored, current));
        BOOST_CHECK(!restored.staleTip);
        BOOST_CHECK_EQUAL(restored.restored, 2U);
        BOOST_CHECK_EQUAL(pool.Fees(), 9);
        // A conflicting reorg removes the child's now-missing input.
        // The independent spend survives; no disconnected tx resurrection.
        CCoinsViewCache alternate(static_cast<CCoinsView*>(&f.coins));
        BOOST_REQUIRE(alternate.SpendCoin(original));
        const auto alternateHash = uint256S("fd04");
        alternate.SetBestBlock(alternateHash);
        CBlockIndex alternateIndex = minedIndex;
        alternateIndex.phashBlock = &alternateHash;
        bind(db, alternateHash);
        confirmed.clear();
        CValidationState reorg;
        BOOST_REQUIRE(X::LoadMempool(db, f.params, alternateIndex, alternate,
            confirmed, pool, restored, reorg));
        BOOST_CHECK(restored.staleTip);
        BOOST_CHECK_EQUAL(restored.restored, 1U);
        BOOST_CHECK_EQUAL(restored.rejected, 1U);
        BOOST_REQUIRE_EQUAL(pool.Entries().size(), 1U);
        BOOST_CHECK(pool.Entries()[0].tx->GetHash() == independent.GetHash());
        BOOST_CHECK_EQUAL(pool.Fees(), 2);
        BOOST_REQUIRE(X::SaveMempool(db, pool));
        // Old confirmed coins were not changed by disk restoration.
        BOOST_CHECK(f.coins.HaveCoin(original));
        BOOST_CHECK(alternate.HaveCoin(independentInput));
        BOOST_CHECK(!alternate.HaveCoin(COutPoint(independent.GetHash(), 0)));
    }
    // A snapshot with a once-mature input must not survive a shorter
    // branch where that input becomes immature again.
    {
        CEvoDB db(path, 1 << 20, false, false);
        BodyFixture shorter(49);
        shorter.coins.AddCoin(original, Coin(CTxOut(100, lock), 1, true), false);
        shorter.coins.AddCoin(independentInput, Coin(CTxOut(50, CScript() << OP_TRUE), 20, false), false);
        bind(db, shorter.parentHash);
        BOOST_REQUIRE(db.GetRawDB().Write(X::MempoolKey(), record, true));
        X::DevelopmentMempool pool;
        X::MempoolRestore restored;
        CValidationState state;
        BOOST_REQUIRE(X::LoadMempool(db, shorter.params, shorter.parent, shorter.coins,
            confirmed, pool, restored, state));
        BOOST_CHECK_EQUAL(restored.restored, 1U);
        BOOST_CHECK_EQUAL(restored.rejected, 2U);
        BOOST_CHECK_EQUAL(pool.Fees(), 2);
        BOOST_CHECK(shorter.coins.HaveCoin(original));
    }
    std::cout << "AUSTRABYTE_MEMPOOL_DISK_RESTORE=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_wallet_authenticated_keystore)
{
    namespace W = AustrabyteConsensus::DevelopmentWallet;
    // Public test-only passphrase and randomly generated disposable keys.
    const SecureString password("disposable development wallet test");
    const SecureString wrong("incorrect development passphrase");
    W::Keys keys;
    W::AddKey(keys);
    W::AddKey(keys);
    const auto addresses = W::Addresses(keys);
    BOOST_REQUIRE_EQUAL(addresses.size(), 2U);
    BOOST_CHECK_NE(addresses[0], addresses[1]);
    for (const auto& address : addresses) {
        BOOST_CHECK(W::IsAddress(address));
        BOOST_CHECK(!W::IsAddress(" " + address));
        auto damaged = address;
        damaged.back() = damaged.back() == '1' ? '2' : '1';
        BOOST_CHECK(!W::IsAddress(damaged));
    }
    const auto pub = keys[0].GetPubKey();
    const auto id = pub.GetID();
    W::Bytes other{static_cast<unsigned char>(A::Network::PUBKEY_PREFIX + 1)};
    other.insert(other.end(), id.begin(), id.end());
    BOOST_CHECK(!W::IsAddress(EncodeBase58Check(other)));
    const auto first = W::Encrypt(keys, password);
    const auto second = W::Encrypt(keys, password);
    BOOST_CHECK(first != second);
    BOOST_CHECK(first.size() <= W::MAX_RECORD_SIZE);
    BOOST_CHECK(std::search(first.begin(), first.end(), keys[0].begin(), keys[0].end()) == first.end());
    const auto restored = W::Decrypt(first, password);
    BOOST_CHECK(W::Addresses(restored) == addresses);
    BOOST_CHECK(restored[0] == keys[0]);
    BOOST_CHECK(restored[1] == keys[1]);
    BOOST_CHECK_THROW(W::Decrypt(first, wrong), std::exception);
    for (const size_t offset : {size_t(0), size_t(sizeof(W::MAGIC) - 1),
        W::HEADER_SIZE - 1, W::HEADER_SIZE, first.size() - 1}) {
        auto damaged = first;
        damaged[offset] ^= 1;
        BOOST_CHECK_THROW(W::Decrypt(damaged, password), std::exception);
    }
    auto extra = first;
    extra.push_back(0);
    BOOST_CHECK_THROW(W::Decrypt(extra, password), std::exception);
    BOOST_CHECK_THROW(W::Encrypt(keys, SecureString("short")), std::exception);
    W::Keys duplicate{keys[0], keys[0]};
    BOOST_CHECK_THROW(W::Encrypt(duplicate, password), std::exception);
    BOOST_CHECK_THROW(W::Encrypt({}, password), std::exception);
    W::Keys capped(W::MAX_KEYS, keys[0]);
    BOOST_CHECK_THROW(W::AddKey(capped), std::exception);
    std::cout << "AUSTRABYTE_DEVELOPMENT_WALLET_CRYPTO=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_wallet_balance_accounting)
{
    namespace W = A::DevelopmentWallet;
    // Synthetic mature funding, never an accepted network or daemon chain.
    // Real in-memory coin DB provides the same cursor as recovered state.
    BodyFixture f;
    W::Keys keys;
    W::AddKey(keys);
    W::AddKey(keys);
    const auto pub = keys[0].GetPubKey();
    const auto p2pk = GetScriptForRawPubKey(pub);
    const auto p2pkh = GetScriptForDestination(CTxDestination(keys[1].GetPubKey().GetID()));
    const auto scripts = W::OwnedScripts(keys);
    BOOST_CHECK_EQUAL(scripts.size(), 4U);
    CCoinsViewDB disk(fs::path(), 1 << 20, true, false);
    CCoinsViewCache cache(&disk);
    cache.SetBestBlock(f.parentHash);
    const COutPoint mature(uint256S("b001"), 0), immature(uint256S("b002"), 0),
        locked(uint256S("b003"), 0), free(uint256S("b004"), 0),
        foreign(uint256S("b005"), 0), lookalike(uint256S("b006"), 0),
        lockedSpend(uint256S("b007"), 0);
    auto put = [&](const COutPoint& point, CAmount amount, const CScript& script,
                   int height, bool coinbase) {
        cache.AddCoin(point, Coin(CTxOut(amount, script), height, coinbase), false);
    };
    put(mature, 100, p2pk, 1, true); // 50 deep at next height
    put(immature, 80, p2pkh, 2, true); // 49 deep
    put(locked, 200, p2pk, 20, false);
    put(free, 40, p2pkh, 49, false);
    put(foreign, 70, CScript() << OP_TRUE, 20, false);
    put(lookalike, 99, CScript() << std::vector<unsigned char>(pub.begin(), pub.end())
        << OP_DROP << OP_TRUE, 20, false);
    put(lockedSpend, 50, p2pk, 20, false);
    BOOST_REQUIRE(cache.Flush());
    const std::set<COutPoint> collateral{locked, lockedSpend};
    const std::set<uint256> confirmed;
    X::DevelopmentMempool pool;
    CValidationState initial;
    BOOST_REQUIRE(pool.Revalidate(f.params, f.parent, disk, confirmed, initial));
    W::Balances result;
    auto calculate = [&](const X::DevelopmentMempool& pending, W::Balances& balances) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(W::CalculateBalances(f.params, f.parent, disk,
            pending, scripts, collateral, balances, state), state.GetRejectReason());
    };
    calculate(pool, result);
    BOOST_CHECK_EQUAL(result.confirmed, 470);
    BOOST_CHECK_EQUAL(result.immature, 80);
    BOOST_CHECK_EQUAL(result.mature, 390);
    BOOST_CHECK_EQUAL(result.collateral, 250);
    BOOST_CHECK_EQUAL(result.matureCollateral, 250);
    BOOST_CHECK_EQUAL(result.available, 140);
    BOOST_CHECK_EQUAL(result.confirmedOutputs, 5U);
    BOOST_CHECK_EQUAL(result.pendingNet, 0);
    BOOST_CHECK_EQUAL(result.projected, 470);
    auto sign = [&](CMutableTransaction& tx, const CScript& script,
                    const CKey& key, CAmount value, bool includePubkey) {
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(key.Sign(SignatureHash(script, CTransaction(tx), 0,
            SIGHASH_ALL, value, SIGVERSION_BASE), sig));
        sig.push_back(SIGHASH_ALL);
        tx.vin[0].scriptSig = CScript() << sig;
        if (includePubkey) {
            const auto publicKey = key.GetPubKey();
            tx.vin[0].scriptSig << std::vector<unsigned char>(publicKey.begin(), publicKey.end());
        }
    };
    auto outgoing = Spend(mature, 60, p2pkh);
    outgoing.vout.emplace_back(30, CScript() << OP_TRUE);
    sign(outgoing, p2pk, keys[0], 100, false); // net debit 40, incl. fee 10
    auto child = Spend(COutPoint(outgoing.GetHash(), 0), 50, p2pk);
    sign(child, p2pkh, keys[1], 60, true); // change churn: debit 10 fee
    const auto incoming = Spend(foreign, 65, p2pkh);
    auto unlockCollateral = Spend(lockedSpend, 45, p2pk);
    sign(unlockCollateral, p2pk, keys[0], 50, false); // collateral overlap
    for (const auto& tx : {outgoing, child, incoming, unlockCollateral}) {
        CValidationState state;
        BOOST_REQUIRE_MESSAGE(pool.Admit(f.params, f.parent, disk, confirmed,
            MakeTransactionRef(tx), state), state.GetRejectReason());
    }
    calculate(pool, result);
    BOOST_CHECK_EQUAL(result.confirmed, 470);
    BOOST_CHECK_EQUAL(result.immature, 80);
    BOOST_CHECK_EQUAL(result.mature, 390);
    BOOST_CHECK_EQUAL(result.collateral, 250);
    BOOST_CHECK_EQUAL(result.reserved, 150);
    BOOST_CHECK_EQUAL(result.reservedCollateral, 50);
    BOOST_CHECK_EQUAL(result.reservedOutputs, 2U);
    BOOST_CHECK_EQUAL(result.available, 40);
    BOOST_CHECK_EQUAL(result.pendingIncoming, 65);
    BOOST_CHECK_EQUAL(result.pendingOutgoing, 55);
    BOOST_CHECK_EQUAL(result.pendingUnspent, 160);
    BOOST_CHECK_EQUAL(result.pendingOutputs, 3U);
    BOOST_CHECK_EQUAL(result.pendingNet, 10);
    BOOST_CHECK_EQUAL(result.projected, 480);
    BOOST_CHECK(disk.HaveCoin(mature));
    BOOST_CHECK(disk.HaveCoin(lockedSpend));
    BOOST_CHECK(!disk.HaveCoin(COutPoint(child.GetHash(), 0)));

    // Saved-pool revalidation, not a restored admission flag. A new
    // chain context spends a confirmed input; the associated pending
    // parent and child must disappear, leaving independent credits.
    CEvoDB db(1 << 20, true, false);
    BOOST_REQUIRE(db.GetRawDB().Write(D::TipKey(), f.parentHash, true));
    BOOST_REQUIRE(X::SaveMempool(db, pool));
    D::DiskEnvelope before, after;
    BOOST_REQUIRE(db.GetRawDB().Read(X::MempoolKey(), before));
    BodyFixture next(51);
    const auto nextHash = uint256S("b008");
    next.parent.phashBlock = &nextHash;
    CCoinsViewCache changed(&disk);
    BOOST_REQUIRE(changed.SpendCoin(mature));
    changed.SetBestBlock(nextHash);
    BOOST_REQUIRE(changed.Flush());
    BOOST_REQUIRE(db.GetRawDB().Write(D::TipKey(), nextHash, true));
    X::DevelopmentMempool restored;
    X::MempoolRestore report;
    CValidationState restoreState;
    BOOST_REQUIRE(X::LoadMempool(db, next.params, next.parent, disk,
        confirmed, restored, report, restoreState));
    BOOST_CHECK(report.found);
    BOOST_CHECK(report.staleTip);
    BOOST_CHECK_EQUAL(report.restored, 2U);
    BOOST_CHECK_EQUAL(report.rejected, 2U);
    CValidationState stale;
    BOOST_CHECK(!W::CalculateBalances(next.params, next.parent, disk, pool,
        scripts, collateral, result, stale));
    CValidationState updated;
    BOOST_REQUIRE(W::CalculateBalances(next.params, next.parent, disk, restored,
        scripts, collateral, result, updated));
    BOOST_CHECK_EQUAL(result.confirmed, 370);
    BOOST_CHECK_EQUAL(result.immature, 0); // now spendable at height 52
    BOOST_CHECK_EQUAL(result.mature, 370);
    BOOST_CHECK_EQUAL(result.reserved, 50);
    BOOST_CHECK_EQUAL(result.reservedCollateral, 50);
    BOOST_CHECK_EQUAL(result.available, 120);
    BOOST_CHECK_EQUAL(result.pendingIncoming, 65);
    BOOST_CHECK_EQUAL(result.pendingOutgoing, 5);
    BOOST_CHECK_EQUAL(result.pendingUnspent, 110);
    BOOST_CHECK_EQUAL(result.pendingNet, 60);
    BOOST_CHECK_EQUAL(result.projected, 430);
    BOOST_REQUIRE(db.GetRawDB().Read(X::MempoolKey(), after));
    BOOST_CHECK(before.payload == after.payload);
    BOOST_CHECK(before.digest == after.digest);
    BOOST_CHECK(disk.HaveCoin(immature));
    BOOST_CHECK(disk.HaveCoin(foreign));
    BOOST_CHECK(!disk.HaveCoin(COutPoint(incoming.GetHash(), 0)));
    std::cout << "AUSTRABYTE_WALLET_BALANCE_ACCOUNTING=1" << std::endl;
}
BOOST_AUTO_TEST_CASE(development_wallet_offline_signing)
{
    namespace W = A::DevelopmentWallet;
    // Synthetic owned funding; no real-value keys, public network or
    // bypass of the running daemon's block validation.
    CAmount amount = 0;
    BOOST_CHECK(W::ParsePaymentAmount("0.00000001", amount));
    BOOST_CHECK_EQUAL(amount, 1);
    BOOST_CHECK(W::ParsePaymentAmount("12.34567890", amount));
    BOOST_CHECK_EQUAL(amount, 1234567890);
    BOOST_CHECK(W::ParsePaymentAmount("8400000000", amount));
    BOOST_CHECK_EQUAL(amount, A::MAX_GROSS_ISSUANCE);
    for (const auto* invalid : {"", "0", "0.00000000", "-1", "+1", "1e2", " 1",
            "1 ", "01", ".1", "1.", "1.000000001", "1.2.3",
            "8400000000.00000001", "8400000001", "9999999999999999999"}) {
        BOOST_CHECK(!W::ParsePaymentAmount(invalid, amount));
        BOOST_CHECK_EQUAL(amount, 0);
    }

    BodyFixture f;
    W::Keys keys;
    W::AddKey(keys);
    W::AddKey(keys);
    CKey recipient;
    recipient.MakeNewKey(true);
    const auto address = W::Address(recipient.GetPubKey());
    CScript destination;
    BOOST_REQUIRE(W::DestinationScript(address, destination));
    BOOST_CHECK(destination == GetScriptForDestination(CTxDestination(recipient.GetPubKey().GetID())));
    BOOST_CHECK(!W::DestinationScript(" " + address, destination));
    const auto id = recipient.GetPubKey().GetID();
    W::Bytes foreignAddress{static_cast<unsigned char>(A::Network::PUBKEY_PREFIX + 1)};
    foreignAddress.insert(foreignAddress.end(), id.begin(), id.end());
    const auto wrongNetwork = EncodeBase58Check(foreignAddress);
    BOOST_CHECK(!W::DestinationScript(wrongNetwork, destination));
    BOOST_REQUIRE(W::DestinationScript(address, destination));

    const auto pub = keys[0].GetPubKey();
    const auto p2pk = GetScriptForRawPubKey(pub);
    const auto p2pkh = GetScriptForDestination(CTxDestination(keys[1].GetPubKey().GetID()));
    const auto changeScript = GetScriptForDestination(CTxDestination(pub.GetID()));
    CCoinsViewDB disk(fs::path(), 1 << 20, true, false);
    CCoinsViewCache cache(&disk);
    const COutPoint first(uint256S("c001"), 0), second(uint256S("c002"), 0),
        immature(uint256S("c003"), 0), locked(uint256S("c004"), 0),
        reserved(uint256S("c005"), 0), foreign(uint256S("c006"), 0),
        lookalike(uint256S("c007"), 0);
    cache.SetBestBlock(f.parentHash);
    auto put = [&](const COutPoint& point, CAmount value, const CScript& script,
                   int height, bool cb) {
        cache.AddCoin(point, Coin(CTxOut(value, script), height, cb), false);
    };
    put(first, 3 * A::COIN, p2pk, 1, true);
    put(second, 2 * A::COIN, p2pkh, 20, false);
    put(immature, 100 * A::COIN, p2pk, 2, true);
    put(locked, 100 * A::COIN, p2pkh, 20, false);
    put(reserved, 50 * A::COIN, p2pk, 20, false);
    put(foreign, 100 * A::COIN, CScript() << OP_TRUE, 20, false);
    put(lookalike, 100 * A::COIN,
        CScript() << std::vector<unsigned char>(pub.begin(), pub.end()) << OP_DROP << OP_TRUE,
        20, false);
    BOOST_REQUIRE(cache.Flush());
    std::set<COutPoint> collateral{locked};
    const std::set<uint256> confirmed;
    X::DevelopmentMempool pool;
    CValidationState initial;
    BOOST_REQUIRE(pool.Revalidate(f.params, f.parent, disk, confirmed, initial));
    auto reserve = Spend(reserved, 49 * A::COIN, CScript() << OP_TRUE);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(keys[0].Sign(SignatureHash(p2pk, CTransaction(reserve), 0,
        SIGHASH_ALL, 50 * A::COIN, SIGVERSION_BASE), sig));
    sig.push_back(SIGHASH_ALL);
    reserve.vin[0].scriptSig = CScript() << sig;
    CValidationState reservedState;
    BOOST_REQUIRE_MESSAGE(pool.Admit(f.params, f.parent, disk, confirmed,
        MakeTransactionRef(reserve), reservedState), reservedState.GetRejectReason());
    const auto original = pool.ExportTransactions();
    W::SigningResult payment;
    auto sign = [&](const std::string& to, CAmount value, W::SigningResult& result) {
        CValidationState state;
        return W::CreateSignedPayment(f.params, f.parent, disk, pool,
            confirmed, collateral, keys, to, value, result, state);
    };
    BOOST_REQUIRE(sign(address, 4 * A::COIN, payment));
    BOOST_REQUIRE(payment.transaction);
    BOOST_CHECK_EQUAL(payment.amount, 4 * A::COIN);
    BOOST_CHECK_EQUAL(payment.inputTotal, 5 * A::COIN);
    BOOST_CHECK_EQUAL(payment.fee, 380000);
    BOOST_CHECK_EQUAL(payment.change, A::COIN - 380000);
    BOOST_CHECK_EQUAL(payment.changeAddress, W::Address(pub));
    const auto retained = payment.transaction;
    const auto& tx = *retained;
    BOOST_REQUIRE_EQUAL(tx.vin.size(), 2U);
    BOOST_REQUIRE_EQUAL(tx.vout.size(), 2U);
    BOOST_CHECK(tx.vin[0].prevout == first);
    BOOST_CHECK(tx.vin[1].prevout == second);
    BOOST_CHECK_EQUAL(tx.vout[0].nValue, 4 * A::COIN);
    BOOST_CHECK(tx.vout[0].scriptPubKey == destination);
    BOOST_CHECK_EQUAL(tx.vout[1].nValue, payment.change);
    BOOST_CHECK(tx.vout[1].scriptPubKey == changeScript);
    BOOST_CHECK_EQUAL(tx.nLockTime, 0U);
    BOOST_CHECK_EQUAL(tx.nType, TRANSACTION_NORMAL);
    BOOST_CHECK_EQUAL(tx.nVersion, 2);
    const auto raw = X::EncodePendingTransaction(tx);
    BOOST_CHECK(raw.size() / 2 <= 380U);
    BOOST_CHECK(X::DecodePendingTransaction(raw)->GetHash() == tx.GetHash());
    auto scratch = pool;
    CValidationState verified;
    BOOST_REQUIRE(scratch.Admit(f.params, f.parent, disk, confirmed,
        X::DecodePendingTransaction(raw), verified));
    BOOST_CHECK_EQUAL(scratch.Entries().back().fee, payment.fee);
    auto broken = CMutableTransaction(tx);
    broken.vin[1].scriptSig.clear();
    auto rejected = pool;
    CValidationState badSig;
    BOOST_CHECK(!rejected.Admit(f.params, f.parent, disk, confirmed,
        MakeTransactionRef(broken), badSig));
    BOOST_CHECK(rejected.ExportTransactions() == original);
    W::SigningResult exact;
    BOOST_REQUIRE(sign(address, 3 * A::COIN - W::SigningFee(1), exact));
    BOOST_CHECK_EQUAL(exact.transaction->vin.size(), 1U);
    BOOST_CHECK_EQUAL(exact.transaction->vout.size(), 1U);
    BOOST_CHECK_EQUAL(exact.change, 0);
    BOOST_CHECK(exact.changeAddress.empty());
    BOOST_CHECK_EQUAL(exact.fee, 230000);
    BOOST_CHECK(!sign(address, 5 * A::COIN, payment)); // no fee funds
    BOOST_CHECK(!payment.transaction);
    BOOST_CHECK(!sign(address, 6 * A::COIN, payment)); // excluded coins
    BOOST_CHECK(!sign(wrongNetwork, A::COIN, payment));
    BOOST_CHECK(!sign(address, 0, payment));
    BOOST_CHECK(!sign(address, -1, payment));
    BOOST_CHECK(pool.ExportTransactions() == original);
    BOOST_CHECK(disk.HaveCoin(first));
    BOOST_CHECK(disk.HaveCoin(second));
    BOOST_CHECK(disk.HaveCoin(immature));
    BOOST_CHECK(disk.HaveCoin(locked));
    BOOST_CHECK(disk.HaveCoin(reserved));
    BOOST_CHECK(!disk.HaveCoin(COutPoint(tx.GetHash(), 0)));

    // At equal values the tie breaker is independent of insertion order.
    // Force more eligible inputs than the selection cap and verify that
    // a payment requiring a 33rd input is refused.
    CCoinsViewDB many(fs::path(), 1 << 20, true, false);
    CCoinsViewCache more(&many);
    more.SetBestBlock(f.parentHash);
    const auto group = uint256S("c008");
    for (size_t i = W::MAX_SIGNING_INPUTS + 1; i > 0; --i)
        more.AddCoin(COutPoint(group, i - 1), Coin(CTxOut(A::COIN, p2pk), 20, false), false);
    BOOST_REQUIRE(more.Flush());
    X::DevelopmentMempool empty;
    CValidationState emptyState;
    BOOST_REQUIRE(empty.Revalidate(f.params, f.parent, many, confirmed, emptyState));
    W::SigningResult tied;
    CValidationState tiedState;
    BOOST_REQUIRE(W::CreateSignedPayment(f.params, f.parent, many, empty,
        confirmed, {}, keys, address, A::COIN, tied, tiedState));
    BOOST_REQUIRE_EQUAL(tied.transaction->vin.size(), 2U);
    BOOST_CHECK(tied.transaction->vin[0].prevout == COutPoint(group, 0));
    BOOST_CHECK(tied.transaction->vin[1].prevout == COutPoint(group, 1));
    CValidationState capped;
    BOOST_CHECK(!W::CreateSignedPayment(f.params, f.parent, many, empty,
        confirmed, {}, keys, address, W::MAX_SIGNING_INPUTS * A::COIN,
        tied, capped));
    BOOST_CHECK(!tied.transaction);
    BOOST_CHECK(empty.Entries().empty());
    std::cout << "AUSTRABYTE_WALLET_OFFLINE_SIGNING=1" << std::endl;
}
BOOST_AUTO_TEST_SUITE_END()

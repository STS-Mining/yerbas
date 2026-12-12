// Distributed under the MIT software license, see COPYING.
#include "chainparams_austrabyte.h"
#include "consensus/austrabyte_native_registration.h"
#include "consensus/merkle.h"
#include "consensus/tx_verify.h"
#include "evo/specialtx.h"
#include "messagesigner.h"
#include "netbase.h"
#include "test/test_yerbas.h"

#include <boost/test/unit_test.hpp>
#include <limits>

namespace A = AustrabyteConsensus;
namespace S = AustrabyteConsensus::Smartnodes;
namespace P = AustrabyteConsensus::Payments;

namespace {
CScript Payout(unsigned char byte)
{
    return CScript() << OP_HASH160 << std::vector<unsigned char>(20, byte) << OP_EQUAL;
}

Consensus::Params FixtureParams()
{
    const A::Network::DevelopmentChainParams profile;
    auto params = profile.GetConsensus();
    std::vector<CPubKey> keys;
    for (int i = 0; i < 3; ++i) {
        CKey key;
        key.MakeNewKey(true);
        keys.push_back(key.GetPubKey());
    }
    CScript redeem, output;
    BOOST_REQUIRE(A::Fund::BuildScripts(keys, redeem, output));
    params.austrabyteFundRedeemScript = A::Coinbase::ScriptBytes(redeem);
    return params;
}

struct Fixture {
    Consensus::Params params{FixtureParams()};
    CEvoDB db{1 << 20, true, true};
    const uint256 priorHash{uint256S("a1")};
    const uint256 parentHash{uint256S("a2")};
    CBlockIndex prior, index;
    CCoinsView base;
    CCoinsViewCache coins{&base};
    CDeterministicMNList list;
    explicit Fixture(int height) : list(parentHash, height, 0)
    {
        prior.phashBlock = &priorHash;
        prior.nHeight = height - 1;
        index.phashBlock = &parentHash;
        index.nHeight = height;
        index.pprev = &prior;
        coins.SetBestBlock(parentHash);
    }
    void SeedHistory()
    {
        S::DiskRewardRecord disk;
        disk.parent = priorHash;
        disk.height = index.nHeight;
        auto txn = db.BeginTransaction();
        db.Write(S::RewardRecordKey(parentHash), disk);
        txn->Commit();
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    COutPoint AddOldNode(const CKey& collateralKey)
    {
        const COutPoint out(uint256S("b1"), 0);
        auto node = std::make_shared<CDeterministicMN>();
        node->proTxHash = uint256S("b2");
        node->internalId = 0;
        node->collateralOutpoint = out;
        node->nOperatorReward = 0;
        auto st = std::make_shared<CDeterministicMNState>();
        CKey owner;
        owner.MakeNewKey(true);
        CBLSSecretKey op;
        op.MakeNewKey();
        st->keyIDOwner = owner.GetPubKey().GetID();
        st->keyIDVoting = st->keyIDOwner;
        st->pubKeyOperator.Set(op.GetPublicKey());
        st->addr = LookupNumeric("192.0.2.10", 17420);
        st->scriptPayout = Payout(20);
        st->nRegisteredHeight = index.nHeight - 49;
        st->nCollateralAmount = A::RequiredCollateral(st->nRegisteredHeight);
        node->pdmnState = st;
        list.AddMN(node);
        list.SetTotalRegisteredCount(1);
        coins.AddCoin(out, Coin(CTxOut(st->nCollateralAmount,
            GetScriptForDestination(collateralKey.GetPubKey().GetID())),
            st->nRegisteredHeight, false), false);
        return out;
    }
    CAmount Fee(const CMutableTransaction& tx)
    {
        CAmount fee = 0, special = 1;
        CValidationState state;
        BOOST_REQUIRE(Consensus::CheckTxInputs(CTransaction(tx), state, coins,
            index.nHeight + 1, fee, special, true, params));
        BOOST_CHECK_EQUAL(special, 0);
        return fee;
    }
    CBlock Block(const std::vector<CMutableTransaction>& txs, CAmount fees)
    {
        P::ParentContext ctx;
        BOOST_REQUIRE(ctx.Load(db, index, list, coins, true, true));
        CMutableTransaction cb;
        CValidationState state;
        BOOST_REQUIRE(P::BuildCandidateCoinbase(params, ctx, fees, 0, Payout(21), cb, state));
        CBlock block;
        block.nVersion = 4;
        block.hashPrevBlock = parentHash;
        block.nTime = A::DEVELOPMENT_GENESIS_TIME + 120;
        block.nBits = 0x20001fff;
        block.vtx.push_back(MakeTransactionRef(cb));
        for (const auto& tx : txs) block.vtx.push_back(MakeTransactionRef(tx));
        block.hashMerkleRoot = BlockMerkleRoot(block);
        return block;
    }
    bool Transition(const CBlock& block, CAmount fees, CDeterministicMNList& next,
                    S::ValidatedReward& reward, CValidationState& state,
                    bool listAuthenticated = true, bool coinsAuthenticated = true)
    {
        return S::BuildCandidateSmartnodeList(params, db, index, list, coins,
            listAuthenticated, coinsAuthenticated, block, fees, 0, next, reward, state);
    }
};

CProRegTx Payload(const COutPoint& collateral)
{
    CKey owner;
    owner.MakeNewKey(true);
    CBLSSecretKey op;
    op.MakeNewKey();
    CProRegTx ptx;
    ptx.collateralOutpoint = collateral;
    ptx.keyIDOwner = owner.GetPubKey().GetID();
    ptx.keyIDVoting = ptx.keyIDOwner;
    ptx.pubKeyOperator = op.GetPublicKey();
    ptx.scriptPayout = Payout(22);
    ptx.addr = LookupNumeric("192.0.2.11", 17420);
    return ptx;
}

CMutableTransaction Registration(CProRegTx ptx, const COutPoint& input,
                                 CAmount amount, const CScript& script,
                                 const Consensus::Params& params, const CKey* signer = nullptr)
{
    CMutableTransaction tx;
    tx.nVersion = 3;
    tx.nType = TRANSACTION_PROVIDER_REGISTER;
    tx.vin.emplace_back(input);
    tx.vout.emplace_back(amount, script);
    ptx.inputsHash = CalcTxInputsHash(tx);
    if (signer)
        BOOST_REQUIRE(CHashSigner::SignHash(S::RegistrationSigningHash(params, ptx), *signer, ptx.vchSig));
    SetTxPayload(tx, ptx);
    return tx;
}

bool RegistrationValid(Fixture& f, const CMutableTransaction& tx, S::CandidateRegistration& result,
                       bool authenticated = true)
{
    CValidationState state;
    return S::CheckCandidateRegistration(f.params, f.index, f.coins, authenticated,
                                         CTransaction(tx), result, state);
}

CMutableTransaction Spend(const COutPoint& input, CAmount amount)
{
    CMutableTransaction tx;
    tx.nVersion = 1;
    tx.nType = TRANSACTION_NORMAL;
    tx.vin.emplace_back(input);
    tx.vout.emplace_back(amount, Payout(23));
    return tx;
}
} // namespace

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_registration_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(current_tier_at_every_registration_boundary)
{
    Fixture f(1);
    const auto ptx = Payload(COutPoint(uint256(), 0));
    const COutPoint input(uint256S("c1"), 0);
    CKey collateral;
    collateral.MakeNewKey(true);
    const CScript script = GetScriptForDestination(collateral.GetPubKey().GetID());
    std::vector<int64_t> heights{2, 8799, 8800, 209800, 209801};
    for (int i = 0; i < A::COLLATERAL_UPGRADES; ++i) {
        heights.push_back(A::CollateralUpgradeStart(i) - 1);
        heights.push_back(A::CollateralUpgradeStart(i));
        heights.push_back(A::COLLATERAL_UPGRADE_DEADLINES[i] - 1);
        heights.push_back(A::COLLATERAL_UPGRADE_DEADLINES[i]);
    }
    for (const auto height : heights) {
        f.index.nHeight = static_cast<int>(height - 1);
        f.prior.nHeight = f.index.nHeight - 1;
        for (const auto tier : A::COLLATERAL_TIERS) {
            const auto amount = tier * A::COIN;
            const auto tx = Registration(ptx, input, amount, script, f.params);
            S::CandidateRegistration reg;
            const bool valid = RegistrationValid(f, tx, reg);
            BOOST_CHECK_EQUAL(valid, amount == A::RequiredCollateral(height));
            if (valid) {
                BOOST_CHECK_EQUAL(reg.amount, amount);
                BOOST_CHECK(reg.collateral == COutPoint(tx.GetHash(), 0));
            } else {
                BOOST_CHECK_EQUAL(reg.amount, 0);
            }
        }
        const auto over = Registration(ptx, input, A::RequiredCollateral(height) + 1, script, f.params);
        S::CandidateRegistration invalid;
        BOOST_CHECK(!RegistrationValid(f, over, invalid));
    }
    f.index.nHeight = std::numeric_limits<int>::max();
    S::CandidateRegistration overflow;
    const auto tx = Registration(ptx, input, 1800000 * A::COIN, script, f.params);
    BOOST_CHECK(!RegistrationValid(f, tx, overflow));
}

BOOST_AUTO_TEST_CASE(external_collateral_ownership_and_parent_binding)
{
    Fixture f(47200);
    CKey collateral, wrongKey;
    collateral.MakeNewKey(true);
    wrongKey.MakeNewKey(true);
    const COutPoint out(uint256S("c2"), 0), input(uint256S("c3"), 0);
    const CScript script = GetScriptForDestination(collateral.GetPubKey().GetID());
    const CAmount amount = A::RequiredCollateral(f.index.nHeight + 1);
    // Registration is allowed before 50 confirmations; payment eligibility
    // is checked separately using the collateral's actual creation height.
    f.coins.AddCoin(out, Coin(CTxOut(amount, script), 47199, false), false);
    f.coins.AddCoin(input, Coin(CTxOut(10, Payout(25)), 47000, false), false);
    const auto ptx = Payload(out);
    const auto tx = Registration(ptx, input, 3, Payout(26), f.params, &collateral);
    S::CandidateRegistration reg;
    BOOST_REQUIRE(RegistrationValid(f, tx, reg));
    BOOST_CHECK(reg.collateral == out);
    BOOST_CHECK_EQUAL(reg.amount, amount);
    BOOST_CHECK_EQUAL(f.Fee(tx), 7);
    BOOST_CHECK(!RegistrationValid(f, tx, reg, false));
    BOOST_CHECK_EQUAL(reg.amount, 0);
    f.coins.SetBestBlock(uint256S("ff"));
    BOOST_CHECK(!RegistrationValid(f, tx, reg));
    f.coins.SetBestBlock(f.parentHash);

    auto bad = Registration(ptx, input, 3, Payout(26), f.params, &wrongKey);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    bad = Registration(ptx, input, 3, Payout(26), f.params);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    auto other = f.params;
    other.hashGenesisBlock = uint256S("ff");
    bad = Registration(ptx, input, 3, Payout(26), other, &collateral);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    bad = tx;
    bad.vin[0].prevout = COutPoint(uint256S("c4"), 0);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    bad = Registration(ptx, out, 3, Payout(26), f.params, &collateral);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    CProRegTx changed;
    BOOST_REQUIRE(GetTxPayload(tx, changed));
    changed.scriptPayout = Payout(99);
    bad = tx;
    SetTxPayload(bad, changed);
    BOOST_CHECK(!RegistrationValid(f, bad, reg));
    f.coins.SpendCoin(out);
    BOOST_CHECK(!RegistrationValid(f, tx, reg));
}

BOOST_AUTO_TEST_CASE(invalid_payload_destination_and_operator_split)
{
    Fixture f(8799);
    const COutPoint input(uint256S("c5"), 0);
    const auto ptx = Payload(COutPoint(uint256(), 0));
    CKey collateral;
    collateral.MakeNewKey(true);
    const CScript script = GetScriptForDestination(collateral.GetPubKey().GetID());
    const auto amount = A::RequiredCollateral(8800);
    S::CandidateRegistration result;
    auto valid = Registration(ptx, input, amount, script, f.params);
    BOOST_REQUIRE(RegistrationValid(f, valid, result));
    auto bad = valid;
    bad.vExtraPayload.push_back(0);
    BOOST_CHECK(!RegistrationValid(f, bad, result));
    bad = valid;
    bad.nVersion = 2;
    BOOST_CHECK(!RegistrationValid(f, bad, result));
    auto payload = ptx;
    payload.collateralOutpoint.n = 1;
    BOOST_CHECK(!RegistrationValid(f, Registration(payload, input, amount, script, f.params), result));
    payload = ptx;
    payload.nOperatorReward = 1;
    BOOST_CHECK(!RegistrationValid(f, Registration(payload, input, amount, script, f.params), result));
    payload = ptx;
    payload.scriptPayout = GetScriptForDestination(ptx.keyIDOwner);
    BOOST_CHECK(!RegistrationValid(f, Registration(payload, input, amount, script, f.params), result));
    BOOST_CHECK(!RegistrationValid(f, Registration(ptx, input, amount, CScript() << OP_RETURN, f.params), result));
    BOOST_CHECK(!RegistrationValid(f, Registration(ptx, input, amount,
        GetScriptForDestination(ptx.keyIDOwner), f.params), result));
    BOOST_CHECK(!RegistrationValid(f, Registration(ptx, input, amount, script, f.params, &collateral), result));
}

BOOST_AUTO_TEST_CASE(candidate_registration_and_actual_last_paid)
{
    Fixture f(8799);
    f.SeedHistory();
    CKey collateral, newcomer;
    collateral.MakeNewKey(true);
    newcomer.MakeNewKey(true);
    f.AddOldNode(collateral);
    const auto amount = A::RequiredCollateral(8800);
    const COutPoint funding(uint256S("c6"), 0);
    f.coins.AddCoin(funding, Coin(CTxOut(amount + 7, Payout(25)), 8700, false), false);
    const auto ptx = Payload(COutPoint(uint256(), 0));
    const auto reg = Registration(ptx, funding, amount,
        GetScriptForDestination(newcomer.GetPubKey().GetID()), f.params);
    const auto fee = f.Fee(reg);
    const auto block = f.Block({reg}, fee);
    CDeterministicMNList next;
    S::ValidatedReward reward{};
    CValidationState state;
    BOOST_REQUIRE(f.Transition(block, fee, next, reward, state));
    const auto old = next.GetMN(uint256S("b2"));
    const auto added = next.GetMN(reg.GetHash());
    BOOST_REQUIRE(old && added);
    BOOST_CHECK_EQUAL(old->pdmnState->nLastPaidHeight, 8800);
    BOOST_CHECK_EQUAL(added->pdmnState->nLastPaidHeight, 0);
    BOOST_CHECK_EQUAL(added->pdmnState->nRegisteredHeight, 8800);
    BOOST_CHECK_EQUAL(added->pdmnState->nCollateralAmount, amount);
    BOOST_CHECK(added->collateralOutpoint == COutPoint(reg.GetHash(), 0));
    BOOST_CHECK_EQUAL(next.GetAllMNsCount(), 2U);
    BOOST_CHECK_EQUAL(next.GetTotalRegisteredCount(), 2U);
    BOOST_CHECK(next.GetBlockHash() == block.GetHash());
    BOOST_CHECK_EQUAL(next.GetHeight(), 8800);
    BOOST_CHECK(reward.paidNode == S::HashBytes(uint256S("b2")));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 8800);
    BOOST_CHECK_EQUAL(f.list.GetAllMNsCount(), 1U);
    BOOST_CHECK_EQUAL(f.list.GetMN(uint256S("b2"))->pdmnState->nLastPaidHeight, 0);
    BOOST_CHECK(!f.db.Exists(S::RewardRecordKey(block.GetHash())));

    CValidationState missingAuth;
    BOOST_CHECK(!f.Transition(block, fee, next, reward, missingAuth, false, true));
    BOOST_CHECK_EQUAL(next.GetHeight(), -1);
    BOOST_CHECK(reward.record.block == S::Hash{});
    const auto spend = Spend(COutPoint(reg.GetHash(), 0), amount);
    CValidationState conflict;
    BOOST_CHECK(!f.Transition(f.Block({reg, spend}, fee), fee, next, reward, conflict));
    BOOST_CHECK_EQUAL(conflict.GetRejectReason(), "bad-abyte-collateral-conflict");
    CValidationState duplicate;
    BOOST_CHECK(!f.Transition(f.Block({reg, reg}, fee), fee, next, reward, duplicate));
    const auto copy = Registration(ptx, COutPoint(uint256S("c7"), 0), amount,
        GetScriptForDestination(newcomer.GetPubKey().GetID()), f.params);
    CValidationState duplicateKey;
    BOOST_CHECK(!f.Transition(f.Block({reg, copy}, fee), fee, next, reward, duplicateKey));
    BOOST_CHECK_EQUAL(duplicateKey.GetRejectReason(), "bad-abyte-registration-duplicate-key");
    auto wrong = block;
    CMutableTransaction cb(*wrong.vtx[0]);
    cb.vout.back().nValue++;
    wrong.vtx[0] = MakeTransactionRef(cb);
    wrong.hashMerkleRoot = BlockMerkleRoot(wrong);
    CValidationState wrongReward;
    BOOST_CHECK(!f.Transition(wrong, fee, next, reward, wrongReward));
    BOOST_CHECK_EQUAL(next.GetHeight(), -1);
    BOOST_CHECK(reward.record.block == S::Hash{});
}

BOOST_AUTO_TEST_CASE(upgrade_with_old_collateral_spend_and_no_grace_reset)
{
    Fixture f(47199);
    f.SeedHistory();
    CKey collateral, upgraded;
    collateral.MakeNewKey(true);
    upgraded.MakeNewKey(true);
    const auto old = f.AddOldNode(collateral);
    const COutPoint funding(uint256S("c8"), 0), newOut(uint256S("c9"), 0);
    const auto nextAmount = A::RequiredCollateral(47200);
    f.coins.AddCoin(funding, Coin(CTxOut(10, Payout(25)), 47000, false), false);
    f.coins.AddCoin(newOut, Coin(CTxOut(nextAmount,
        GetScriptForDestination(upgraded.GetPubKey().GetID())), 47100, false), false);

    // New registrations cannot use the old amount during the grace period.
    const auto oldReg = Registration(Payload(old), funding, 3, Payout(26), f.params, &collateral);
    S::CandidateRegistration rejected;
    BOOST_CHECK(!RegistrationValid(f, oldReg, rejected));
    const auto reg = Registration(Payload(newOut), funding, 3, Payout(26), f.params, &upgraded);
    const auto fee = f.Fee(reg);
    CDeterministicMNList next;
    S::ValidatedReward reward{};
    CValidationState valid;
    BOOST_REQUIRE(f.Transition(f.Block({reg}, fee), fee, next, reward, valid));
    BOOST_CHECK_EQUAL(next.GetAllMNsCount(), 2U);
    BOOST_CHECK(S::CollateralPayable(68799, next.GetMN(uint256S("b2"))->pdmnState->nRegisteredHeight,
        next.GetMN(uint256S("b2"))->pdmnState->nCollateralAmount));
    BOOST_CHECK(!S::CollateralPayable(68800, next.GetMN(uint256S("b2"))->pdmnState->nRegisteredHeight,
        next.GetMN(uint256S("b2"))->pdmnState->nCollateralAmount));

    const auto spend = Spend(old, 100000 * A::COIN - 1);
    const auto totalFees = fee + f.Fee(spend);
    CValidationState migration;
    BOOST_REQUIRE(f.Transition(f.Block({reg, spend}, totalFees), totalFees, next, reward, migration));
    BOOST_CHECK_EQUAL(next.GetAllMNsCount(), 1U);
    BOOST_CHECK(!next.HasMN(uint256S("b2")));
    const auto node = next.GetMN(reg.GetHash());
    BOOST_REQUIRE(node);
    BOOST_CHECK_EQUAL(node->pdmnState->nRegisteredHeight, 47200);
    BOOST_CHECK_EQUAL(node->pdmnState->nCollateralAmount, 200000 * A::COIN);
    BOOST_CHECK_EQUAL(node->pdmnState->nLastPaidHeight, 0);
    // Parent selection can pay the departing node once; only the surviving
    // child registration is carried forward, with fresh payment age.
    BOOST_CHECK(reward.paidNode == S::HashBytes(uint256S("b2")));
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 47200);
}

BOOST_AUTO_TEST_SUITE_END()

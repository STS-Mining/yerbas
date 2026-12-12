// Distributed under the MIT software license, see COPYING.
#include "chainparams_austrabyte.h"
#include "consensus/austrabyte_native_registration.h"
#include "consensus/austrabyte_native_state.h"
#include "fs.h"
#include "consensus/merkle.h"
#include "consensus/tx_verify.h"
#include "evo/specialtx.h"
#include "messagesigner.h"
#include "netbase.h"
#include "test/test_austrabyte.h"
#include "core_io.h"
#include "rpc/client.h"
#include "rpc/server.h"
#include "rpc/protocol.h"

extern UniValue smartnode(const JSONRPCRequest& request);

#include <boost/test/unit_test.hpp>
#include <limits>

namespace A = AustrabyteConsensus;
namespace S = AustrabyteConsensus::Smartnodes;
namespace P = AustrabyteConsensus::Payments;
namespace D = AustrabyteConsensus::Smartnodes::Persistence;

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
    uint256 priorHash{uint256S("a1")};
    uint256 parentHash{uint256S("a2")};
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
    COutPoint AddOldNode(const CKey& collateralKey, CKey* ownerRet = nullptr,
                         CBLSSecretKey* operatorRet = nullptr, int registeredHeight = -1,
                         bool second = false)
    {
        const COutPoint out(uint256S(second ? "b3" : "b1"), 0);
        auto node = std::make_shared<CDeterministicMN>();
        node->proTxHash = uint256S(second ? "b4" : "b2");
        node->internalId = list.GetTotalRegisteredCount();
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
        st->addr = LookupNumeric(second ? "192.0.2.12" : "192.0.2.10", 17420);
        st->scriptPayout = Payout(second ? 24 : 20);
        st->nRegisteredHeight = registeredHeight == -1 ? index.nHeight - 49 : registeredHeight;
        if (ownerRet) *ownerRet = owner;
        if (operatorRet) *operatorRet = op;
        st->nCollateralAmount = A::RequiredCollateral(st->nRegisteredHeight);
        node->pdmnState = st;
        list.AddMN(node);
        list.SetTotalRegisteredCount(list.GetTotalRegisteredCount() + 1);
        coins.AddCoin(out, Coin(CTxOut(st->nCollateralAmount,
            GetScriptForDestination(collateralKey.GetPubKey().GetID())),
            st->nRegisteredHeight, false), false);
        return out;
    }
    // Advance only this synthetic fixture, not the real chain. The native
    // candidate transition and reward record are checked before staging.
    // Funding input scripts, PoW and full block validity are outside this test.
    void Advance(const CBlock& block, const CDeterministicMNList& next,
                 const S::ValidatedReward& reward)
    {
        const uint256 hash = block.GetHash();
        CBlockIndex child;
        child.phashBlock = &hash;
        child.nHeight = index.nHeight + 1;
        child.pprev = &index;
        BOOST_REQUIRE(next.GetBlockHash() == hash && next.GetHeight() == child.nHeight);
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(S::StageRewardRecord(db, child, reward));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        for (size_t i = 0; i < block.vtx.size(); ++i) {
            const auto& tx = *block.vtx[i];
            if (i != 0) {
                for (const auto& in : tx.vin)
                    BOOST_REQUIRE(coins.SpendCoin(in.prevout));
            }
            for (size_t n = 0; n < tx.vout.size(); ++n)
                coins.AddCoin(COutPoint(tx.GetHash(), n),
                    Coin(tx.vout[n], child.nHeight, i == 0), false);
        }
        priorHash = parentHash;
        prior.nHeight = index.nHeight;
        parentHash = hash;
        index.nHeight = child.nHeight;
        list = next;
        coins.SetBestBlock(hash);
    }
    COutPoint Fund(const char* id)
    {
        const COutPoint input(uint256S(id), 0);
        coins.AddCoin(input, Coin(CTxOut(10, Payout(25)), index.nHeight, false), false);
        return input;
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
CMutableTransaction UpdateTx(int type, const COutPoint& input)
{
    CMutableTransaction tx;
    tx.nVersion = 3;
    tx.nType = type;
    tx.vin.emplace_back(input);
    tx.vout.emplace_back(3, Payout(26));
    return tx;
}

CMutableTransaction ServiceUpdate(const Consensus::Params& params, CProUpServTx ptx,
                                  const COutPoint& input, const CBLSSecretKey& signer)
{
    auto tx = UpdateTx(TRANSACTION_PROVIDER_UPDATE_SERVICE, input);
    ptx.inputsHash = CalcTxInputsHash(tx);
    ptx.sig = signer.Sign(S::UpdateSigningHash(params, ptx));
    SetTxPayload(tx, ptx);
    return tx;
}

CMutableTransaction RegistrarUpdate(const Consensus::Params& params, CProUpRegTx ptx,
                                    const COutPoint& input, const CKey& signer)
{
    auto tx = UpdateTx(TRANSACTION_PROVIDER_UPDATE_REGISTRAR, input);
    ptx.inputsHash = CalcTxInputsHash(tx);
    BOOST_REQUIRE(CHashSigner::SignHash(S::UpdateSigningHash(params, ptx), signer, ptx.vchSig));
    SetTxPayload(tx, ptx);
    return tx;
}

CMutableTransaction RevokeUpdate(const Consensus::Params& params, CProUpRevTx ptx,
                                 const COutPoint& input, const CBLSSecretKey& signer)
{
    auto tx = UpdateTx(TRANSACTION_PROVIDER_UPDATE_REVOKE, input);
    ptx.inputsHash = CalcTxInputsHash(tx);
    ptx.sig = signer.Sign(S::UpdateSigningHash(params, ptx));
    SetTxPayload(tx, ptx);
    return tx;
}

bool UpdateValid(Fixture& f, const CMutableTransaction& tx, S::CandidateUpdate& update,
                 bool listAuth = true, bool coinsAuth = true)
{
    CValidationState state;
    return S::CheckCandidateUpdate(f.params, f.index, f.list, f.coins, listAuth,
                                   coinsAuth, CTransaction(tx), update, state);
}

struct StateTempDir {
    const fs::path path{fs::temp_directory_path() / fs::unique_path("abyte-state-%%%%%%%%-%%%%%%%%")};
    StateTempDir() { BOOST_REQUIRE(fs::create_directory(path)); }
    ~StateTempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
};

void StateIndex(CBlockIndex& index, const uint256& hash, int height, CBlockIndex* prev)
{
    index.phashBlock = &hash;
    index.nHeight = height;
    index.pprev = prev;
}

CBlock StoredBlock(CEvoDB& db, const Consensus::Params& params, const CBlockIndex& parent,
                   const CCoinsView& coins, const std::vector<CMutableTransaction>& txs,
                   CAmount fees, uint32_t nonce)
{
    D::StoredState stored;
    BOOST_REQUIRE(D::ReadTip(db, parent, coins, true, stored));
    P::ParentContext context;
    BOOST_REQUIRE(context.Load(db, parent, stored.list, coins, true, true));
    CMutableTransaction cb;
    CValidationState state;
    BOOST_REQUIRE(P::BuildCandidateCoinbase(params, context, fees, 0, Payout(41), cb, state));
    CBlock block;
    block.nVersion = 4;
    block.hashPrevBlock = parent.GetBlockHash();
    block.nTime = A::DEVELOPMENT_GENESIS_TIME + (parent.nHeight + 1) * 120;
    block.nBits = 0x20001fff;
    block.nNonce = nonce;
    block.vtx.push_back(MakeTransactionRef(cb));
    for (const auto& tx : txs) block.vtx.push_back(MakeTransactionRef(tx));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    return block;
}

// Synthetic before/after UTXO views: tests storage mechanics, not actual
// chain acceptance. No fixture is mined or advertised as a valid live block.
void FixtureApply(const CBlock& block, int height, CCoinsViewCache& view)
{
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const auto& tx = *block.vtx[i];
        if (i != 0) {
            for (const auto& in : tx.vin) BOOST_REQUIRE(view.SpendCoin(in.prevout));
        }
        for (size_t n = 0; n < tx.vout.size(); ++n)
            view.AddCoin(COutPoint(tx.GetHash(), n), Coin(tx.vout[n], height, i == 0), false);
    }
    view.SetBestBlock(block.GetHash());
}

bool StageState(CEvoDB& db, const Consensus::Params& params, const CBlockIndex& index,
                const CBlock& block, const CCoinsView& before, const CCoinsView& after,
                D::StoredState& out, CAmount fees = 0, bool valid = true,
                bool justCheck = false, bool authenticated = true)
{
    CValidationState state;
    return D::StageCandidate(db, params, index, block, before, after, authenticated,
                            valid, justCheck, fees, 0, out, state);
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

BOOST_AUTO_TEST_CASE(service_update_authorization_and_ordinary_fees)
{
    Fixture f(8799);
    f.SeedHistory();
    CKey collateral;
    collateral.MakeNewKey(true);
    CBLSSecretKey op, wrongOp;
    wrongOp.MakeNewKey();
    f.AddOldNode(collateral, nullptr, &op);
    const auto id = uint256S("b2");
    const auto input = f.Fund("d1");
    CProUpServTx service;
    service.proTxHash = id;
    service.addr = LookupNumeric("192.0.2.11", 17420);
    const auto tx = ServiceUpdate(f.params, service, input, op);
    S::CandidateUpdate update;
    BOOST_REQUIRE(UpdateValid(f, tx, update));
    BOOST_REQUIRE(update.updated);
    BOOST_CHECK(update.node == id);
    BOOST_CHECK(update.updated->addr == service.addr);
    BOOST_CHECK_EQUAL(update.updated->nRegisteredHeight, 8750);
    BOOST_CHECK_EQUAL(f.Fee(tx), 7);
    BOOST_CHECK(!UpdateValid(f, tx, update, false, true));
    BOOST_CHECK(!update.updated);
    BOOST_CHECK(!UpdateValid(f, tx, update, true, false));
    f.coins.SetBestBlock(uint256S("ee"));
    BOOST_CHECK(!UpdateValid(f, tx, update));
    f.coins.SetBestBlock(f.parentHash);
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, service, input, wrongOp), update));
    auto other = f.params;
    other.hashGenesisBlock = uint256S("ee");
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(other, service, input, op), update));
    CProUpServTx altered;
    BOOST_REQUIRE(GetTxPayload(tx, altered));
    altered.addr = LookupNumeric("192.0.2.15", 17420);
    auto bad = tx;
    SetTxPayload(bad, altered);
    BOOST_CHECK(!UpdateValid(f, bad, update));
    BOOST_REQUIRE(GetTxPayload(tx, altered));
    altered.sig = op.Sign(::SerializeHash(altered));
    SetTxPayload(bad, altered);
    BOOST_CHECK(!UpdateValid(f, bad, update));
    bad = tx;
    bad.vin[0].prevout = COutPoint(uint256S("d2"), 0);
    BOOST_CHECK(!UpdateValid(f, bad, update));
    altered = service;
    altered.scriptOperatorPayout = Payout(77);
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, altered, input, op), update));
    altered = service;
    altered.addr = CService();
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, altered, input, op), update));

    CDeterministicMNList next;
    S::ValidatedReward reward{};
    CValidationState state;
    const auto block = f.Block({tx}, f.Fee(tx));
    BOOST_REQUIRE(f.Transition(block, 7, next, reward, state));
    BOOST_CHECK(next.GetMN(id)->pdmnState->addr == service.addr);
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nLastPaidHeight, 8800);
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nPoSeRevivedHeight, -1);
    BOOST_CHECK(f.list.GetMN(id)->pdmnState->addr != service.addr);
    BOOST_CHECK(reward.paidNode == S::HashBytes(id));
    BOOST_CHECK(!f.db.Exists(S::RewardRecordKey(block.GetHash())));
}

BOOST_AUTO_TEST_CASE(registrar_key_rotation_and_later_service_revival)
{
    Fixture f(8799);
    f.SeedHistory();
    CKey collateral, owner, wrongOwner, voting;
    collateral.MakeNewKey(true);
    wrongOwner.MakeNewKey(true);
    voting.MakeNewKey(true);
    CBLSSecretKey oldOp, newOp;
    newOp.MakeNewKey();
    const auto out = f.AddOldNode(collateral, &owner, &oldOp);
    const auto id = uint256S("b2");
    const auto input = f.Fund("d3");
    CProUpRegTx registrar;
    registrar.proTxHash = id;
    registrar.pubKeyOperator = newOp.GetPublicKey();
    registrar.keyIDVoting = voting.GetPubKey().GetID();
    registrar.scriptPayout = Payout(30);
    S::CandidateUpdate update;
    BOOST_CHECK(!UpdateValid(f, RegistrarUpdate(f.params, registrar, input, wrongOwner), update));
    auto invalid = registrar;
    invalid.scriptPayout = GetScriptForDestination(owner.GetPubKey().GetID());
    BOOST_CHECK(!UpdateValid(f, RegistrarUpdate(f.params, invalid, input, owner), update));
    invalid = registrar;
    invalid.keyIDVoting = collateral.GetPubKey().GetID();
    BOOST_CHECK(!UpdateValid(f, RegistrarUpdate(f.params, invalid, input, owner), update));
    invalid = registrar;
    invalid.pubKeyOperator = CBLSPublicKey();
    BOOST_CHECK(!UpdateValid(f, RegistrarUpdate(f.params, invalid, input, owner), update));
    const auto tx = RegistrarUpdate(f.params, registrar, input, owner);
    BOOST_REQUIRE(UpdateValid(f, tx, update));
    const auto block = f.Block({tx}, f.Fee(tx));
    BOOST_REQUIRE_EQUAL(block.vtx[0]->vout.size(), 4U);
    BOOST_CHECK(block.vtx[0]->vout.back().scriptPubKey == Payout(20));
    CDeterministicMNList next;
    S::ValidatedReward reward{};
    CValidationState state;
    BOOST_REQUIRE(f.Transition(block, 7, next, reward, state));
    const auto rotated = next.GetMN(id);
    BOOST_REQUIRE(rotated);
    BOOST_CHECK(rotated->pdmnState->pubKeyOperator.Get() == newOp.GetPublicKey());
    BOOST_CHECK(rotated->pdmnState->keyIDVoting == registrar.keyIDVoting);
    BOOST_CHECK(rotated->pdmnState->scriptPayout == registrar.scriptPayout);
    BOOST_CHECK(rotated->pdmnState->addr == CService());
    BOOST_CHECK_EQUAL(rotated->pdmnState->nPoSeBanHeight, 8800);
    BOOST_CHECK_EQUAL(rotated->pdmnState->nRegisteredHeight, 8750);
    BOOST_CHECK(rotated->collateralOutpoint == out);
    BOOST_CHECK_EQUAL(rotated->pdmnState->nLastPaidHeight, 8800);
    f.Advance(block, next, reward);

    CProUpServTx service;
    service.proTxHash = id;
    service.addr = LookupNumeric("192.0.2.11", 17420);
    const auto second = f.Fund("d4");
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, service, second, oldOp), update));
    const auto revive = ServiceUpdate(f.params, service, second, newOp);
    BOOST_REQUIRE(UpdateValid(f, revive, update));
    const auto outage = f.Block({revive}, f.Fee(revive));
    BOOST_REQUIRE_EQUAL(outage.vtx[0]->vout.size(), 3U);
    BOOST_CHECK_EQUAL(outage.vtx[0]->vout[0].nValue, 1800 * A::COIN + 7);
    CValidationState revived;
    BOOST_REQUIRE(f.Transition(outage, 7, next, reward, revived));
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nPoSeBanHeight, -1);
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nPoSeRevivedHeight, 8801);
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nLastPaidHeight, 8800);
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 8800);
    BOOST_CHECK(reward.paidNode == S::Hash{});
    f.Advance(outage, next, reward);
    const auto restored = f.Block({}, 0);
    BOOST_REQUIRE_EQUAL(restored.vtx[0]->vout.size(), 4U);
    BOOST_CHECK(restored.vtx[0]->vout.back().scriptPubKey == registrar.scriptPayout);
    BOOST_CHECK_EQUAL(restored.vtx[0]->vout.back().nValue, 900 * A::COIN);
    CValidationState paid;
    BOOST_REQUIRE(f.Transition(restored, 0, next, reward, paid));
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nLastPaidHeight, 8802);
}

BOOST_AUTO_TEST_CASE(revocation_requires_operator_and_owner_recovery)
{
    Fixture f(47199);
    f.SeedHistory();
    CKey collateral, owner;
    collateral.MakeNewKey(true);
    CBLSSecretKey op, newOp;
    newOp.MakeNewKey();
    const auto out = f.AddOldNode(collateral, &owner, &op);
    const auto id = uint256S("b2");
    CProUpRevTx revoke;
    revoke.proTxHash = id;
    revoke.nReason = CProUpRevTx::REASON_COMPROMISED_KEYS;
    const auto input = f.Fund("d5");
    S::CandidateUpdate update;
    BOOST_CHECK(!UpdateValid(f, RevokeUpdate(f.params, revoke, input, newOp), update));
    auto bad = revoke;
    bad.nReason = CProUpRevTx::REASON_LAST + 1;
    BOOST_CHECK(!UpdateValid(f, RevokeUpdate(f.params, bad, input, op), update));
    const auto tx = RevokeUpdate(f.params, revoke, input, op);
    BOOST_REQUIRE(UpdateValid(f, tx, update));
    BOOST_REQUIRE(update.updated);
    const auto block = f.Block({tx}, f.Fee(tx));
    CDeterministicMNList next;
    S::ValidatedReward reward{};
    CValidationState state;
    BOOST_REQUIRE(f.Transition(block, 7, next, reward, state));
    const auto revoked = next.GetMN(id);
    BOOST_REQUIRE(revoked);
    BOOST_CHECK(!revoked->pdmnState->pubKeyOperator.Get().IsValid());
    BOOST_CHECK(revoked->pdmnState->addr == CService());
    BOOST_CHECK_EQUAL(revoked->pdmnState->nPoSeBanHeight, 47200);
    BOOST_CHECK_EQUAL(revoked->pdmnState->nRevocationReason, revoke.nReason);
    BOOST_CHECK(revoked->collateralOutpoint == out);
    BOOST_CHECK(f.coins.HaveCoin(out));
    f.Advance(block, next, reward);

    CProUpServTx service;
    service.proTxHash = id;
    service.addr = LookupNumeric("192.0.2.11", 17420);
    const auto input2 = f.Fund("d6");
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, service, input2, op), update));
    BOOST_CHECK(!UpdateValid(f, RevokeUpdate(f.params, revoke, input2, op), update));
    CProUpRegTx recovery;
    recovery.proTxHash = id;
    recovery.pubKeyOperator = newOp.GetPublicKey();
    recovery.keyIDVoting = owner.GetPubKey().GetID();
    recovery.scriptPayout = Payout(31);
    const auto recover = RegistrarUpdate(f.params, recovery, input2, owner);
    const auto recoveryBlock = f.Block({recover}, f.Fee(recover));
    CValidationState recovered;
    BOOST_REQUIRE(f.Transition(recoveryBlock, 7, next, reward, recovered));
    BOOST_CHECK_EQUAL(next.GetMN(id)->pdmnState->nPoSeBanHeight, 47200);
    f.Advance(recoveryBlock, next, reward);
    const auto input3 = f.Fund("d7");
    const auto revive = ServiceUpdate(f.params, service, input3, newOp);
    const auto reviveBlock = f.Block({revive}, f.Fee(revive));
    CValidationState revived;
    BOOST_REQUIRE(f.Transition(reviveBlock, 7, next, reward, revived));
    const auto& st = *next.GetMN(id)->pdmnState;
    BOOST_CHECK_EQUAL(st.nPoSeBanHeight, -1);
    BOOST_CHECK_EQUAL(st.nPoSeRevivedHeight, 47202);
    BOOST_CHECK_EQUAL(st.nRegisteredHeight, 47150);
    BOOST_CHECK_EQUAL(st.nCollateralAmount, 100000 * A::COIN);
    BOOST_CHECK(S::CollateralPayable(68799, st.nRegisteredHeight, st.nCollateralAmount));
    BOOST_CHECK(!S::CollateralPayable(68800, st.nRegisteredHeight, st.nCollateralAmount));
}

BOOST_AUTO_TEST_CASE(update_conflicts_and_expired_collateral)
{
    Fixture f(8799);
    f.SeedHistory();
    CKey collateral, owner, collateral2;
    collateral.MakeNewKey(true);
    collateral2.MakeNewKey(true);
    CBLSSecretKey op, op2;
    const auto out = f.AddOldNode(collateral, &owner, &op);
    f.AddOldNode(collateral2, nullptr, &op2, -1, true);
    const auto id = uint256S("b2");
    const auto input = f.Fund("d8"), input2 = f.Fund("d9");
    CProUpServTx service;
    service.proTxHash = id;
    service.addr = LookupNumeric("192.0.2.12", 17420);
    S::CandidateUpdate update;
    BOOST_CHECK(!UpdateValid(f, ServiceUpdate(f.params, service, input, op), update));
    CProUpRegTx registrar;
    registrar.proTxHash = id;
    registrar.pubKeyOperator = op2.GetPublicKey();
    registrar.keyIDVoting = owner.GetPubKey().GetID();
    registrar.scriptPayout = Payout(32);
    BOOST_CHECK(!UpdateValid(f, RegistrarUpdate(f.params, registrar, input, owner), update));
    service.addr = LookupNumeric("192.0.2.11", 17420);
    const auto tx = ServiceUpdate(f.params, service, input, op);
    auto service2 = service;
    service2.proTxHash = uint256S("b4");
    const auto tx2 = ServiceUpdate(f.params, service2, input2, op2);
    CDeterministicMNList next;
    S::ValidatedReward reward{};
    const auto reject = [&](const std::vector<CMutableTransaction>& txs, CAmount fees, const std::string& reason) {
        CValidationState state;
        BOOST_CHECK(!f.Transition(f.Block(txs, fees), fees, next, reward, state));
        BOOST_CHECK_EQUAL(state.GetRejectReason(), reason);
        BOOST_CHECK_EQUAL(next.GetHeight(), -1);
        BOOST_CHECK(reward.record.block == S::Hash{});
    };
    reject({tx, tx2}, 14, "bad-abyte-update-duplicate-service");
    const auto again = ServiceUpdate(f.params, service, input2, op);
    reject({tx, again}, 14, "bad-abyte-update-conflict");
    const auto spend = Spend(out, 100000 * A::COIN - 1);
    reject({tx, spend}, 8, "bad-abyte-update-conflict");
    const auto replacement = Registration(Payload(out), input2, 3, Payout(26), f.params, &collateral);
    reject({tx, replacement}, 14, "bad-abyte-collateral-conflict");
    reject({replacement, tx}, 14, "bad-abyte-update-conflict");
    BOOST_CHECK_EQUAL(f.list.GetAllMNsCount(), 2U);

    // An expired tier may be administratively updated or revoked, but
    // neither a service change nor a key change can reset its expiry.
    Fixture expired(68799);
    expired.SeedHistory();
    CBLSSecretKey expiredOp;
    expired.AddOldNode(collateral, nullptr, &expiredOp, 47150);
    const auto old = expired.list.GetMN(id);
    auto banned = std::make_shared<CDeterministicMNState>(*old->pdmnState);
    banned->nPoSeBanHeight = 68000;
    expired.list.UpdateMN(id, banned);
    const auto revive = ServiceUpdate(expired.params, service, expired.Fund("da"), expiredOp);
    const auto block = expired.Block({revive}, expired.Fee(revive));
    BOOST_REQUIRE_EQUAL(block.vtx[0]->vout.size(), 3U);
    CValidationState state;
    BOOST_REQUIRE(expired.Transition(block, 7, next, reward, state));
    const auto& st = *next.GetMN(id)->pdmnState;
    BOOST_CHECK_EQUAL(st.nPoSeBanHeight, -1);
    BOOST_CHECK_EQUAL(st.nPoSeRevivedHeight, 68800);
    BOOST_CHECK_EQUAL(st.nRegisteredHeight, 47150);
    BOOST_CHECK(!S::CollateralPayable(68801, st.nRegisteredHeight, st.nCollateralAmount));
    BOOST_CHECK(reward.paidNode == S::Hash{});
    BOOST_CHECK_EQUAL(reward.record.firstPaidHeight, 0);
}

BOOST_AUTO_TEST_CASE(persistent_genesis_and_atomic_candidate_rollback)
{
    CEvoDB db(1 << 20, true, true);
    const auto params = FixtureParams();
    const auto genesisHash = params.hashGenesisBlock;
    CBlockIndex genesis;
    StateIndex(genesis, genesisHash, 0, nullptr);
    CCoinsView base;
    CCoinsViewCache before(&base);
    before.SetBestBlock(genesisHash);
    D::StoredState stored;
    BOOST_CHECK(!D::ReadTip(db, genesis, before, true, stored));
    {
        auto txn = db.BeginTransaction();
        BOOST_CHECK(!D::StageGenesis(db, params, genesis, before, false));
        BOOST_REQUIRE(D::StageGenesis(db, params, genesis, before, true));
        BOOST_CHECK(D::ReadTip(db, genesis, before, true, stored));
        txn->Rollback();
    }
    BOOST_CHECK(!db.Exists(D::TipKey()));
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(D::StageGenesis(db, params, genesis, before, true));
        txn->Commit();
    }
    BOOST_REQUIRE(db.CommitRootTransaction());
    BOOST_REQUIRE(D::ReadTip(db, genesis, before, true, stored));
    BOOST_CHECK(stored.list.GetAllMNsCount() == 0);
    const auto block = StoredBlock(db, params, genesis, before, {}, 0, 1);
    const auto hash = block.GetHash();
    CBlockIndex first;
    StateIndex(first, hash, 1, &genesis);
    CCoinsViewCache after(static_cast<CCoinsView*>(&before));
    FixtureApply(block, 1, after);
    {
        auto txn = db.BeginTransaction();
        BOOST_CHECK(!StageState(db, params, first, block, before, after, stored, 0, false));
        BOOST_CHECK(!StageState(db, params, first, block, before, after, stored, 0, true, false, false));
        BOOST_CHECK(!StageState(db, params, first, block, before, before, stored));
        BOOST_REQUIRE(StageState(db, params, first, block, before, after, stored, 0, true, true));
        BOOST_CHECK(!db.Exists(D::StateKey(hash)));
        BOOST_CHECK(!db.Exists(S::RewardRecordKey(hash)));
        BOOST_CHECK(D::ReadTip(db, genesis, before, true, stored));
        BOOST_REQUIRE(StageState(db, params, first, block, before, after, stored));
        BOOST_CHECK(db.Exists(D::StateKey(hash)));
        BOOST_CHECK(db.Exists(S::RewardRecordKey(hash)));
        BOOST_CHECK(D::ReadTip(db, first, after, true, stored));
        txn->Rollback();
    }
    BOOST_CHECK(!db.Exists(D::StateKey(hash)));
    BOOST_CHECK(!db.Exists(S::RewardRecordKey(hash)));
    BOOST_CHECK(!D::ReadState(db, first, stored));
    BOOST_CHECK(D::ReadTip(db, genesis, before, true, stored));
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(StageState(db, params, first, block, before, after, stored));
        txn->Commit();
    }
    BOOST_REQUIRE(db.CommitRootTransaction());
    BOOST_CHECK(D::AuditAncestry(db, first));
    BOOST_CHECK(D::ReadTip(db, first, after, true, stored));
    BOOST_CHECK(!D::ReadTip(db, genesis, before, true, stored));
}

BOOST_AUTO_TEST_CASE(persistent_disk_reopen_and_branch_switch)
{
    StateTempDir temp;
    const auto path = temp.path / "evodb";
    const auto params = FixtureParams();
    const auto genesisHash = params.hashGenesisBlock;
    CBlockIndex genesis, first, sibling, registered;
    StateIndex(genesis, genesisHash, 0, nullptr);
    CCoinsView base;
    CCoinsViewCache genesisCoins(&base);
    genesisCoins.SetBestBlock(genesisHash);
    CCoinsViewCache firstCoins(static_cast<CCoinsView*>(&genesisCoins));
    CCoinsViewCache siblingCoins(static_cast<CCoinsView*>(&genesisCoins));
    CCoinsViewCache registeredCoins(static_cast<CCoinsView*>(&firstCoins));
    CBlock firstBlock, siblingBlock, regBlock;
    uint256 firstHash, siblingHash, regHash, savedDigest, nodeId;
    COutPoint collateral;
    D::StoredState stored;
    {
        CEvoDB db(path, 1 << 20, false, true);
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(D::StageGenesis(db, params, genesis, genesisCoins, true));
            txn->Commit();
        }
        firstBlock = StoredBlock(db, params, genesis, genesisCoins, {}, 0, 1);
        siblingBlock = StoredBlock(db, params, genesis, genesisCoins, {}, 0, 2);
        firstHash = firstBlock.GetHash();
        siblingHash = siblingBlock.GetHash();
        StateIndex(first, firstHash, 1, &genesis);
        StateIndex(sibling, siblingHash, 1, &genesis);
        FixtureApply(firstBlock, 1, firstCoins);
        FixtureApply(siblingBlock, 1, siblingCoins);
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(StageState(db, params, first, firstBlock, genesisCoins, firstCoins, stored));
            txn->Commit();
        }
        // Test-only funding, deliberately not claiming a real mined supply.
        const COutPoint funding(uint256S("e1"), 0);
        const auto amount = A::RequiredCollateral(2);
        firstCoins.AddCoin(funding, Coin(CTxOut(amount + 7, Payout(42)), 1, false), false);
        CKey key;
        key.MakeNewKey(true);
        const auto reg = Registration(Payload(COutPoint(uint256(), 0)), funding, amount,
            GetScriptForDestination(key.GetPubKey().GetID()), params);
        CAmount fee = 0, special = 0;
        CValidationState inputState;
        BOOST_REQUIRE(Consensus::CheckTxInputs(CTransaction(reg), inputState, firstCoins,
            2, fee, special, true, params));
        BOOST_CHECK_EQUAL(fee, 7);
        BOOST_CHECK_EQUAL(special, 0);
        nodeId = reg.GetHash();
        collateral = COutPoint(nodeId, 0);
        regBlock = StoredBlock(db, params, first, firstCoins, {reg}, fee, 3);
        regHash = regBlock.GetHash();
        StateIndex(registered, regHash, 2, &first);
        FixtureApply(regBlock, 2, registeredCoins);
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(StageState(db, params, registered, regBlock, firstCoins, registeredCoins, stored, fee));
            txn->Commit();
        }
        savedDigest = stored.digest;
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    // Close and reopen a real LevelDB directory, not an in-memory DB.
    {
        CEvoDB db(path, 1 << 20, false, false);
        BOOST_REQUIRE(D::ReadTip(db, registered, registeredCoins, true, stored));
        BOOST_CHECK(stored.digest == savedDigest);
        BOOST_CHECK(D::AuditAncestry(db, registered));
        const auto node = stored.list.GetMN(nodeId);
        BOOST_REQUIRE(node);
        BOOST_CHECK(node->collateralOutpoint == collateral);
        BOOST_CHECK_EQUAL(node->pdmnState->nCollateralAmount, 100000 * A::COIN);
        BOOST_CHECK_EQUAL(node->pdmnState->nRegisteredHeight, 2);
        BOOST_CHECK_EQUAL(stored.reward.record.firstPaidHeight, 0);
        {
            auto txn = db.BeginTransaction();
            BOOST_CHECK(!D::StageDisconnect(db, params, registered, genesisCoins, true));
            BOOST_REQUIRE(D::StageDisconnect(db, params, registered, firstCoins, true));
            BOOST_REQUIRE(D::StageDisconnect(db, params, first, genesisCoins, true));
            BOOST_REQUIRE(StageState(db, params, sibling, siblingBlock, genesisCoins, siblingCoins, stored));
            BOOST_CHECK(D::ReadTip(db, sibling, siblingCoins, true, stored));
            BOOST_CHECK(D::ReadState(db, registered, stored));
            BOOST_CHECK(stored.digest == savedDigest);
            txn->Rollback();
        }
        BOOST_CHECK(D::ReadTip(db, registered, registeredCoins, true, stored));
        BOOST_CHECK(!db.Exists(D::StateKey(siblingHash)));
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(D::StageDisconnect(db, params, registered, firstCoins, true));
            BOOST_REQUIRE(D::StageDisconnect(db, params, first, genesisCoins, true));
            BOOST_REQUIRE(StageState(db, params, sibling, siblingBlock, genesisCoins, siblingCoins, stored));
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
        BOOST_REQUIRE(D::ReadTip(db, sibling, siblingCoins, true, stored));
        BOOST_CHECK(!D::ReadTip(db, registered, registeredCoins, true, stored));
        {
            auto txn = db.BeginTransaction();
            BOOST_REQUIRE(D::StageDisconnect(db, params, sibling, genesisCoins, true));
            BOOST_REQUIRE(StageState(db, params, first, firstBlock, genesisCoins, firstCoins, stored));
            BOOST_REQUIRE(StageState(db, params, registered, regBlock, firstCoins, registeredCoins, stored, 7));
            BOOST_CHECK(stored.digest == savedDigest);
            txn->Commit();
        }
        BOOST_REQUIRE(db.CommitRootTransaction());
    }
    {
        CEvoDB db(path, 1 << 20, false, false);
        BOOST_CHECK(D::ReadTip(db, registered, registeredCoins, true, stored));
        BOOST_CHECK(D::AuditAncestry(db, registered));
        BOOST_CHECK(D::ReadState(db, sibling, stored));
        BOOST_CHECK_EQUAL(stored.list.GetAllMNsCount(), 0U);
        CCoinsViewCache wrong(static_cast<CCoinsView*>(&registeredCoins));
        BOOST_REQUIRE(wrong.SpendCoin(collateral));
        wrong.SetBestBlock(regHash);
        BOOST_CHECK(!D::ReadTip(db, registered, wrong, true, stored));
    }
}

BOOST_AUTO_TEST_CASE(persistent_missing_corrupt_and_noncanonical_records)
{
    CEvoDB db(1 << 20, true, true);
    const auto params = FixtureParams();
    const auto genesisHash = params.hashGenesisBlock;
    CBlockIndex genesis, first, second, third;
    StateIndex(genesis, genesisHash, 0, nullptr);
    CCoinsView base;
    CCoinsViewCache g(&base);
    g.SetBestBlock(genesisHash);
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(D::StageGenesis(db, params, genesis, g, true));
        txn->Commit();
    }
    const auto b1 = StoredBlock(db, params, genesis, g, {}, 0, 1);
    const auto h1 = b1.GetHash();
    StateIndex(first, h1, 1, &genesis);
    CCoinsViewCache c1(static_cast<CCoinsView*>(&g));
    FixtureApply(b1, 1, c1);
    D::StoredState stored;
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(StageState(db, params, first, b1, g, c1, stored));
        txn->Commit();
    }
    const auto b2 = StoredBlock(db, params, first, c1, {}, 0, 2);
    const auto h2 = b2.GetHash();
    StateIndex(second, h2, 2, &first);
    CCoinsViewCache c2(static_cast<CCoinsView*>(&c1));
    FixtureApply(b2, 2, c2);
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(StageState(db, params, second, b2, c1, c2, stored));
        txn->Commit();
    }
    const auto b3 = StoredBlock(db, params, second, c2, {}, 0, 3);
    const auto h3 = b3.GetHash();
    StateIndex(third, h3, 3, &second);
    CCoinsViewCache c3(static_cast<CCoinsView*>(&c2));
    FixtureApply(b3, 3, c3);
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(StageState(db, params, third, b3, c2, c3, stored));
        txn->Commit();
    }
    BOOST_REQUIRE(db.CommitRootTransaction());
    BOOST_REQUIRE(D::AuditAncestry(db, third));
    D::DiskEnvelope original;
    BOOST_REQUIRE(db.Read(D::StateKey(h3), original));
    {
        auto txn = db.BeginTransaction();
        auto bad = original;
        bad.payload.back() ^= 1;
        db.Write(D::StateKey(h3), bad);
        BOOST_CHECK(!D::ReadTip(db, third, c3, true, stored));
        bad = original;
        bad.payload.push_back(0);
        bad.digest = ::Hash(bad.payload.begin(), bad.payload.end());
        db.Write(D::StateKey(h3), bad);
        BOOST_CHECK(!D::ReadState(db, third, stored));
        bad = original;
        bad.payload[0] = 99;
        bad.digest = ::Hash(bad.payload.begin(), bad.payload.end());
        db.Write(D::StateKey(h3), bad);
        BOOST_CHECK(!D::ReadState(db, third, stored));
        txn->Rollback();
    }
    {
        auto txn = db.BeginTransaction();
        db.Erase(S::RewardRecordKey(h3));
        BOOST_CHECK(!D::ReadState(db, third, stored));
        txn->Rollback();
    }
    {
        auto txn = db.BeginTransaction();
        db.Erase(D::StateKey(h1));
        BOOST_CHECK(!D::AuditAncestry(db, third));
        BOOST_CHECK(!D::ReadState(db, second, stored));
        txn->Rollback();
    }
    {
        auto txn = db.BeginTransaction();
        db.Erase(D::StateKey(h2));
        BOOST_CHECK(!D::ReadState(db, third, stored));
        BOOST_CHECK(!D::StageDisconnect(db, params, third, c2, true));
        txn->Rollback();
    }
    BOOST_CHECK(D::ReadTip(db, third, c3, true, stored));
    BOOST_CHECK(D::AuditAncestry(db, third));
}

BOOST_AUTO_TEST_CASE(collateral_schedule_rpc)
{
    // Call the actual registered command dispatcher using the same argument
    // conversion as the CLI. BasicTestingSetup uses inherited chain params;
    // the preview must never silently read that chain's height as ABYTE.
    auto dispatch = [](const std::vector<std::string>& args) {
        JSONRPCRequest request;
        request.strMethod = "smartnode";
        request.params = RPCConvertValues("smartnode", args);
        return smartnode(request);
    };
    auto call = [&](const std::vector<std::string>& args) {
        try {
            return dispatch(args);
        } catch (const UniValue& error) {
            // Boost otherwise reports a thrown JSON-RPC error as "unknown type".
            throw std::runtime_error("Unexpected smartnode info RPC error: " + error.write());
        }
    };
    auto reject = [&](const std::vector<std::string>& args) {
        try {
            dispatch(args);
            BOOST_ERROR("Expected invalid smartnode info parameters");
        } catch (const UniValue& error) {
            BOOST_CHECK_EQUAL(error["code"].get_int(), RPC_INVALID_PARAMETER);
            BOOST_CHECK(!error["message"].get_str().empty());
        }
    };
    auto amount = [](const UniValue& object, const char* key, CAmount expected) {
        BOOST_CHECK_EQUAL(object[key].write(), ValueFromAmount(expected).write());
    };
    const auto schedule = call({"info"});
    BOOST_CHECK_EQUAL(schedule["network"].get_str(), "AustraByte");
    BOOST_CHECK_EQUAL(schedule["ticker"].get_str(), "ABYTE");
    BOOST_CHECK(!schedule["active_chain_is_austrabyte"].get_bool());
    BOOST_CHECK_EQUAL(schedule["height_source"].get_str(), "schedule_only");
    BOOST_CHECK(schedule["height"].isNull());
    BOOST_CHECK(schedule["current"].isNull());
    BOOST_CHECK(schedule["next"].isNull());
    BOOST_CHECK_EQUAL(schedule["schedule"].size(), 7U);
    BOOST_CHECK_EQUAL(schedule["smartnode_payment_start_height"].get_int64(), 8800);
    BOOST_CHECK_EQUAL(schedule["grace_blocks"].get_int64(), 21600);
    BOOST_CHECK_EQUAL(schedule["collateral_confirmations"].get_int64(), 50);
    reject({"info", "current", "collateral"});
    reject({"info", "next", "collateral"});
    const auto max = call({"info", "max", "collateral"});
    amount(max["max"], "amount", 1800000 * A::COIN);
    BOOST_CHECK_EQUAL(max["max"]["registration_from_height"].get_int64(), 188200);
    BOOST_CHECK_EQUAL(max["max"]["previous_tier_expires_at_height"].get_int64(), 209800);
    BOOST_CHECK(max["max"]["existing_collateral_expires_at_height"].isNull());

    const int64_t starts[] = {0, 47200, 65200, 86200, 113200, 147200, 188200};
    const int64_t deadlines[] = {68800, 86800, 107800, 134800, 168800, 209800};
    const int64_t amounts[] = {100000, 200000, 350000, 500000, 800000, 1200000, 1800000};
    for (int tier = 0; tier <= A::COLLATERAL_UPGRADES; ++tier) {
        const auto& row = schedule["schedule"][tier];
        amount(row, "amount", amounts[tier] * A::COIN);
        BOOST_CHECK_EQUAL(row["registration_from_height"].get_int64(), starts[tier]);
        if (tier == 0) BOOST_CHECK(row["previous_tier_expires_at_height"].isNull());
        else BOOST_CHECK_EQUAL(row["previous_tier_expires_at_height"].get_int64(), deadlines[tier - 1]);
        if (tier == A::COLLATERAL_UPGRADES) BOOST_CHECK(row["existing_collateral_expires_at_height"].isNull());
        else BOOST_CHECK_EQUAL(row["existing_collateral_expires_at_height"].get_int64(), deadlines[tier]);
        const auto at = call({"info", "current", "collateral", std::to_string(starts[tier])});
        BOOST_CHECK_EQUAL(at["height_source"].get_str(), "explicit_height_preview");
        BOOST_CHECK_EQUAL(at["height"].get_int64(), starts[tier]);
        amount(at["current"], "amount", amounts[tier] * A::COIN);
        if (tier == 0) continue;
        const auto before = call({"info", "current", "collateral", std::to_string(starts[tier] - 1)});
        amount(before["current"], "amount", amounts[tier - 1] * A::COIN);
        amount(before, "next_block_registration_amount", amounts[tier] * A::COIN);
        const auto next = call({"info", "next", "collateral", std::to_string(starts[tier] - 1)});
        amount(next["next"], "amount", amounts[tier] * A::COIN);
        BOOST_CHECK_EQUAL(next["next"]["registration_from_height"].get_int64(), starts[tier]);
        BOOST_CHECK_EQUAL(next["next"]["previous_tier_expires_at_height"].get_int64(), deadlines[tier - 1]);
        const auto expiring = call({"info", std::to_string(deadlines[tier - 1] - 1)});
        BOOST_CHECK_EQUAL(expiring["next_upgrade_deadline"]["height"].get_int64(), deadlines[tier - 1]);
        BOOST_CHECK_EQUAL(expiring["next_upgrade_deadline"]["blocks_remaining"].get_int64(), 1);
        amount(expiring["next_upgrade_deadline"], "expiring_amount", amounts[tier - 1] * A::COIN);
        amount(expiring["next_upgrade_deadline"], "new_registration_amount_at_deadline",
               A::RequiredCollateral(deadlines[tier - 1]));
        const auto expired = call({"info", std::to_string(deadlines[tier - 1])});
        if (tier < A::COLLATERAL_UPGRADES)
            BOOST_CHECK_EQUAL(expired["next_upgrade_deadline"]["height"].get_int64(), deadlines[tier]);
        else BOOST_CHECK(expired["next_upgrade_deadline"].isNull());
        for (unsigned int n = 0; n < expired["nonexpired_collateral_tiers"].size(); ++n)
            BOOST_CHECK(expired["nonexpired_collateral_tiers"][n]["amount"].write() !=
                        ValueFromAmount(amounts[tier - 1] * A::COIN).write());
    }
    const auto overlap = call({"info", "65200"});
    amount(overlap["current"], "amount", 350000 * A::COIN);
    BOOST_CHECK_EQUAL(overlap["nonexpired_collateral_tiers"].size(), 3U);
    BOOST_CHECK_EQUAL(overlap["next_upgrade_deadline"]["height"].get_int64(), 68800);
    amount(overlap["next_upgrade_deadline"], "new_registration_amount_at_deadline", 350000 * A::COIN);
    const auto finalGrace = call({"info", "next collateral", "188200"});
    BOOST_CHECK(finalGrace["next"].isNull());
    BOOST_CHECK_EQUAL(finalGrace["next_upgrade_deadline"]["height"].get_int64(), 209800);
    const auto done = call({"info", "209800"});
    BOOST_CHECK(done["next"].isNull());
    BOOST_CHECK(done["next_upgrade_deadline"].isNull());
    BOOST_CHECK_EQUAL(done["nonexpired_collateral_tiers"].size(), 1U);

    reject({"info", "-1"});
    reject({"info", "2147483648"});
    reject({"info", "1.5"});
    reject({"info", "invalid"});
    reject({"info", "current", "collateral", "0", "extra"});
    // Bare, unquoted selector and split/quoted selector all dispatch to
    // the same implementation; none skips the first argument after "info".
    const auto bare = call({"info", "current", "47200"});
    const auto split = call({"info", "current", "collateral", "47200"});
    const auto quoted = call({"info", "current collateral", "47200"});
    BOOST_CHECK_EQUAL(bare.write(), split.write());
    BOOST_CHECK_EQUAL(split.write(), quoted.write());
    JSONRPCRequest numeric;
    numeric.params.setArray();
    numeric.params.push_back("info");
    numeric.params.push_back(UniValue(68800));
    amount(smartnode(numeric)["current"], "amount", 350000 * A::COIN);
    JSONRPCRequest help;
    help.fHelp = true;
    help.params.setArray();
    help.params.push_back("info");
    BOOST_CHECK_THROW(smartnode(help), std::runtime_error);
}
BOOST_AUTO_TEST_SUITE_END()

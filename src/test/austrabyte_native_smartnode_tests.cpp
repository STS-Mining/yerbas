// Distributed under the MIT software license, see COPYING.
#include "consensus/austrabyte_smartnodes_native.h"
#include "test/test_austrabyte.h"

#include <boost/test/unit_test.hpp>

namespace A = AustrabyteConsensus;
namespace S = AustrabyteConsensus::Smartnodes;

namespace {
class ParentView : public CCoinsView {
public:
    uint256 parentHash;
    explicit ParentView(const uint256& hash) : parentHash(hash) {}
    uint256 GetBestBlock() const override { return parentHash; }
};
void SetupIndex(CBlockIndex& index, const uint256& hash, int height, CBlockIndex* prev)
{
    index.phashBlock = &hash;
    index.nHeight = height;
    index.pprev = prev;
}
}

BOOST_FIXTURE_TEST_SUITE(austrabyte_native_smartnode_tests, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(snapshot_binding_and_authentication)
{
    const uint256 hash = uint256S("01");
    CBlockIndex parent;
    SetupIndex(parent, hash, 8799, nullptr);
    CDeterministicMNList list(hash, parent.nHeight, 0);
    ParentView view(hash);
    S::Snapshot snapshot{};
    BOOST_CHECK(!S::MakeParentSnapshot(parent, list, view, false, true, snapshot));
    BOOST_CHECK(!S::MakeParentSnapshot(parent, list, view, true, false, snapshot));
    BOOST_REQUIRE(S::MakeParentSnapshot(parent, list, view, true, true, snapshot));
    BOOST_CHECK(snapshot.complete && snapshot.nodes.empty());
    BOOST_CHECK(snapshot.parent == S::HashBytes(hash));
    BOOST_CHECK_EQUAL(snapshot.height, 8799);
    view.parentHash = uint256S("02");
    BOOST_CHECK(!S::MakeParentSnapshot(parent, list, view, true, true, snapshot));
    BOOST_CHECK(!snapshot.complete);
    view.parentHash = hash;
    list.SetHeight(8798);
    BOOST_CHECK(!S::MakeParentSnapshot(parent, list, view, true, true, snapshot));
}

BOOST_AUTO_TEST_CASE(history_records_staging_and_rollback)
{
    CEvoDB db(1 << 20, true, true);
    const uint256 genesisHash = uint256S(A::DEVELOPMENT_GENESIS_BLOCK_ID);
    const uint256 firstHash = uint256S("01");
    const uint256 siblingHash = uint256S("02");
    CBlockIndex genesis, first, sibling;
    SetupIndex(genesis, genesisHash, 0, nullptr);
    SetupIndex(first, firstHash, 1, &genesis);
    SetupIndex(sibling, siblingHash, 1, &genesis);
    S::Record parent{}, result{};
    BOOST_REQUIRE(S::ReadRewardRecord(db, genesis, parent));
    BOOST_CHECK_EQUAL(parent.firstPaidHeight, 0);
    BOOST_CHECK(!S::ReadRewardRecord(db, first, result));
    const S::ValidatedReward reward{{S::HashBytes(firstHash), parent.block, 1, 0}, {}};
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(S::StageRewardRecord(db, first, reward));
        BOOST_CHECK(S::ReadRewardRecord(db, first, result));
        txn->Rollback();
    }
    BOOST_CHECK(!S::ReadRewardRecord(db, first, result));
    {
        auto txn = db.BeginTransaction();
        BOOST_REQUIRE(S::StageRewardRecord(db, first, reward));
        BOOST_CHECK(S::StageRewardRecord(db, first, reward));
        BOOST_CHECK(!S::StageRewardRecord(db, sibling, reward));
        const S::ValidatedReward other{{S::HashBytes(siblingHash), parent.block, 1, 0}, {}};
        BOOST_REQUIRE(S::StageRewardRecord(db, sibling, other));
        txn->Commit();
    }
    BOOST_REQUIRE(db.CommitRootTransaction());
    BOOST_REQUIRE(S::ReadRewardRecord(db, first, result));
    BOOST_CHECK(result.block == S::HashBytes(firstHash));
    BOOST_REQUIRE(S::ReadRewardRecord(db, sibling, result));
    BOOST_CHECK(result.block == S::HashBytes(siblingHash));
    {
        auto txn = db.BeginTransaction();
        S::DiskRewardRecord corrupt;
        corrupt.version = 99;
        corrupt.parent = genesisHash;
        corrupt.height = 1;
        db.Write(S::RewardRecordKey(firstHash), corrupt);
        BOOST_CHECK(!S::ReadRewardRecord(db, first, result));
        BOOST_CHECK(!S::StageRewardRecord(db, first, reward));
        txn->Rollback();
    }
    BOOST_CHECK(S::ReadRewardRecord(db, first, result));
}
BOOST_AUTO_TEST_SUITE_END()

// Distributed under the MIT software license, see COPYING.
#include "chainparams.h"
#include "consensus/austrabyte_genesis.h"
#include "pow.h"
#include "streams.h"
#include "test/test_austrabyte.h"
#include "utilstrencodings.h"
#include "version.h"

#include <boost/test/unit_test.hpp>
#include <cstdlib>
#include <iostream>
#include <string>

namespace A = AustrabyteConsensus;

BOOST_FIXTURE_TEST_SUITE(austrabyte_genesis_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(zero_premine_and_independent_serialization)
{
    const CBlock block = A::BuildDevelopmentGenesis(0);
    BOOST_CHECK(block.hashPrevBlock.IsNull());
    BOOST_CHECK_EQUAL(block.nVersion, 4);
    BOOST_CHECK_EQUAL(block.nTime, 1796994000U);
    BOOST_CHECK_EQUAL(block.nBits, 0x20001fffU);
    BOOST_CHECK_EQUAL(block.nNonce, 0U);
    BOOST_REQUIRE_EQUAL(block.vtx.size(), 1U);
    BOOST_CHECK(block.vtx[0]->IsCoinBase());
    BOOST_REQUIRE_EQUAL(block.vtx[0]->vout.size(), 1U);
    BOOST_CHECK_EQUAL(block.vtx[0]->vout[0].nValue, 0);
    BOOST_CHECK(block.vtx[0]->vout[0].scriptPubKey == (CScript() << OP_RETURN));
    BOOST_CHECK(block.vtx[0]->vout[0].scriptPubKey.IsUnspendable());
    BOOST_CHECK_EQUAL(block.hashMerkleRoot.GetHex(),
        "a981a0b52e5e5e500df46c873cbeb7b23c1bc57d2dc8b06a585e802bd09d0349");
    BOOST_CHECK_EQUAL(block.GetHash().GetHex(),
        "04a02d031aed374b3075dbd8cbbd9ce1f9a62dc94ba87d81ab881ff2ba98bad5");
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << block.GetBlockHeader();
    BOOST_CHECK_EQUAL(stream.size(), 80U);
    BOOST_CHECK_EQUAL(HexStr(stream.begin(), stream.end()),
        "040000000000000000000000000000000000000000000000000000000000000000000000"
        "49039dd02b805e586ab0c82d7dc51b3cb2b7be3c876cf40d505e5e2eb5a081a9"
        "d0f31b6bff1f002000000000");

    const auto changed = A::BuildDevelopmentGenesis(1);
    BOOST_CHECK(changed.hashMerkleRoot == block.hashMerkleRoot);
    BOOST_CHECK(changed.GetHash() != block.GetHash());

    const auto original = CreateChainParams(CBaseChainParams::MAIN);
    BOOST_CHECK(original->GenesisBlock().GetHash() != block.GetHash());
    BOOST_CHECK(original->GenesisBlock().hashMerkleRoot != block.hashMerkleRoot);
}

BOOST_AUTO_TEST_CASE(verified_development_genesis)
{
    const auto original = CreateChainParams(CBaseChainParams::MAIN);
    const auto& params = original->GetConsensus();
    const auto oldPow = original->GenesisBlock().ComputeHash();
    BOOST_CHECK_EQUAL(oldPow.GetHex(),
        "000b0c615390bab1a05b70eb8f2a2295ad4d04727455a318bc933b8eaba095ec");
    BOOST_REQUIRE(CheckProofOfWork(oldPow, original->GenesisBlock().nBits, params));

    const CBlock block = A::BuildDevelopmentGenesis();
    BOOST_CHECK_EQUAL(block.nNonce, 4365U);
    BOOST_CHECK_EQUAL(block.GetHash().GetHex(), A::DEVELOPMENT_GENESIS_BLOCK_ID);
    BOOST_CHECK_EQUAL(block.hashMerkleRoot.GetHex(), A::DEVELOPMENT_GENESIS_MERKLE_ROOT);
    const auto proof = block.ComputeHash();
    BOOST_CHECK_EQUAL(proof.GetHex(), A::DEVELOPMENT_GENESIS_POW_HASH);
    BOOST_REQUIRE(CheckProofOfWork(proof, block.nBits, params));
    BOOST_CHECK(block.ComputeHash() == proof);
    BOOST_REQUIRE_EQUAL(block.vtx.size(), 1U);
    BOOST_REQUIRE_EQUAL(block.vtx[0]->vout.size(), 1U);
    BOOST_CHECK_EQUAL(block.vtx[0]->vout[0].nValue, 0);
    BOOST_CHECK(block.vtx[0]->vout[0].scriptPubKey.IsUnspendable());

    const CBlock invalid = A::BuildDevelopmentGenesis(4364);
    BOOST_CHECK(!CheckProofOfWork(invalid.ComputeHash(), invalid.nBits, params));
}

BOOST_AUTO_TEST_CASE(mine_development_genesis)
{
    // Explicit opt-in only; never spend time searching during ordinary make check.
    const char* enabled = std::getenv("AUSTRABYTE_MINE_GENESIS");
    if (enabled == nullptr || std::string(enabled) != "1") {
        BOOST_TEST_MESSAGE("GhostRider search skipped; set AUSTRABYTE_MINE_GENESIS=1 to run it.");
        return;
    }

    // Use the exact inherited hashing and target checker. Verify the original
    // mainnet genesis as a control, without starting a node or opening peers.
    const auto original = CreateChainParams(CBaseChainParams::MAIN);
    const auto& params = original->GetConsensus();
    const auto& old = original->GenesisBlock();
    BOOST_REQUIRE_MESSAGE(CheckProofOfWork(old.ComputeHash(), old.nBits, params),
        "Original Yerbas genesis PoW control failed; investigate hashing before proceeding");

    CBlock block = A::BuildDevelopmentGenesis(0);
    // The candidate's target is the same compact target as Yerbas genesis.
    // Search deterministically; only a real GhostRider result can pass.
    constexpr uint32_t attempts = 100000;
    bool found = false;
    for (uint32_t nonce = 0; nonce < attempts; ++nonce) {
        block.nNonce = nonce;
        const uint256 pow = block.ComputeHash();
        if (!CheckProofOfWork(pow, block.nBits, params)) continue;
        BOOST_REQUIRE(block.ComputeHash() == pow);
        BOOST_REQUIRE(CheckProofOfWork(block.ComputeHash(), block.nBits, params));
        BOOST_CHECK_EQUAL(block.vtx[0]->vout[0].nValue, 0);
        BOOST_CHECK(block.vtx[0]->vout[0].scriptPubKey.IsUnspendable());

        CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
        stream << block;
        std::cout << "AUSTRABYTE_GENESIS_NONCE=" << block.nNonce << "\n"
                  << "AUSTRABYTE_GENESIS_TIME=" << block.nTime << "\n"
                  << "AUSTRABYTE_GENESIS_BITS=0x20001fff\n"
                  << "AUSTRABYTE_GENESIS_MERKLE=" << block.hashMerkleRoot.GetHex() << "\n"
                  << "AUSTRABYTE_GENESIS_BLOCK_ID=" << block.GetHash().GetHex() << "\n"
                  << "AUSTRABYTE_GENESIS_GHOSTRIDER_POW=" << pow.GetHex() << "\n"
                  << "AUSTRABYTE_GENESIS_BLOCK_HEX=" << HexStr(stream.begin(), stream.end()) << std::endl;
        found = true;
        break;
    }
    BOOST_REQUIRE_MESSAGE(found, "No valid GhostRider nonce in first 100000 candidates; do not use the unmined block");
}

BOOST_AUTO_TEST_SUITE_END()

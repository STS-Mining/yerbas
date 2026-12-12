// Distributed under the MIT software license, see COPYING.
#include "base58.h"
#include "chainparams_austrabyte.h"
#include "test/test_yerbas.h"

#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <stdexcept>

namespace A = AustrabyteConsensus;
namespace N = AustrabyteConsensus::Network;

BOOST_FIXTURE_TEST_SUITE(austrabyte_network_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(approved_defaults_and_absent_payee)
{
    BOOST_CHECK_EQUAL(std::string(N::TICKER), "ABYTE");
    BOOST_CHECK_EQUAL(N::P2P_PORT, 17420);
    BOOST_CHECK_EQUAL(N::RPC_PORT, 17419);
    BOOST_CHECK_EQUAL(N::MIN_RELAY_FEE_PER_KB, 1000000);
    BOOST_CHECK_EQUAL(N::COLLATERAL_GRACE_BLOCKS, 43200);
    BOOST_CHECK_EQUAL(N::DECIMAL_PLACES, 8);
    BOOST_CHECK(N::MINERS_RECEIVE_ALL_ORDINARY_FEES);
    BOOST_CHECK(N::DEVELOPMENT_FUND_REQUIRES_MULTISIG);
    BOOST_CHECK(!N::GOVERNANCE_SUBSIDY_ENABLED);
    for (int h : {0, 1, 99999, 100000, 100001, 525600, 555554, 555555, 63888824, 63888825}) {
        auto scheduled = A::ScheduledAllocation(h);
        auto eligible = N::PayableAllocation(h, true);
        auto absent = N::PayableAllocation(h, false);
        BOOST_CHECK_EQUAL(eligible.miner, scheduled.miner);
        BOOST_CHECK_EQUAL(eligible.smartnode, scheduled.smartnode);
        BOOST_CHECK_EQUAL(eligible.burn, scheduled.burn);
        BOOST_CHECK_EQUAL(eligible.development, scheduled.development);
        BOOST_CHECK_EQUAL(absent.miner, eligible.miner);
        BOOST_CHECK_EQUAL(absent.smartnode, 0);
        BOOST_CHECK_EQUAL(absent.burn, eligible.burn);
        BOOST_CHECK_EQUAL(absent.development, eligible.development);
        BOOST_CHECK_EQUAL(absent.miner + absent.burn + absent.development,
                          A::SubsidyAtHeight(h) - eligible.smartnode);
    }
    const auto absent = N::PayableAllocation(100000, false);
    BOOST_CHECK_EQUAL(absent.miner, 1800 * A::COIN);
    BOOST_CHECK_EQUAL(absent.burn, 150 * A::COIN);
    BOOST_CHECK_EQUAL(absent.development, 150 * A::COIN);
}

BOOST_AUTO_TEST_CASE(offline_profile_and_no_inherited_authority)
{
    const N::DevelopmentChainParams candidate;
    const auto& consensus = candidate.GetConsensus();
    BOOST_CHECK_EQUAL(candidate.NetworkIDString(), "austrabyte-dev");
    BOOST_CHECK_EQUAL(candidate.GetDefaultPort(), 17420);
    BOOST_CHECK_EQUAL(candidate.GenesisBlock().GetHash().GetHex(), A::DEVELOPMENT_GENESIS_BLOCK_ID);
    BOOST_CHECK_EQUAL(candidate.GenesisBlock().nNonce, 4365U);
    BOOST_CHECK_EQUAL(candidate.Checkpoints().mapCheckpoints.size(), 1U);
    BOOST_CHECK(candidate.Checkpoints().mapCheckpoints.at(0) == consensus.hashGenesisBlock);
    BOOST_CHECK(consensus.nMinimumChainWork.IsNull());
    BOOST_CHECK(consensus.defaultAssumeValid.IsNull());
    BOOST_CHECK(candidate.DNSSeeds().empty());
    BOOST_CHECK(candidate.FixedSeeds().empty());
    BOOST_CHECK(candidate.SporkAddresses().empty());
    BOOST_CHECK_EQUAL(candidate.MinSporkKeys(), 1);
    BOOST_CHECK(candidate.GlobalBurnAddress().empty());
    BOOST_CHECK(consensus.llmqs.empty());
    BOOST_CHECK_EQUAL(consensus.llmqTypeChainLocks, Consensus::LLMQ_NONE);
    BOOST_CHECK_EQUAL(consensus.llmqTypeInstantSend, Consensus::LLMQ_NONE);
    BOOST_CHECK_EQUAL(consensus.nSuperblockStartBlock, INT_MAX);
    BOOST_CHECK_EQUAL(consensus.nAssetsForkBlock, INT_MAX);
    BOOST_CHECK_EQUAL(consensus.nPowTargetSpacing, 60);
    BOOST_CHECK_EQUAL(consensus.nSmartnodePaymentsStartBlock, 100000);
    BOOST_CHECK(!N::RUNTIME_ENABLED);
    BOOST_CHECK_THROW(CreateChainParams(N::DEVELOPMENT_ID), std::runtime_error);
    BOOST_CHECK_THROW(CreateBaseChainParams(N::DEVELOPMENT_ID), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(network_and_address_separation)
{
    const N::DevelopmentChainParams candidate;
    const CMessageHeader header(candidate.MessageStart(), "version", 0);
    BOOST_CHECK(header.IsValid(candidate.MessageStart()));
    for (const unsigned char fill : {0, 127, 255}) {
        std::vector<unsigned char> bytes(21, fill);
        bytes[0] = N::PUBKEY_PREFIX;
        const std::string address = EncodeBase58Check(bytes);
        BOOST_REQUIRE(!address.empty());
        BOOST_CHECK_EQUAL(address[0], 'A');
        BOOST_CHECK(CBitcoinAddress(address).IsValid(candidate));
        for (const auto& chain : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::REGTEST}) {
            const auto other = CreateChainParams(chain);
            BOOST_CHECK(candidate.GenesisBlock().GetHash() != other->GenesisBlock().GetHash());
            BOOST_CHECK(!std::equal(std::begin(candidate.MessageStart()), std::end(candidate.MessageStart()),
                                    std::begin(other->MessageStart())));
            BOOST_CHECK(!header.IsValid(other->MessageStart()));
            BOOST_CHECK(candidate.GetDefaultPort() != other->GetDefaultPort());
            BOOST_CHECK(!CBitcoinAddress(address).IsValid(*other));
            for (auto type : {CChainParams::PUBKEY_ADDRESS, CChainParams::SCRIPT_ADDRESS,
                              CChainParams::SECRET_KEY, CChainParams::EXT_PUBLIC_KEY,
                              CChainParams::EXT_SECRET_KEY}) {
                BOOST_CHECK(candidate.Base58Prefix(type) != other->Base58Prefix(type));
            }
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_GENESIS_H
#define AUSTRABYTE_DEVELOPMENT_GENESIS_H

#include "consensus/merkle.h"
#include "primitives/block.h"

#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace AustrabyteConsensus {

// Provisional isolated development genesis. Not a public launch timestamp.
// No network profile uses this constructor yet.
constexpr uint32_t DEVELOPMENT_GENESIS_TIME = 1796994000;
constexpr uint32_t DEVELOPMENT_GENESIS_BITS = 0x20001fff;
constexpr int32_t DEVELOPMENT_GENESIS_VERSION = 4;
constexpr uint32_t DEVELOPMENT_GENESIS_NONCE = 4365;
constexpr char DEVELOPMENT_GENESIS_BLOCK_ID[] =
    "d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7";
constexpr char DEVELOPMENT_GENESIS_MERKLE_ROOT[] =
    "a981a0b52e5e5e500df46c873cbeb7b23c1bc57d2dc8b06a585e802bd09d0349";
constexpr char DEVELOPMENT_GENESIS_POW_HASH[] =
    "001b97bd7603c15923718761c945e7559b6deb5d2351e4925027db228e08eb55";

inline CBlock BuildDevelopmentGenesis(uint32_t nonce = DEVELOPMENT_GENESIS_NONCE)
{
    const std::string message = "12/Dec/2026 Austrabyte development genesis - zero premine";
    CMutableTransaction tx;
    tx.nVersion = 1;
    tx.nType = TRANSACTION_NORMAL;
    tx.nLockTime = 0;
    tx.vin.resize(1);
    tx.vin[0].prevout.SetNull();
    tx.vin[0].nSequence = CTxIn::SEQUENCE_FINAL;
    tx.vin[0].scriptSig = CScript() << 486604799 << CScriptNum(4)
        << std::vector<unsigned char>(message.begin(), message.end());
    tx.vout.emplace_back(0, CScript() << OP_RETURN);

    CBlock block;
    block.nVersion = DEVELOPMENT_GENESIS_VERSION;
    block.nTime = DEVELOPMENT_GENESIS_TIME;
    block.nBits = DEVELOPMENT_GENESIS_BITS;
    block.nNonce = nonce;
    block.hashPrevBlock.SetNull();
    block.vtx.push_back(MakeTransactionRef(std::move(tx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    return block;
}
} // namespace AustrabyteConsensus

#endif // AUSTRABYTE_DEVELOPMENT_GENESIS_H

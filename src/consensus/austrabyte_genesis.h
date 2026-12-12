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

inline CBlock BuildDevelopmentGenesis(uint32_t nonce)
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

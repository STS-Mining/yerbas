// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_NATIVE_COINBASE_H
#define AUSTRABYTE_NATIVE_COINBASE_H

#include "consensus/austrabyte_coinbase.h"
#include "primitives/transaction.h"

namespace AustrabyteConsensus {
namespace Coinbase {

// Offline adapter to the actual transaction types. Not connected to any
// live validation path. DIP3 payloads and other special types need their
// own integration before the new chain can use them.
template <typename Tx>
inline bool HasDevelopmentCoinbaseShape(const Tx& tx)
{
    return tx.vin.size() == 1 && tx.vin[0].prevout.IsNull() &&
           tx.vin[0].scriptSig.size() >= 2 && tx.vin[0].scriptSig.size() <= 100 &&
           tx.nType == TRANSACTION_NORMAL && (tx.nVersion == 1 || tx.nVersion == 2) &&
           tx.vExtraPayload.empty();
}

inline Script ScriptBytes(const CScript& script)
{
    return Script(script.begin(), script.end());
}

inline Error BuildNative(const Context& c, const CScript& miner, CMutableTransaction& tx, History& next)
{
    next = History::Unresolved;
    if (!HasDevelopmentCoinbaseShape(tx)) return Error::BadCoinbase;
    if (miner.size() > MAX_MINER_SCRIPT) return Error::BadScript;
    Plan p{};
    const auto err = Build(c, ScriptBytes(miner), p);
    if (err != Error::Ok) return err;
    std::vector<CTxOut> outputs;
    for (const auto& out : p.outputs) {
        outputs.emplace_back(out.amount, CScript(out.script.begin(), out.script.end()));
    }
    tx.vout = std::move(outputs);
    next = p.next;
    return Error::Ok;
}

inline Error ValidateNative(const Context& c, const CTransaction& tx, History& next)
{
    next = History::Unresolved;
    if (!HasDevelopmentCoinbaseShape(tx)) return Error::BadCoinbase;
    if (tx.vout.empty() || tx.vout.size() > MAX_OUTPUTS) return Error::BadOutputs;
    std::vector<Output> outputs;
    outputs.reserve(tx.vout.size());
    for (const auto& out : tx.vout) {
        if (out.scriptPubKey.size() > MAX_MINER_SCRIPT) return Error::BadScript;
        outputs.push_back({out.nValue, ScriptBytes(out.scriptPubKey)});
    }
    // Do not call legacy CTransaction::GetValueOut() here: its native
    // amount limits have not yet been adapted for ABYTE.
    return Validate(c, outputs, next);
}
} // namespace Coinbase
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_NATIVE_COINBASE_H

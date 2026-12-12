// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_FUND_H
#define AUSTRABYTE_DEVELOPMENT_FUND_H

#include "pubkey.h"
#include "script/standard.h"

#include <algorithm>
#include <vector>

namespace AustrabyteConsensus {
namespace Fund {
constexpr int REQUIRED_SIGNATURES = 2;
constexpr unsigned int KEY_COUNT = 3;

// Offline script derivation only. The real consensus fund script must be
// pinned after independently checking signer ownership, recovery and custody.
// No private keys or default receiving address are configured here.
inline bool BuildScripts(std::vector<CPubKey> keys, CScript& redeem, CScript& output)
{
    redeem.clear();
    output.clear();
    if (keys.size() != KEY_COUNT) return false;
    for (const auto& key : keys) {
        if (!key.IsCompressed() || !key.IsFullyValid()) return false;
    }
    for (unsigned int i = 0; i < KEY_COUNT; ++i) {
        for (unsigned int j = i + 1; j < KEY_COUNT; ++j) {
            // Reject both identical keys and opposite parities of one point.
            if (std::equal(keys[i].begin() + 1, keys[i].end(), keys[j].begin() + 1))
                return false;
        }
    }
    std::sort(keys.begin(), keys.end());
    redeem = GetScriptForMultisig(REQUIRED_SIGNATURES, keys);
    output = GetScriptForDestination(CScriptID(redeem));
    return true;
}
} // namespace Fund
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_DEVELOPMENT_FUND_H

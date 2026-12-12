// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_DEVELOPMENT_SIGNING_H
#define AUSTRABYTE_DEVELOPMENT_SIGNING_H

#include "wallet/austrabyte_development_balances.h"

namespace AustrabyteConsensus {
namespace DevelopmentWallet {

// Isolated wallet policy, not public relay or consensus policy.
// Limit the selection and charge the conservative maximum size for
// compressed P2PKH inputs and two P2PKH outputs. No floating point,
// no fee guessing/re-signing loop, no hidden dust donation.
constexpr size_t MAX_SIGNING_INPUTS = 32;
constexpr size_t SIGNING_BASE_BYTES = 80;
constexpr size_t SIGNING_INPUT_BYTES = 150;
constexpr CAmount SIGNING_FEE_PER_KB = Network::MIN_RELAY_FEE_PER_KB;

inline CAmount SigningFee(size_t inputs)
{
    if (!inputs || inputs > MAX_SIGNING_INPUTS)
        throw std::runtime_error("Development wallet input limit");
    return (static_cast<CAmount>(SIGNING_BASE_BYTES + inputs * SIGNING_INPUT_BYTES)
        * SIGNING_FEE_PER_KB + 999) / 1000;
}

// Only a canonical explicit development P2PKH address is accepted.
// Never call DecodeDestination or CBitcoinAddress with global Params().
inline bool DestinationScript(const std::string& address, CScript& script)
{
    script.clear();
    Bytes raw;
    if (!IsAddress(address) || !DecodeBase58(address, raw) || raw.size() != 25)
        return false;
    uint160 id;
    std::copy(raw.begin() + 1, raw.begin() + 21, id.begin());
    script = GetScriptForDestination(CTxDestination(CKeyID(id)));
    return true;
}

// Positive decimal ABYTE amount, up to eight fractional digits.
// Reject signs, exponents, whitespace, leading zeroes, extra decimal
// places and overflow before multiplication; do not round.
inline bool ParsePaymentAmount(const std::string& text, CAmount& out)
{
    out = 0;
    if (text.empty() || text.size() > 19) return false;
    const auto dot = text.find('.');
    const auto wholeEnd = dot == std::string::npos ? text.size() : dot;
    if (!wholeEnd || (wholeEnd > 1 && text[0] == '0')) return false;
    CAmount whole = 0, fraction = 0;
    constexpr CAmount maxWhole = MAX_GROSS_ISSUANCE / COIN;
    for (size_t i = 0; i < wholeEnd; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        const int digit = text[i] - '0';
        if (whole > (maxWhole - digit) / 10) return false;
        whole = whole * 10 + digit;
    }
    if (dot != std::string::npos) {
        const auto digits = text.size() - dot - 1;
        if (!digits || digits > 8) return false;
        for (size_t i = dot + 1; i < text.size(); ++i) {
            if (text[i] < '0' || text[i] > '9') return false;
            fraction = fraction * 10 + (text[i] - '0');
        }
        for (size_t i = digits; i < 8; ++i) fraction *= 10;
    }
    CAmount amount = whole * COIN;
    if (!CheckedMoneyAdd(amount, fraction, MAX_GROSS_ISSUANCE) || !amount)
        return false;
    out = amount;
    return true;
}

struct SigningResult {
    CTransactionRef transaction;
    CAmount amount{0};
    CAmount inputTotal{0};
    CAmount fee{0};
    CAmount change{0};
    std::string changeAddress;
};

struct SigningCoin {
    COutPoint point;
    Coin coin;
    size_t keyIndex{0};
    bool p2pkh{false};
};

inline bool SigningCoinOrder(const SigningCoin& a, const SigningCoin& b)
{
    if (a.coin.out.nValue != b.coin.out.nValue)
        return a.coin.out.nValue > b.coin.out.nValue;
    return a.point < b.point;
}

// Caller has verified the active chain and revalidated the saved pool.
// Select only mature confirmed exact single-key outputs. Build and sign
// one ordinary transaction, then run independent admission using a
// copy of the pool. No coins, wallet, or saved pool are modified.
inline bool CreateSignedPayment(const Consensus::Params& params,
                                CBlockIndex& tip, CCoinsView& coins,
                                const X::DevelopmentMempool& pending,
                                const std::set<uint256>& confirmed,
                                const std::set<COutPoint>& collateral,
                                const Keys& keys, const std::string& address,
                                CAmount amount, SigningResult& out,
                                CValidationState& state)
{
    out = {};
    CScript destination;
    if (!DestinationScript(address, destination) || !amount ||
        !AustrabyteConsensus::MoneyRange(amount))
        return state.Invalid(false, REJECT_INVALID, "Invalid development recipient or amount");
    if (!Payments::IsProfile(params) || !X::D::IndexShape(tip) ||
        tip.nHeight == std::numeric_limits<int>::max() ||
        coins.GetBestBlock() != tip.GetBlockHash() || !coins.GetHeadBlocks().empty() ||
        pending.Tip() != tip.GetBlockHash())
        return state.Error("Development wallet signing context invalid");

    const auto addresses = Addresses(keys);
    std::map<CScript, std::pair<size_t, bool>> owned;
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto pub = keys[i].GetPubKey();
        owned.emplace(GetScriptForDestination(CTxDestination(pub.GetID())),
            std::make_pair(i, true));
        owned.emplace(GetScriptForRawPubKey(pub), std::make_pair(i, false));
    }
    // Every pending input is excluded, including a confirmed input
    // whose pending output is subsequently spent by another transaction.
    std::set<COutPoint> reserved;
    for (const auto& entry : pending.Entries()) {
        if (!entry.tx) return state.Error("Development wallet pending entry missing");
        for (const auto& input : entry.tx->vin) reserved.insert(input.prevout);
    }

    const int64_t nextHeight = static_cast<int64_t>(tip.nHeight) + 1;
    std::vector<SigningCoin> eligible;
    std::unique_ptr<CCoinsViewCursor> cursor(coins.Cursor());
    if (!cursor || cursor->GetBestBlock() != tip.GetBlockHash())
        return state.Error("Development wallet signing coin cursor unavailable");
    while (cursor->Valid()) {
        COutPoint point;
        Coin coin;
        if (!cursor->GetKey(point) || !cursor->GetValue(coin) ||
            coin.IsSpent() || coin.nHeight == 0 ||
            coin.nHeight > static_cast<uint32_t>(tip.nHeight) ||
            !AustrabyteConsensus::MoneyRange(coin.out.nValue))
            return state.Error("Development wallet signing coin invalid");
        cursor->Next();
        const auto match = owned.find(coin.out.scriptPubKey);
        if (match == owned.end() || !coin.out.nValue || collateral.count(point) ||
            reserved.count(point) || (coin.IsCoinBase() &&
                nextHeight - coin.nHeight < GetCoinbaseMaturity(params)))
            continue;
        // Retain only the best bounded candidates. Largest value first,
        // ties by serialized outpoint ordering. No dependence on cursor order.
        eligible.push_back({point, coin, match->second.first, match->second.second});
        std::sort(eligible.begin(), eligible.end(), SigningCoinOrder);
        if (eligible.size() > MAX_SIGNING_INPUTS) eligible.pop_back();
    }
    cursor.reset();

    SigningResult result;
    result.amount = amount;
    size_t count = 0;
    for (const auto& item : eligible) {
        ++count;
        if (!CheckedMoneyAdd(result.inputTotal, item.coin.out.nValue, MAX_GROSS_ISSUANCE))
            return state.Error("Development wallet selection amount overflow");
        result.fee = SigningFee(count);
        if (result.inputTotal >= amount && result.inputTotal - amount >= result.fee)
            break;
    }
    if (!count || result.inputTotal < amount || result.inputTotal - amount < result.fee)
        return state.Invalid(false, REJECT_INVALID,
            "Insufficient available confirmed funds within development wallet input limit");
    result.change = result.inputTotal - amount - result.fee;

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nType = TRANSACTION_NORMAL;
    tx.nLockTime = 0;
    for (size_t i = 0; i < count; ++i)
        tx.vin.emplace_back(eligible[i].point);
    tx.vout.emplace_back(amount, destination);
    if (result.change) {
        // Existing first key only: do not create an unbacked-up key or
        // modify the wallet as part of signing. Address reuse is a
        // documented temporary privacy limitation.
        result.changeAddress = addresses.front();
        CScript changeScript;
        if (!DestinationScript(result.changeAddress, changeScript))
            return state.Error("Development wallet change address invalid");
        tx.vout.emplace_back(result.change, changeScript);
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& item = eligible[i];
        const auto& key = keys[item.keyIndex];
        std::vector<unsigned char> signature;
        if (!key.Sign(SignatureHash(item.coin.out.scriptPubKey, CTransaction(tx),
                i, SIGHASH_ALL, item.coin.out.nValue, SIGVERSION_BASE), signature))
            return state.Error("Development wallet signature failed");
        signature.push_back(SIGHASH_ALL);
        tx.vin[i].scriptSig = CScript() << signature;
        if (item.p2pkh) {
            const auto pub = key.GetPubKey();
            tx.vin[i].scriptSig << std::vector<unsigned char>(pub.begin(), pub.end());
        }
    }

    const auto signedTx = MakeTransactionRef(tx);
    const auto encoded = X::EncodePendingTransaction(*signedTx);
    if (encoded.size() / 2 > SIGNING_BASE_BYTES + count * SIGNING_INPUT_BYTES)
        return state.Error("Development wallet signed size exceeds fee bound");
    // Check the exact bytes returned to the caller, not an unsigned
    // template. Admission rechecks each script, maturity, locks,
    // conflicts, amounts, fees and resource limits against the chain.
    auto checked = X::DecodePendingTransaction(encoded);
    auto scratch = pending;
    CValidationState validation;
    if (!scratch.Admit(params, tip, coins, confirmed, checked, validation))
        return state.Invalid(false, REJECT_INVALID,
            "Development wallet signed transaction rejected: " + validation.GetRejectReason());
    if (scratch.Entries().size() != pending.Entries().size() + 1 ||
        scratch.Entries().back().tx->GetHash() != signedTx->GetHash() ||
        scratch.Entries().back().fee != result.fee ||
        coins.GetBestBlock() != tip.GetBlockHash())
        return state.Error("Development wallet signed transaction accounting mismatch");
    result.transaction = checked;
    out = std::move(result);
    return true;
}

} // namespace DevelopmentWallet
} // namespace AustrabyteConsensus
#endif // AUSTRABYTE_DEVELOPMENT_SIGNING_H

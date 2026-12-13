// Distributed under the MIT software license, see COPYING.
// Independent, private, development-only process. Never starts Yerbas
// AppInit, HTTP RPC, public peer networking, inherited wallets or the public chain.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
#endif
#include "austrabyte_local_control.h"
#include "austrabyte_loopback_peer.h"
#include "austrabyte_wallet_file.h"
#include "wallet/austrabyte_development_balances.h"
#include "wallet/austrabyte_development_signing.h"
#include "consensus/austrabyte_native_startup.h"
#include "consensus/austrabyte_native_mempool.h"
#include "crypto/sha256.h"
#include "key.h"
#include "random.h"
#include "script/sigcache.h"
#include "util.h"
#include "utilstrencodings.h"
#include "validation.h"
#include "bls/bls.h"
#include <univalue.h>
#include <csignal>
#include <iostream>
#include <map>
#if !defined(_WIN32)
#include <poll.h>
#endif

namespace A = AustrabyteConsensus;
namespace X = AustrabyteConsensus::Development;
namespace D = AustrabyteConsensus::Smartnodes::Persistence;
namespace L = AustrabyteLocal;
namespace P = AustrabyteLoopback;

namespace {
constexpr size_t REPLAY_LIMIT = 256; // Bounded initial runtime, includes genesis.
static_assert(REPLAY_LIMIT == P::MAX_LOCATOR_HASHES, "Development locator must cover the bounded active path");
volatile std::sig_atomic_t stopping = 0;
void SignalStop(int) { stopping = 1; }

struct CryptoContext {
    CryptoContext() { ECC_Start(); }
    ~CryptoContext() { ECC_Stop(); }
};

// Known public fixture keys from the offline tests. No real-value funds,
// no signing keys, no configurable receiving script and no public network.
A::Coinbase::Script FixtureFund()
{
    std::vector<CPubKey> keys{
        CPubKey(ParseHex("0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798")),
        CPubKey(ParseHex("02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5")),
        CPubKey(ParseHex("02f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9"))
    };
    CScript redeem, output;
    if (!A::Fund::BuildScripts(keys, redeem, output))
        throw std::runtime_error("Development fixture fund invalid");
    return A::Coinbase::ScriptBytes(redeem);
}

void Provision(const fs::path& root, const A::Coinbase::Script& fund)
{
    // Both paths must be fresh; no wipe flag is ever used.
    const auto evoPath = root / "abyte-evodb";
    const auto coinPath = X::CoinGenerationPath(root, 0);
    if (!fs::create_directory(evoPath) || !fs::create_directory(coinPath))
        throw std::runtime_error("Unable to create fresh development stores");
    CEvoDB db(evoPath, 1 << 20, false, false);
    X::StartupCoinsDB disk(coinPath, 1 << 20, false, false);
    const auto genesis = A::BuildDevelopmentGenesis();
    const auto hash = genesis.GetHash();
    CBlockIndex index(genesis.GetBlockHeader());
    index.phashBlock = &hash;
    CCoinsViewCache coins(&disk);
    coins.SetBestBlock(hash);
    if (!coins.Flush() || !disk.SyncForPublication())
        throw std::runtime_error("Unable to persist development genesis coins");
    {
        auto txn = db.BeginTransaction();
        CValidationState state;
        if (!X::Initialize(db, fund, genesis, index, coins, state))
            throw std::runtime_error("Genesis validation failed: " + state.GetRejectReason());
        txn->Commit();
    }
    if (!db.CommitRootTransaction() || !db.GetRawDB().Sync())
        throw std::runtime_error("Unable to commit development genesis state");
}

UniValue Info(const X::OpenedChainstate& opened, bool walletReadOnly = false)
{
    const auto& tip = *opened.history.back();
    UniValue result(UniValue::VOBJ);
    result.push_back(Pair("chain", A::Network::DEVELOPMENT_ID));
    result.push_back(Pair("ticker", A::Network::TICKER));
    result.push_back(Pair("application", L::APPLICATION));
    result.push_back(Pair("development_only", true));
    result.push_back(Pair("networkactive", false));
    result.push_back(Pair("local_peer_sync", true));
    result.push_back(Pair("wallet_enabled", walletReadOnly));
    result.push_back(Pair("wallet_readonly_enabled", walletReadOnly));
    result.push_back(Pair("wallet_spending_enabled", false));
    result.push_back(Pair("mining_enabled", false));
    result.push_back(Pair("mempool_enabled", true));
    result.push_back(Pair("blocks", tip.index.nHeight));
    result.push_back(Pair("bestblockhash", tip.hash.GetHex()));
    result.push_back(Pair("genesis", opened.history.front()->hash.GetHex()));
    result.push_back(Pair("chainwork", tip.index.nChainWork.GetHex()));
    result.push_back(Pair("coin_generation", opened.generation));
    result.push_back(Pair("recovered", opened.recovered));
    result.push_back(Pair("replay_limit_including_genesis", static_cast<int>(REPLAY_LIMIT)));
    return result;
}

std::string BlockHex(const CBlock& block)
{
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << block;
    return HexStr(stream.begin(), stream.end());
}

CBlock DecodeLocalBlock(const std::string& hex)
{
    if (hex.empty() || hex.size() > L::MAX_BLOCK_HEX || hex.size() % 2 || !IsHex(hex))
        throw std::runtime_error("Invalid or oversized development block encoding");
    CDataStream stream(ParseHex(hex), SER_NETWORK, PROTOCOL_VERSION);
    CBlock block;
    stream >> block;
    if (!stream.empty() || BlockHex(block) != hex)
        throw std::runtime_error("Noncanonical development block encoding");
    return block;
}

UniValue ExportChain(const X::OpenedChainstate& opened)
{
    UniValue result(UniValue::VOBJ), blocks(UniValue::VARR);
    size_t total = 0;
    for (size_t i = 1; i < opened.history.size(); ++i) {
        auto hex = BlockHex(opened.history[i]->block);
        if (hex.size() > L::MAX_BLOCK_HEX || hex.size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development chain exceeds local transport budget");
        total += hex.size();
        blocks.push_back(hex);
    }
    result.push_back(Pair("protocol", 1));
    result.push_back(Pair("chain", A::Network::DEVELOPMENT_ID));
    result.push_back(Pair("genesis", opened.history.front()->hash.GetHex()));
    result.push_back(Pair("blocks", blocks));
    return result;
}

UniValue FetchPeerChain(const fs::path& self, const std::string& peerPath)
{
    const auto peer = L::CheckRoot(peerPath);
    if (peer == self) throw std::runtime_error("Cannot synchronise from this node itself");
    L::FD fd;
    L::ConnectControl(peer, fd);
    L::SendAll(fd.Get(), "getchain\n");
    UniValue reply;
    if (!reply.read(L::ReadLine(fd.Get(), L::MAX_RESPONSE)) || !reply.isObject() ||
        reply.exists("error") || !reply.exists("result") || !reply["result"].isObject())
        throw std::runtime_error("Invalid development peer chain response");
    return reply["result"];
}

std::vector<CBlock> DecodePeerChain(const UniValue& packet, const X::OpenedChainstate& opened)
{
    if (!packet.isObject() || !packet["protocol"].isNum() || packet["protocol"].get_int() != 1 ||
        !packet["chain"].isStr() || packet["chain"].get_str() != A::Network::DEVELOPMENT_ID ||
        !packet["genesis"].isStr() || packet["genesis"].get_str() != opened.history.front()->hash.GetHex() ||
        !packet["blocks"].isArray() || packet["blocks"].size() >= REPLAY_LIMIT)
        throw std::runtime_error("Development peer identity, version or chain size mismatch");
    std::vector<CBlock> blocks;
    size_t total = 0;
    for (const auto& item : packet["blocks"].getValues()) {
        if (!item.isStr() || item.get_str().size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development peer chain exceeds transport budget");
        total += item.get_str().size();
        blocks.push_back(DecodeLocalBlock(item.get_str()));
    }
    return blocks;
}

// Complete candidate path, excluding the pinned genesis. All block bytes
// are local copies; no remote indexes, undo, balances or chainwork are trusted.
UniValue ApplyChain(CEvoDB& db, const A::Coinbase::Script& fund,
                    X::OpenedChainstate& opened, const std::vector<CBlock>& blocks)
{
    if (blocks.size() >= REPLAY_LIMIT)
        throw std::runtime_error("Development chain exceeds replay budget");
    size_t common = 0, total = 0;
    auto previous = opened.history.front()->hash;
    bool shared = true;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto& block = blocks[i];
        const auto hex = BlockHex(block);
        if (hex.size() > L::MAX_BLOCK_HEX || hex.size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development chain exceeds transport budget");
        total += hex.size();
        if (block.hashPrevBlock != previous)
            throw std::runtime_error("Development peer chain is not contiguous");
        previous = block.GetHash();
        if (shared && i + 1 < opened.history.size() && previous == opened.history[i + 1]->hash) {
            if (hex != BlockHex(opened.history[i + 1]->block))
                throw std::runtime_error("Development peer block conflicts with known body");
            common = i + 1;
        } else {
            shared = false;
        }
    }

    std::vector<X::BranchBlock> active, candidate;
    for (size_t i = common + 1; i < opened.history.size(); ++i) {
        const auto& entry = *opened.history[i];
        active.push_back({&entry.block, &entry.index, &entry.undo});
    }
    X::StoredHistory decoded;
    auto* parent = &opened.history[common]->index;
    for (size_t i = common; i < blocks.size(); ++i) {
        auto entry = std::make_unique<X::StoredBlock>();
        entry->block = blocks[i];
        entry->hash = entry->block.GetHash();
        entry->height = static_cast<int>(i + 1);
        entry->index = CBlockIndex(entry->block.GetBlockHeader());
        entry->index.phashBlock = &entry->hash;
        entry->index.pprev = parent;
        entry->index.nHeight = entry->height;
        entry->index.BuildSkip();
        parent = &entry->index;
        candidate.push_back({&entry->block, &entry->index, nullptr});
        decoded.push_back(std::move(entry));
    }

    bool publishing = false;
    bool switched = false;
    const auto oldTip = opened.history.back()->hash;
    try {
        CCoinsViewCache coins(opened.coins.get());
        auto txn = db.BeginTransaction();
        X::PreparedBranch prepared;
        CValidationState state;
        const auto now = GetTime();
        if (!X::PrepareBetterBranch(db, fund, opened.history[common]->index,
                                    active, candidate, coins, now, prepared, state))
            throw std::runtime_error("Development branch rejected: " + state.GetRejectReason());
        if (!prepared.switched) {
            // Lower/equal work does not establish body validity, and no
            // changes are published. Keep our existing tip.
            txn->Rollback();
        } else {
            if (!prepared.coins || !prepared.coins->Flush())
                throw std::runtime_error("Development branch coin overlay failed");
            // Publish the authoritative state first. If any following
            // operation fails, terminate the serving loop; startup replay
            // will verify/rebuild coins from the committed state. This is
            // not a claim of cross-store power-loss atomicity.
            publishing = true;
            txn->Commit();
            if (!db.CommitRootTransaction() || !db.GetRawDB().Sync() || !coins.Flush())
                throw std::runtime_error("Development branch commit failed; restart for recovery");
            X::StoredHistory loaded;
            CValidationState reopen;
            if (!X::LoadActiveHistory(db, fund, *opened.coins, now, REPLAY_LIMIT, loaded, reopen))
                throw std::runtime_error("Development committed branch verification failed: " + reopen.GetRejectReason());
            opened.history = std::move(loaded);
            switched = true;
            publishing = false;
        }
    } catch (...) {
        if (publishing) stopping = 1;
        throw;
    }
    UniValue result(UniValue::VOBJ);
    result.push_back(Pair("switched", switched));
    result.push_back(Pair("previous_tip", oldTip.GetHex()));
    result.push_back(Pair("bestblockhash", opened.history.back()->hash.GetHex()));
    result.push_back(Pair("blocks", opened.history.back()->index.nHeight));
    return result;
}

UniValue Dispatch(const std::string& command, const fs::path& root,
                   CEvoDB& db, const A::Coinbase::Script& fund, X::OpenedChainstate& opened)
{
    if (command == "getchain") return ExportChain(opened);
    if (command.compare(0, 9, "syncfrom ") == 0) {
        auto packet = FetchPeerChain(root, command.substr(9));
        return ApplyChain(db, fund, opened, DecodePeerChain(packet, opened));
    }
    if (command.compare(0, 12, "submitblock ") == 0) {
        auto block = DecodeLocalBlock(command.substr(12));
        if (block.hashPrevBlock != opened.history.back()->hash)
            throw std::runtime_error("Development submitblock must extend the active tip");
        std::vector<CBlock> blocks;
        for (size_t i = 1; i < opened.history.size(); ++i)
            blocks.push_back(opened.history[i]->block);
        blocks.push_back(std::move(block));
        return ApplyChain(db, fund, opened, blocks);
    }
    if (command == "getblockchaininfo") return Info(opened);
    if (command == "getblockcount") return UniValue(opened.history.back()->index.nHeight);
    if (command == "getbestblockhash") return UniValue(opened.history.back()->hash.GetHex());
    if (command == "stop") {
        stopping = 1;
        return UniValue("AustraByte development node stopping");
    }
    throw std::runtime_error("Unsupported development control command");
}

// Hold the root lock throughout the lifetime of the listener and stores.
// Only unlink a stale socket owned by this user, under that lock.
#if defined(_WIN32)
using Listener = L::Listener;
#else
class Listener {
    L::FD fd;
    fs::path path;
public:
    explicit Listener(const fs::path& root) {
        L::CheckSocketPath(root, true);
        fd.Reset(AustrabytePosix::Socket(AF_UNIX));
        if (fd.Get() < 0) throw L::SystemError("create development control socket");
        const auto address = L::SocketAddress(root);
        if (::bind(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
            throw L::SystemError("bind development control socket");
        path = root / L::SOCKET_FILE;
        if (::chmod(path.c_str(), 0600) != 0 || ::listen(fd.Get(), 8) != 0) {
            const auto error = L::SystemError("listen on development control socket");
            ::unlink(path.c_str());
            throw error;
        }
    }
    ~Listener() { if (!path.empty()) ::unlink(path.c_str()); }
    int Get() const { return fd.Get(); }
};
#endif

std::set<uint256> ConfirmedTransactions(const X::StoredHistory& history)
{
    std::set<uint256> ids;
    for (const auto& entry : history)
        for (const auto& tx : entry->block.vtx)
            ids.insert(tx->GetHash());
    return ids;
}

std::set<uint256> ConfirmedTransactions(const X::OpenedChainstate& opened)
{
    return ConfirmedTransactions(opened.history);
}

// All amounts are exact atomic units, with a matching fixed-precision
// decimal string for display. Do not use floating-point conversion or
// the inherited money supply/formatting rules.
std::string WalletAmount(CAmount amount)
{
    const bool negative = amount < 0;
    const auto absolute = negative ? -amount : amount;
    const auto fraction = std::to_string(absolute % A::COIN);
    return std::string(negative ? "-" : "") + std::to_string(absolute / A::COIN) +
        "." + std::string(8 - fraction.size(), '0') + fraction;
}

struct OfflineWalletView {
    uint256 committed;
    X::PreparedRecovery replay;
    std::set<uint256> confirmed;
    std::set<COutPoint> collateral;
    X::DevelopmentMempool pool;
    X::MempoolRestore restored;
};

OfflineWalletView LoadOfflineWalletView(CEvoDB& db, const A::Coinbase::Script& fund,
                                        const Consensus::Params& params)
{
    // Recover from committed history in memory only. Do not publish a
    // replacement coin generation or normalize the saved pool.
    OfflineWalletView view;
    if (!db.GetRawDB().Read(D::TipKey(), view.committed) ||
        !X::CommittedMempoolContext(db, view.committed))
        throw std::runtime_error("Development wallet committed chain unavailable");
    CCoinsViewDB empty(fs::path(), 1 << 20, true, false);
    CValidationState replayState;
    if (!X::PrepareRecovery(db, fund, empty, GetTime(), REPLAY_LIMIT, view.replay, replayState) ||
        view.replay.history.empty() || !view.replay.coins ||
        view.replay.history.back()->hash != view.committed ||
        !X::CommittedMempoolContext(db, view.committed))
        throw std::runtime_error("Development wallet chain replay failed: " + replayState.GetRejectReason());
    auto& tip = view.replay.history.back()->index;
    D::StoredState active;
    if (!D::ReadTip(db, tip, *view.replay.coins, true, active))
        throw std::runtime_error("Development wallet active smartnode state unavailable");
    active.list.ForEachMN(false, [&](const CDeterministicMNCPtr& node) {
        view.collateral.insert(node->collateralOutpoint);
    });
    view.confirmed = ConfirmedTransactions(view.replay.history);
    CValidationState poolState;
    if (!X::LoadMempool(db, params, tip, *view.replay.coins,
        view.confirmed, view.pool, view.restored, poolState))
        throw std::runtime_error("Development wallet saved mempool validation failed: " + poolState.GetRejectReason());
    return view;
}

void WalletSnapshotInfo(UniValue& result, const OfflineWalletView& view)
{
    result.push_back(Pair("bestblockhash", view.committed.GetHex()));
    result.push_back(Pair("blocks", view.replay.history.back()->index.nHeight));
    result.push_back(Pair("pending_source", "revalidated_saved_snapshot_not_live_mempool"));
    result.push_back(Pair("snapshot_found", view.restored.found));
    result.push_back(Pair("snapshot_stale_tip", view.restored.staleTip));
    result.push_back(Pair("snapshot_transactions_restored", static_cast<uint64_t>(view.restored.restored)));
    result.push_back(Pair("snapshot_transactions_confirmed", static_cast<uint64_t>(view.restored.confirmed)));
    result.push_back(Pair("snapshot_transactions_rejected", static_cast<uint64_t>(view.restored.rejected)));
}

void AppendWalletBalances(UniValue& result, const A::DevelopmentWallet::Balances& balances)
{
    result.push_back(Pair("confirmed_outputs", static_cast<uint64_t>(balances.confirmedOutputs)));
    result.push_back(Pair("reserved_outputs", static_cast<uint64_t>(balances.reservedOutputs)));
    result.push_back(Pair("pending_outputs", static_cast<uint64_t>(balances.pendingOutputs)));
    UniValue atoms(UniValue::VOBJ), decimal(UniValue::VOBJ);
    auto amount = [&](const char* name, CAmount value) {
        atoms.push_back(Pair(name, value));
        decimal.push_back(Pair(name, WalletAmount(value)));
    };
    amount("confirmed_total", balances.confirmed);
    amount("immature_coinbase", balances.immature);
    amount("mature_confirmed", balances.mature);
    amount("registered_collateral", balances.collateral);
    amount("mature_registered_collateral", balances.matureCollateral);
    amount("reserved_confirmed", balances.reserved);
    amount("reserved_collateral_overlap", balances.reservedCollateral);
    amount("available_confirmed", balances.available);
    amount("pending_incoming", balances.pendingIncoming);
    amount("pending_outgoing", balances.pendingOutgoing);
    amount("pending_unspent", balances.pendingUnspent);
    amount("pending_net", balances.pendingNet);
    amount("projected_total", balances.projected);
    result.push_back(Pair("balances_atoms", atoms));
    result.push_back(Pair("balances_abyte", decimal));
}

UniValue OfflineWalletBalance(const fs::path& root, CEvoDB& db,
                              const A::Coinbase::Script& fund)
{
    namespace F = AustrabyteWalletFile;
    namespace W = A::DevelopmentWallet;
    if (AustrabytePrivateFile::DisableDumps() != 0)
        throw L::SystemError("disable development wallet process dumps");
    UniValue result;
    std::set<CScript> scripts;
    {
        const auto password = F::Password("Development wallet passphrase: ");
        const auto keys = W::Decrypt(F::ReadRecord(root / F::WALLET_FILE), password);
        scripts = W::OwnedScripts(keys);
        result = F::Info(keys, "balance");
    }
    const auto params = X::Parameters(fund);
    auto view = LoadOfflineWalletView(db, fund, params);
    auto& tip = view.replay.history.back()->index;
    W::Balances balances;
    CValidationState balanceState;
    if (!W::CalculateBalances(params, tip, *view.replay.coins, view.pool, scripts,
        view.collateral, balances, balanceState) || !X::CommittedMempoolContext(db, view.committed))
        throw std::runtime_error("Development wallet balance calculation failed: " + balanceState.GetRejectReason());

    result.push_back(Pair("ticker", A::Network::TICKER));
    WalletSnapshotInfo(result, view);
    result.push_back(Pair("coinbase_maturity", GetCoinbaseMaturity(params)));
    result.push_back(Pair("maturity_evaluated_at_height", tip.nHeight + 1));
    result.push_back(Pair("balance_source", "verified_committed_history_replay"));
    AppendWalletBalances(result, balances);
    return result;
}

struct ReadOnlyWallet {
    UniValue metadata;
    std::set<CScript> scripts;
    bool Enabled() const { return !scripts.empty(); }
};

// The operator authenticates locally at startup, under the datadir
// lock, before any socket is opened. Only public addresses, scripts
// and metadata survive the scope of the password and decrypted keys.
// No secret is retained by the foreground RPC or its peer worker.
ReadOnlyWallet LoadReadOnlyWallet(const fs::path& root)
{
    namespace F = AustrabyteWalletFile;
    namespace W = A::DevelopmentWallet;
    if (AustrabytePrivateFile::DisableDumps() != 0)
        throw L::SystemError("disable development wallet process dumps");
    ReadOnlyWallet wallet;
    {
        const auto password = F::Password("Development read-only wallet passphrase: ");
        const auto keys = W::Decrypt(F::ReadRecord(root / F::WALLET_FILE), password);
        wallet.scripts = W::OwnedScripts(keys);
        wallet.metadata = F::Info(keys, "watch_only");
    }
    return wallet;
}

// All chain and pool accesses are on the foreground control thread.
// The current stores were replay-verified at startup and updated by
// native validation. Never use an old saved snapshot in live queries.
// No DB or mempool writes and no private key access from this path.
UniValue LiveWalletBalance(const ReadOnlyWallet& wallet, CEvoDB& db,
                           const Consensus::Params& params,
                           const X::OpenedChainstate& opened,
                           const X::DevelopmentMempool& pool,
                           bool persistMempool)
{
    namespace W = A::DevelopmentWallet;
    if (!wallet.Enabled())
        throw std::runtime_error("Development read-only wallet RPC requires -walletreadonly");
    if (opened.history.empty() || !opened.coins)
        throw std::runtime_error("Development wallet active chain unavailable");
    const auto& tip = opened.history.back()->index;
    const auto hash = tip.GetBlockHash();
    D::StoredState active;
    if (!X::CommittedMempoolContext(db, hash) ||
        !D::ReadTip(db, tip, *opened.coins, true, active) ||
        pool.Tip() != hash)
        throw std::runtime_error("Development wallet live state inconsistent");
    std::set<COutPoint> collateral;
    active.list.ForEachMN(false, [&](const CDeterministicMNCPtr& node) {
        collateral.insert(node->collateralOutpoint);
    });
    W::Balances balances;
    CValidationState state;
    if (!W::CalculateBalances(params, tip, *opened.coins, pool, wallet.scripts,
            collateral, balances, state) || !X::CommittedMempoolContext(db, hash))
        throw std::runtime_error("Development wallet live balance failed: " + state.GetRejectReason());
    UniValue result = wallet.metadata;
    result.push_back(Pair("application", L::APPLICATION));
    result.push_back(Pair("ticker", A::Network::TICKER));
    result.push_back(Pair("watch_only", true));
    result.push_back(Pair("private_keys_loaded", false));
#if defined(_WIN32)
    result.push_back(Pair("wallet_rpc_transport", "same_user_named_pipe"));
#else
    result.push_back(Pair("wallet_rpc_transport", "same_user_unix_socket"));
#endif
    result.push_back(Pair("bestblockhash", hash.GetHex()));
    result.push_back(Pair("blocks", tip.nHeight));
    result.push_back(Pair("coinbase_maturity", GetCoinbaseMaturity(params)));
    result.push_back(Pair("maturity_evaluated_at_height", tip.nHeight + 1));
    result.push_back(Pair("balance_source", "validated_active_chainstate"));
    result.push_back(Pair("pending_source", "live_validated_local_mempool"));
    result.push_back(Pair("mempool_persistent", persistMempool));
    result.push_back(Pair("mempool_transactions", static_cast<uint64_t>(pool.Entries().size())));
    AppendWalletBalances(result, balances);
    return result;
}

UniValue OfflineWalletSign(const fs::path& root, CEvoDB& db,
                           const A::Coinbase::Script& fund, const std::string& request)
{
    namespace F = AustrabyteWalletFile;
    namespace W = A::DevelopmentWallet;
    const auto comma = request.find(',');
    if (request.size() > 55 || comma == std::string::npos ||
        request.find(',', comma + 1) != std::string::npos)
        throw std::runtime_error("Use -walletsign=ADDRESS,AMOUNT (decimal ABYTE)");
    const auto address = request.substr(0, comma);
    CAmount amount = 0;
    CScript destination;
    if (!W::DestinationScript(address, destination) ||
        !W::ParsePaymentAmount(request.substr(comma + 1), amount))
        throw std::runtime_error("Invalid development recipient or amount");
    if (AustrabytePrivateFile::DisableDumps() != 0)
        throw L::SystemError("disable development wallet process dumps");
    const auto params = X::Parameters(fund);
    auto view = LoadOfflineWalletView(db, fund, params);
    auto& tip = view.replay.history.back()->index;
    W::SigningResult signedPayment;
    {
        const auto password = F::Password("Development wallet passphrase: ");
        const auto keys = W::Decrypt(F::ReadRecord(root / F::WALLET_FILE), password);
        CValidationState state;
        if (!W::CreateSignedPayment(params, tip, *view.replay.coins, view.pool,
            view.confirmed, view.collateral, keys, address, amount, signedPayment, state))
            throw std::runtime_error("Development wallet signing failed: " + state.GetRejectReason());
    }
    if (!signedPayment.transaction || !X::CommittedMempoolContext(db, view.committed))
        throw std::runtime_error("Development wallet signing context changed");
    const auto& tx = *signedPayment.transaction;
    const auto hex = X::EncodePendingTransaction(tx);
    UniValue result(UniValue::VOBJ), inputs(UniValue::VARR);
    result.push_back(Pair("operation", "signed_development_transaction"));
    result.push_back(Pair("chain", A::Network::DEVELOPMENT_ID));
    result.push_back(Pair("ticker", A::Network::TICKER));
    result.push_back(Pair("development_only", true));
    result.push_back(Pair("broadcast", false));
    result.push_back(Pair("saved_to_mempool", false));
    result.push_back(Pair("inputs_reserved_by_signing", false));
    result.push_back(Pair("warning", "Development only. Repeated signing may select the same inputs. Revalidate before manual local submission."));
    WalletSnapshotInfo(result, view);
    result.push_back(Pair("recipient", address));
    if (signedPayment.changeAddress.empty())
        result.push_back(Pair("change_address", UniValue()));
    else
        result.push_back(Pair("change_address", signedPayment.changeAddress));
    for (const auto& in : tx.vin) {
        UniValue input(UniValue::VOBJ);
        input.push_back(Pair("txid", in.prevout.hash.GetHex()));
        input.push_back(Pair("vout", static_cast<uint64_t>(in.prevout.n)));
        inputs.push_back(input);
    }
    result.push_back(Pair("inputs", inputs));
    result.push_back(Pair("txid", tx.GetHash().GetHex()));
    result.push_back(Pair("hex", hex));
    result.push_back(Pair("bytes", static_cast<uint64_t>(hex.size() / 2)));
    result.push_back(Pair("fee_rate_atoms_per_kb", W::SIGNING_FEE_PER_KB));
    UniValue atoms(UniValue::VOBJ), decimal(UniValue::VOBJ);
    auto add = [&](const char* name, CAmount value) {
        atoms.push_back(Pair(name, value));
        decimal.push_back(Pair(name, WalletAmount(value)));
    };
    add("amount", signedPayment.amount);
    add("input_total", signedPayment.inputTotal);
    add("fee", signedPayment.fee);
    add("change", signedPayment.change);
    result.push_back(Pair("amounts_atoms", atoms));
    result.push_back(Pair("amounts_abyte", decimal));
    return result;
}

UniValue MempoolInfo(const X::DevelopmentMempool& pool, bool relay, bool persist,
                     const X::MempoolRestore& restored)
{
    UniValue result(UniValue::VOBJ);
    result.push_back(Pair("size", static_cast<uint64_t>(pool.Entries().size())));
    result.push_back(Pair("bytes", static_cast<uint64_t>(pool.Bytes())));
    result.push_back(Pair("total_fee_atoms", pool.Fees()));
    result.push_back(Pair("bestblockhash", pool.Tip().GetHex()));
    result.push_back(Pair("max_transactions", static_cast<uint64_t>(X::DEVELOPMENT_MEMPOOL_MAX_TXS)));
    result.push_back(Pair("max_bytes", static_cast<uint64_t>(X::DEVELOPMENT_MEMPOOL_MAX_BYTES)));
    result.push_back(Pair("persistent", persist));
    result.push_back(Pair("relay_enabled", relay));
    UniValue startup(UniValue::VOBJ);
    startup.push_back(Pair("snapshot_found", restored.found));
    startup.push_back(Pair("stale_tip", restored.staleTip));
    startup.push_back(Pair("restored", static_cast<uint64_t>(restored.restored)));
    startup.push_back(Pair("confirmed", static_cast<uint64_t>(restored.confirmed)));
    startup.push_back(Pair("rejected", static_cast<uint64_t>(restored.rejected)));
    result.push_back(Pair("startup_restore", startup));
    return result;
}

P::Snapshot PeerSnapshot(const X::OpenedChainstate& opened, const std::string& instance,
                         bool discovery, const std::vector<int>& hints,
                         bool relay, const X::DevelopmentMempool& mempool)
{
    static_assert(P::MAX_RELAY_TXS == X::DEVELOPMENT_MEMPOOL_MAX_TXS, "Relay count mismatch");
    static_assert(P::MAX_RELAY_TX_HEX == 2 * X::DEVELOPMENT_MEMPOOL_MAX_TX_BYTES, "Relay tx size mismatch");
    static_assert(P::MAX_RELAY_HEX == 2 * X::DEVELOPMENT_MEMPOOL_MAX_BYTES, "Relay byte budget mismatch");
    P::Snapshot snapshot;
    snapshot.chain = A::Network::DEVELOPMENT_ID;
    snapshot.instance = instance;
    snapshot.discovery = discovery;
    snapshot.hints = hints;
    snapshot.relay = relay;
    if (relay) {
        if (mempool.Tip() != opened.history.back()->hash)
            throw std::runtime_error("Development relay snapshot tip mismatch");
        snapshot.transactions = mempool.ExportTransactions();
    }
    size_t total = 0;
    for (size_t i = 0; i < opened.history.size(); ++i) {
        snapshot.hashes.push_back(opened.history[i]->hash.GetHex());
        if (!i) continue;
        auto hex = BlockHex(opened.history[i]->block);
        if (hex.size() > L::MAX_BLOCK_HEX || hex.size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development snapshot exceeds transport budget");
        total += hex.size();
        snapshot.headers.push_back(hex.substr(0, P::HEADER_HEX_SIZE));
        snapshot.blocks.push_back(std::move(hex));
    }
    return snapshot;
}

std::vector<std::string> PeerLocator(const X::OpenedChainstate& opened)
{
    std::vector<std::string> locator;
    for (auto it = opened.history.rbegin(); it != opened.history.rend(); ++it)
        locator.push_back((*it)->hash.GetHex());
    return locator;
}

struct VerifiedHeaders {
    size_t common{0};
    std::string ancestor;
    std::string tip;
    std::vector<std::string> headers;
    bool better{false};
};

void CheckPeerIdentity(const UniValue& packet, const X::OpenedChainstate& opened,
                       const std::string& instance)
{
    if (!packet.isObject() || !packet["protocol"].isNum() || packet["protocol"].get_int() != P::PROTOCOL ||
        !packet["instance"].isStr() || packet["instance"].get_str() != instance ||
        !packet["chain"].isStr() || packet["chain"].get_str() != A::Network::DEVELOPMENT_ID ||
        !packet["genesis"].isStr() || packet["genesis"].get_str() != opened.history.front()->hash.GetHex() ||
        !packet["ancestor"].isStr() || !P::CanonicalHash(packet["ancestor"].get_str()) ||
        !packet["tip"].isStr() || !P::CanonicalHash(packet["tip"].get_str()))
        throw std::runtime_error("Development peer identity, version or range invalid");
}

UniValue ReadPeerPacket(const std::string& bytes)
{
    UniValue reply;
    if (!reply.read(bytes) || !reply.isObject() ||
        reply.exists("error") || !reply["result"].isObject())
        throw std::runtime_error("Invalid development TCP peer response");
    return reply["result"];
}

struct PeerHello {
    std::string instance;
    std::vector<std::string> capabilities;
    std::vector<int> hints;
};

// This is compatibility negotiation, not cryptographic authentication.
// Instance and challenge bind the exchange to one live server process.
PeerHello NegotiatePeer(int port, const std::string& self, const X::OpenedChainstate& opened)
{
    const auto genesis = opened.history.front()->hash.GetHex();
    const auto challenge = GetRandHash().GetHex();
    const auto packet = ReadPeerPacket(P::Fetch(port, P::MakeHello(genesis, challenge),
                                                P::MAX_HELLO_RESPONSE));
    if (!packet["protocol"].isNum() || packet["protocol"].get_int() != P::PROTOCOL ||
        !packet["chain"].isStr() || packet["chain"].get_str() != A::Network::DEVELOPMENT_ID ||
        !packet["genesis"].isStr() || packet["genesis"].get_str() != genesis ||
        !packet["challenge"].isStr() || packet["challenge"].get_str() != challenge ||
        !packet["instance"].isStr() || !P::CanonicalHash(packet["instance"].get_str()) ||
        packet["instance"].get_str() == self ||
        !packet["listen_port"].isNum() || packet["listen_port"].get_int() != port)
        throw std::runtime_error("Development handshake identity, version or challenge invalid");
    PeerHello result;
    result.instance = packet["instance"].get_str();
    if (!packet["capabilities"].isArray() || packet["capabilities"].size() > 8 ||
        !packet["peer_hints"].isArray() || packet["peer_hints"].size() > P::MAX_PEERS)
        throw std::runtime_error("Development handshake capabilities or hints invalid");
    std::set<std::string> caps;
    for (const auto& item : packet["capabilities"].getValues()) {
        if (!item.isStr() || item.get_str().empty() || item.get_str().size() > 32 ||
            !caps.insert(item.get_str()).second)
            throw std::runtime_error("Development handshake capability invalid");
        result.capabilities.push_back(item.get_str());
    }
    if (!caps.count(P::HEADERS_CAP) || !caps.count(P::BLOCKS_CAP) ||
        (!caps.count(P::HINTS_CAP) && packet["peer_hints"].size()))
        throw std::runtime_error("Development handshake required capability missing");
    std::set<int> unique;
    for (const auto& item : packet["peer_hints"].getValues()) {
        if (!item.isNum()) throw std::runtime_error("Development peer hint is not a port");
        const int hint = item.get_int();
        if (hint < 1024 || hint > 65535 || hint == port || !unique.insert(hint).second)
            throw std::runtime_error("Development peer hint invalid");
        result.hints.push_back(hint);
    }
    return result;
}

std::vector<CTransactionRef> DecodePeerTransactions(const UniValue& packet,
    const X::OpenedChainstate& opened, const std::string& instance)
{
    CheckPeerIdentity(packet, opened, instance);
    const auto tip = opened.history.back()->hash.GetHex();
    if (packet["tip"].get_str() != tip || packet["ancestor"].get_str() != tip ||
        packet.exists("headers") || packet.exists("blocks") ||
        !packet["transactions"].isArray() || packet["transactions"].size() > P::MAX_RELAY_TXS)
        throw std::runtime_error("Development relay tip or transaction packet invalid");
    std::vector<std::string> encoded;
    size_t total = 0;
    for (const auto& item : packet["transactions"].getValues()) {
        if (!item.isStr() || item.get_str().size() > P::MAX_RELAY_TX_HEX ||
            item.get_str().size() > P::MAX_RELAY_HEX - total)
            throw std::runtime_error("Development relay transaction encoding exceeds budget");
        total += item.get_str().size();
        encoded.push_back(item.get_str());
    }
    return X::DecodeRelayTransactions(encoded);
}

std::string HeaderHex(const CBlockHeader& header)
{
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << header;
    return HexStr(stream.begin(), stream.end());
}

// Header-only validation. The temporary indexes use the exact development
// difficulty/time/PoW checks; never publish them or trust remote work.
VerifiedHeaders VerifyPeerHeaders(const UniValue& packet, const X::OpenedChainstate& opened,
                                  const std::string& instance)
{
    CheckPeerIdentity(packet, opened, instance);
    if (!packet["headers"].isArray() || packet.exists("blocks"))
        throw std::runtime_error("Development header response contains invalid payload");
    VerifiedHeaders result;
    result.ancestor = packet["ancestor"].get_str();
    result.tip = packet["tip"].get_str();
    while (result.common < opened.history.size() &&
           opened.history[result.common]->hash.GetHex() != result.ancestor)
        ++result.common;
    if (result.common == opened.history.size() ||
        packet["headers"].size() >= REPLAY_LIMIT - result.common)
        throw std::runtime_error("Development header ancestor or replay budget invalid");
    X::StoredHistory temporary;
    CBlockIndex* parent = &opened.history[result.common]->index;
    const auto now = GetTime();
    for (const auto& item : packet["headers"].getValues()) {
        if (!item.isStr() || item.get_str().size() != P::HEADER_HEX_SIZE || !IsHex(item.get_str()))
            throw std::runtime_error("Development header encoding invalid");
        const auto& hex = item.get_str();
        CDataStream stream(ParseHex(hex), SER_NETWORK, PROTOCOL_VERSION);
        CBlockHeader header;
        stream >> header;
        if (!stream.empty() || HeaderHex(header) != hex)
            throw std::runtime_error("Development header encoding noncanonical");
        auto entry = std::make_unique<X::StoredBlock>();
        entry->block = CBlock(header);
        entry->hash = header.GetHash();
        entry->index = CBlockIndex(header);
        entry->index.phashBlock = &entry->hash;
        entry->index.pprev = parent;
        entry->index.nHeight = parent->nHeight + 1;
        entry->index.BuildSkip();
        CValidationState state;
        if (!X::CheckHeader(entry->block, entry->index, now, state))
            throw std::runtime_error("Development header rejected: " + state.GetRejectReason());
        const auto work = GetBlockProof(entry->index);
        entry->index.nChainWork = parent->nChainWork + work;
        if (work == 0 || entry->index.nChainWork <= parent->nChainWork)
            throw std::runtime_error("Development header chainwork invalid");
        parent = &entry->index;
        temporary.push_back(std::move(entry));
        result.headers.push_back(hex);
    }
    if (parent->GetBlockHash().GetHex() != result.tip)
        throw std::runtime_error("Development header tip does not match sequence");
    result.better = parent->nChainWork > opened.history.back()->index.nChainWork;
    return result;
}

struct PeerDelta {
    std::vector<CBlock> candidate;
    uint64_t downloaded{0};
    uint64_t hexBytes{0};
};

// Bind each body to the exact header previously checked, with no change
// to the local chain until full body validation and branch selection.
PeerDelta DecodePeerBodies(const UniValue& packet, const X::OpenedChainstate& opened,
                           const VerifiedHeaders& verified, const std::string& instance)
{
    CheckPeerIdentity(packet, opened, instance);
    if (!verified.better || packet["ancestor"].get_str() != verified.ancestor ||
        packet["tip"].get_str() != verified.tip || !packet["blocks"].isArray() ||
        packet.exists("headers") || packet["blocks"].size() != verified.headers.size())
        throw std::runtime_error("Development peer body range differs from verified headers");
    PeerDelta delta;
    size_t total = 0;
    for (size_t i = 1; i <= verified.common; ++i) {
        const auto hex = BlockHex(opened.history[i]->block);
        if (hex.size() > L::MAX_BLOCK_HEX || hex.size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development local prefix exceeds budget");
        total += hex.size();
        delta.candidate.push_back(opened.history[i]->block);
    }
    size_t i = 0;
    for (const auto& item : packet["blocks"].getValues()) {
        if (!item.isStr() || item.get_str().size() > L::MAX_CHAIN_HEX - total)
            throw std::runtime_error("Development peer bodies exceed budget");
        const auto& hex = item.get_str();
        auto block = DecodeLocalBlock(hex);
        if (HeaderHex(block.GetBlockHeader()) != verified.headers[i++])
            throw std::runtime_error("Development block differs from verified header");
        total += hex.size();
        ++delta.downloaded;
        delta.hexBytes += hex.size();
        delta.candidate.push_back(std::move(block));
    }
    return delta;
}

struct PeerAttempt {
    int port;
    uint64_t successes{0};
    uint64_t failures{0};
    uint64_t downloaded{0};
    uint64_t hexBytes{0};
    uint64_t lastDownloaded{0};
    uint64_t verifiedHeaders{0};
    uint64_t bodyRequests{0};
    uint64_t lastHeaders{0};
    uint64_t handshakes{0};
    uint64_t relayPolls{0};
    uint64_t relayFailures{0};
    uint64_t relayReceived{0};
    uint64_t relayAccepted{0};
    uint64_t relayKnown{0};
    uint64_t relayRejected{0};
    std::string relayError;
    std::string instance;
    std::vector<std::string> capabilities;
    std::string ancestor;
    std::string lastError;
    bool lastSwitched{false};

    explicit PeerAttempt(int value) : port(value) {}

    UniValue Info() const
    {
        UniValue result(UniValue::VOBJ);
        result.push_back(Pair("port", port));
        result.push_back(Pair("sync_successes", successes));
        result.push_back(Pair("sync_failures", failures));
        result.push_back(Pair("downloaded_blocks", downloaded));
        result.push_back(Pair("downloaded_hex_bytes", hexBytes));
        result.push_back(Pair("last_downloaded_blocks", lastDownloaded));
        result.push_back(Pair("verified_headers", verifiedHeaders));
        result.push_back(Pair("block_requests", bodyRequests));
        result.push_back(Pair("last_verified_headers", lastHeaders));
        result.push_back(Pair("handshake_successes", handshakes));
        result.push_back(Pair("relay_polls", relayPolls));
        result.push_back(Pair("relay_failures", relayFailures));
        result.push_back(Pair("relay_received", relayReceived));
        result.push_back(Pair("relay_accepted", relayAccepted));
        result.push_back(Pair("relay_known", relayKnown));
        result.push_back(Pair("relay_rejected", relayRejected));
        result.push_back(Pair("relay_last_error", relayError));
        result.push_back(Pair("peer_instance", instance.empty() ? NullUniValue : UniValue(instance)));
        UniValue caps(UniValue::VARR);
        for (const auto& cap : capabilities) caps.push_back(cap);
        result.push_back(Pair("capabilities", caps));
        result.push_back(Pair("last_common_ancestor", ancestor.empty() ? NullUniValue : UniValue(ancestor)));
        result.push_back(Pair("last_error", lastError));
        result.push_back(Pair("last_switched", lastSwitched));
        return result;
    }
};

// The saved list is local configuration, not consensus data. Read/write
// only the committed raw key with no staged EvoDB transaction.
const std::string SAVED_PEERS_KEY = "abyte_saved_loopback_peers_v1";

void ValidatePeerPorts(const std::vector<int>& ports, int listenPort)
{
    if (ports.size() > P::MAX_PEERS)
        throw std::runtime_error("Excessive saved development peers");
    std::set<int> unique;
    for (const int port : ports) {
        if (port < 1024 || port > 65535 || port == listenPort || !unique.insert(port).second)
            throw std::runtime_error("Invalid, duplicate or self development peer");
    }
}

std::vector<int> ReadSavedPeers(CEvoDB& db)
{
    std::vector<int> ports;
    auto& raw = db.GetRawDB();
    if (raw.Exists(SAVED_PEERS_KEY) && !raw.Read(SAVED_PEERS_KEY, ports))
        throw std::runtime_error("Saved development peer list invalid");
    ValidatePeerPorts(ports, -1);
    return ports;
}

void SavePeers(CEvoDB& db, const std::vector<int>& ports, int listenPort)
{
    ValidatePeerPorts(ports, listenPort);
    if (!db.GetCurTransaction().IsClean() || db.GetMemoryUsage() != 0 ||
        !db.GetRawDB().Write(SAVED_PEERS_KEY, ports, true))
        throw std::runtime_error("Unable to save committed development peer list");
}

struct PeerStatus {
    int listenPort{-1};
    bool persistent{false};
    bool discovery{false};
    bool relay{false};
    std::vector<PeerAttempt> outbound;
    // Hints are unverified and volatile, not automatically dialed or saved.
    std::map<int, int> hints;

    std::vector<int> Advertised() const
    {
        std::vector<int> ports;
        if (discovery) {
            for (const auto& peer : outbound)
                if (peer.successes && peer.lastError.empty() && !peer.instance.empty())
                    ports.push_back(peer.port);
        }
        return ports;
    }

    void Learn(const PeerHello& hello, int source)
    {
        if (!discovery) return;
        for (const int port : hello.hints) {
            if (port == listenPort || port == source ||
                std::any_of(outbound.begin(), outbound.end(),
                    [&](const PeerAttempt& p) { return p.port == port; }))
                continue;
            if (hints.size() < P::MAX_HINTS && !hints.count(port))
                hints.emplace(port, source);
        }
    }
    std::string lastError;
    bool lastSwitched{false};

    UniValue Info() const
    {
        UniValue result(UniValue::VOBJ), details(UniValue::VARR);
        uint64_t successes = 0, failures = 0, downloaded = 0, hexBytes = 0;
        for (const auto& peer : outbound) {
            successes += peer.successes;
            failures += peer.failures;
            downloaded += peer.downloaded;
            hexBytes += peer.hexBytes;
            details.push_back(peer.Info());
        }
        result.push_back(Pair("loopback_only", true));
        result.push_back(Pair("protocol", P::PROTOCOL));
        result.push_back(Pair("persistent_peers", persistent));
        result.push_back(Pair("discovery_enabled", discovery));
        result.push_back(Pair("relay_enabled", relay));
        UniValue candidates(UniValue::VARR);
        for (const auto& hint : hints) {
            UniValue entry(UniValue::VOBJ);
            entry.push_back(Pair("port", hint.first));
            entry.push_back(Pair("learned_from_port", hint.second));
            entry.push_back(Pair("verified", false));
            candidates.push_back(entry);
        }
        result.push_back(Pair("discovered_peers", candidates));
        result.push_back(Pair("listen_port", listenPort < 0 ? NullUniValue : UniValue(listenPort)));
        // Retain the old single-peer field for existing local CLI callers.
        result.push_back(Pair("sync_port", outbound.size() == 1 ? UniValue(outbound[0].port) : NullUniValue));
        result.push_back(Pair("sync_successes", successes));
        result.push_back(Pair("sync_failures", failures));
        result.push_back(Pair("downloaded_blocks", downloaded));
        result.push_back(Pair("downloaded_hex_bytes", hexBytes));
        result.push_back(Pair("last_error", lastError));
        result.push_back(Pair("last_switched", lastSwitched));
        result.push_back(Pair("peers", details));
        return result;
    }
};

void Serve(const fs::path& root, CEvoDB& db, const A::Coinbase::Script& fund,
           X::OpenedChainstate& opened, int listenPort, std::vector<int> syncPorts, bool persistent,
           bool discovery, bool relay, bool persistMempool, const ReadOnlyWallet& wallet)
{
    std::signal(SIGINT, SignalStop);
    std::signal(SIGTERM, SignalStop);
    X::DevelopmentMempool mempool;
    const auto mempoolParams = X::Parameters(fund);
    X::MempoolRestore restored;
    auto publishMempool = [&](X::DevelopmentMempool candidate) {
        // Never acknowledge or advertise a changed persistent pool until
        // its local record is written. A failed/uncertain write stops the
        // process so the next startup can independently revalidate it.
        try {
            if (persistMempool && !X::SaveMempool(db, candidate))
                throw std::runtime_error("Development mempool persistence failed");
            mempool = std::move(candidate);
        } catch (...) {
            stopping = 1;
            throw;
        }
    };
    auto revalidateMempool = [&]() {
        CValidationState state;
        // An unexpected internal failure after a committed chain change
        // must stop service rather than expose a stale pool.
        try {
            auto candidate = mempool;
            if (!candidate.Revalidate(mempoolParams, opened.history.back()->index,
                *opened.coins, ConfirmedTransactions(opened), state))
                throw std::runtime_error("Development mempool revalidation failed: " + state.GetRejectReason());
            publishMempool(std::move(candidate));
        } catch (...) {
            stopping = 1;
            throw;
        }
    };
    if (persistMempool) {
        X::DevelopmentMempool candidate;
        CValidationState state;
        if (!X::LoadMempool(db, mempoolParams, opened.history.back()->index,
            *opened.coins, ConfirmedTransactions(opened), candidate, restored, state))
            throw std::runtime_error("Development mempool restore failed: " + state.GetRejectReason());
        // Normalize a stale snapshot to the recovered committed chain.
        // The listener has not started, and a corrupt record is preserved.
        publishMempool(std::move(candidate));
    } else {
        // Explicit opt-out ignores, but does not overwrite, the saved key.
        revalidateMempool();
    }
    PeerStatus peers;
    peers.persistent = persistent;
    peers.discovery = discovery;
    peers.relay = relay;
    const auto instance = GetRandHash().GetHex();
    // -persistpeers explicitly opts in. With no explicit peer ports it
    // reloads the saved list; ordinary startup never activates saved peers.
    const bool replaceSaved = persistent && !syncPorts.empty();
    if (persistent && syncPorts.empty()) syncPorts = ReadSavedPeers(db);
    ValidatePeerPorts(syncPorts, listenPort);
    for (const int port : syncPorts) peers.outbound.emplace_back(port);
    std::unique_ptr<P::Server> server;
    if (listenPort >= 0) {
        server = std::make_unique<P::Server>(listenPort,
            PeerSnapshot(opened, instance, discovery, peers.Advertised(), relay, mempool));
        peers.listenPort = server->Port();
        if (std::find(syncPorts.begin(), syncPorts.end(), peers.listenPort) != syncPorts.end())
            throw std::runtime_error("Cannot synchronise from this node's own peer port");
    }
    auto refreshSnapshot = [&]() {
        if (server) server->Publish(PeerSnapshot(opened, instance, discovery, peers.Advertised(), relay, mempool));
    };
    Listener listener(root);
    if (replaceSaved) SavePeers(db, syncPorts, peers.listenPort);
    auto nextPull = P::Clock::now();
    size_t nextPeer = 0;
    while (!stopping) {
        if (server && !server->Healthy())
            throw std::runtime_error("Development loopback listener failed");
        // One bounded attempt per interval. Round-robin selection ensures
        // a failing peer never prevents attempts to the other peers.
        if (!peers.outbound.empty() && P::Clock::now() >= nextPull) {
            auto& peer = peers.outbound[nextPeer];
            nextPeer = (nextPeer + 1) % peers.outbound.size();
            try {
                peer.lastDownloaded = 0;
                peer.lastHeaders = 0;
                peer.lastSwitched = false;
                peer.instance.clear();
                peer.capabilities.clear();
                const auto hello = NegotiatePeer(peer.port, instance, opened);
                ++peer.handshakes;
                peer.instance = hello.instance;
                peer.capabilities = hello.capabilities;
                const auto packet = ReadPeerPacket(P::Fetch(peer.port,
                    P::MakeRequest(hello.instance, PeerLocator(opened)), P::MAX_HEADER_RESPONSE));
                const auto verified = VerifyPeerHeaders(packet, opened, hello.instance);
                peer.lastHeaders = verified.headers.size();
                peer.verifiedHeaders += verified.headers.size();
                peer.ancestor = verified.ancestor;
                if (verified.better) {
                    ++peer.bodyRequests;
                    const auto bodies = ReadPeerPacket(P::Fetch(peer.port,
                        P::MakeBlockRequest(hello.instance, verified.ancestor, verified.tip), L::MAX_RESPONSE));
                    const auto delta = DecodePeerBodies(bodies, opened, verified, hello.instance);
                    const auto result = ApplyChain(db, fund, opened, delta.candidate);
                    peer.lastSwitched = result["switched"].get_bool();
                    if (!peer.lastSwitched)
                        throw std::runtime_error("Verified higher-work candidate was not activated");
                    revalidateMempool();
                    refreshSnapshot();
                    peer.downloaded += delta.downloaded;
                    peer.hexBytes += delta.hexBytes;
                    peer.lastDownloaded = delta.downloaded;
                }
                ++peer.successes;
                peer.lastError.clear();
                peers.Learn(hello, peer.port);
                // Optional, same-tip pull only. A relay failure is not a
                // chain-sync failure and cannot undo a committed block.
                if (relay && !stopping && verified.tip == opened.history.back()->hash.GetHex() &&
                    std::find(hello.capabilities.begin(), hello.capabilities.end(), P::RELAY_CAP) != hello.capabilities.end()) {
                    ++peer.relayPolls;
                    try {
                        const auto packet = ReadPeerPacket(P::Fetch(peer.port,
                            P::MakeRelayRequest(hello.instance, verified.tip), P::MAX_RELAY_RESPONSE));
                        const auto txs = DecodePeerTransactions(packet, opened, hello.instance);
                        X::RelayImport counts;
                        CValidationState state;
                        auto candidate = mempool;
                        if (!candidate.Import(mempoolParams, opened.history.back()->index,
                            *opened.coins, ConfirmedTransactions(opened), txs, counts, state))
                            throw std::runtime_error("Development relay import failed: " + state.GetRejectReason());
                        if (counts.accepted) publishMempool(std::move(candidate));
                        peer.relayReceived += txs.size();
                        peer.relayAccepted += counts.accepted;
                        peer.relayKnown += counts.known;
                        peer.relayRejected += counts.rejected;
                        peer.relayError.clear();
                        if (counts.accepted) refreshSnapshot();
                    } catch (const std::exception& e) {
                        ++peer.relayFailures;
                        peer.relayError = std::string(e.what()).substr(0, 512);
                    }
                }
            } catch (const std::exception& e) {
                ++peer.failures;
                peer.lastError = std::string(e.what()).substr(0, 512);
                peer.lastSwitched = false;
                peer.lastDownloaded = 0;
                peer.ancestor.clear();
            }
            if (discovery && !stopping) refreshSnapshot();
            peers.lastError = peer.lastError;
            peers.lastSwitched = peer.lastSwitched;
            nextPull = P::Clock::now() + std::chrono::seconds(1);
        }
        if (stopping) break;
        #if defined(_WIN32)
        auto client = listener.Accept(200);
        if (!client) continue;
        #else
        pollfd ready{listener.Get(), POLLIN, 0};
        const int count = ::poll(&ready, 1, 200);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw L::SystemError("poll development control socket");
        if (!count) continue;
        if (!(ready.revents & POLLIN))
            throw std::runtime_error("Development control listener unavailable");
        L::FD client(AustrabytePosix::Accept(listener.Get()));
        if (client.Get() < 0 && errno == EINTR) continue;
        if (client.Get() < 0) throw L::SystemError("accept development control request");
        #endif
        try {
            #if !defined(_WIN32)
            L::SetSocketTimeouts(client.Get());
            // Also authenticate the owner using the platform kernel credentials.
            if (!AustrabytePosix::OwningPeer(client.Get()))
                throw std::runtime_error("Development control peer is not the owning user");
            #endif
            UniValue response(UniValue::VOBJ);
            try {
                const auto command = L::ReadLine(client.Get(), L::MAX_REQUEST);
                const auto prior = opened.history.back()->hash;
                if (command == "getdashboardinfo") {
                    // One foreground-thread snapshot; never combine balances
                    // and chain/pool state from different tip generations.
                    UniValue dashboard(UniValue::VOBJ), pending(UniValue::VARR);
                    dashboard.push_back(Pair("chain", Info(opened, wallet.Enabled())));
                    dashboard.push_back(Pair("wallet", wallet.Enabled() ?
                        LiveWalletBalance(wallet, db, mempoolParams, opened, mempool, persistMempool) : NullUniValue));
                    dashboard.push_back(Pair("mempool", MempoolInfo(mempool, relay, persistMempool, restored)));
                    dashboard.push_back(Pair("peers", peers.Info()));
                    for (const auto& entry : mempool.Entries())
                        pending.push_back(entry.tx->GetHash().GetHex());
                    dashboard.push_back(Pair("pending", pending));
                    response.push_back(Pair("result", dashboard));
                } else if (command == "getwalletinfo" || command == "getbalance") {
                    response.push_back(Pair("result", LiveWalletBalance(wallet, db, mempoolParams,
                        opened, mempool, persistMempool)));
                } else if (command == "getblockchaininfo") {
                    response.push_back(Pair("result", Info(opened, wallet.Enabled())));
                } else if (command == "getmempoolinfo") {
                    response.push_back(Pair("result", MempoolInfo(mempool, relay, persistMempool, restored)));
                } else if (command == "getrawmempool") {
                    UniValue ids(UniValue::VARR);
                    for (const auto& entry : mempool.Entries())
                        ids.push_back(entry.tx->GetHash().GetHex());
                    response.push_back(Pair("result", ids));
                } else if (command.compare(0, 19, "sendrawtransaction ") == 0) {
                    const auto tx = X::DecodePendingTransaction(command.substr(19));
                    CValidationState state;
                    auto candidate = mempool;
                    if (!candidate.Admit(mempoolParams, opened.history.back()->index,
                        *opened.coins, ConfirmedTransactions(opened), tx, state))
                        throw std::runtime_error("Development transaction rejected: " + state.GetRejectReason());
                    publishMempool(std::move(candidate));
                    if (relay) refreshSnapshot();
                    response.push_back(Pair("result", tx->GetHash().GetHex()));
                } else if (command == "getpeerinfo") {
                    response.push_back(Pair("result", peers.Info()));
                } else if (command.compare(0, 8, "addpeer ") == 0 ||
                           command.compare(0, 11, "removepeer ") == 0) {
                    if (!persistent)
                        throw std::runtime_error("Peer changes require -persistpeers");
                    const bool add = command.compare(0, 8, "addpeer ") == 0;
                    const int port = P::ParsePort(command.substr(add ? 8 : 11), false);
                    auto next = peers.outbound;
                    const auto it = std::find_if(next.begin(), next.end(),
                        [&](const PeerAttempt& p) { return p.port == port; });
                    if (add) {
                        if (it != next.end()) throw std::runtime_error("Peer already configured");
                        next.emplace_back(port);
                    } else {
                        if (it == next.end()) throw std::runtime_error("Peer not configured");
                        next.erase(it);
                    }
                    std::vector<int> ports;
                    for (const auto& p : next) ports.push_back(p.port);
                    SavePeers(db, ports, peers.listenPort);
                    peers.outbound = std::move(next);
                    peers.hints.erase(port);
                    // Do not retain hints sourced from a removed peer.
                    if (!add) {
                        for (auto it = peers.hints.begin(); it != peers.hints.end();) {
                            if (it->second == port) it = peers.hints.erase(it);
                            else ++it;
                        }
                    }
                    if (discovery) refreshSnapshot();
                    nextPeer = 0;
                    nextPull = P::Clock::now();
                    response.push_back(Pair("result", peers.Info()));
                } else {
                    const auto result = Dispatch(command, root, db, fund, opened);
                    if (opened.history.back()->hash != prior) {
                        revalidateMempool();
                        refreshSnapshot();
                    }
                    response.push_back(Pair("result", result));
                }
            } catch (const std::exception& e) {
                response.push_back(Pair("error", std::string(L::APPLICATION) + ": " + e.what()));
            }
            L::SendAll(client.Get(), response.write() + "\n");
        } catch (const std::exception&) {
            // A failed local request cannot stop or corrupt the node.
        }
    }
}
} // namespace

int main(int argc, char* argv[])
{
    if (argc == 2 && (std::string(argv[1]) == "-help" || std::string(argv[1]) == "--help")) {
        std::cout << "AustraByte isolated development node (no real funds or public network)\n"
                  << "Usage: austrabyted -datadir=/absolute/private/path [-init|-check]\n"
                  << "Suggested directory: $HOME/.austrabyte-development (explicit canonical path required).\n"
                  << "No default directory or configuration file is loaded; -conf is unsupported.\n"
                  << "-init creates genesis in a new empty owner-only directory and exits.\n"
                  << "-check verifies/rebuilds chainstate and exits. Default: foreground local control.\n"
                  << "-peerlisten=PORT enables read-only TCP export on 127.0.0.1 (0 selects a port).\n"
                  << "-peerport=PORT automatically pulls verified missing blocks from a 127.0.0.1 peer (repeat up to 4).\n"
                  << "-persistpeers opts in to saving/loading the peer list and local addpeer/removepeer commands.\n"
                  << "-discoverpeers opts in to sharing checked local ports and listing unverified peer hints.\n"
                  << "-relaytx opts in to bounded same-tip transaction pulls and read-only pending export.\n"
                  << "-nopersistmempool ignores the saved pending pool for this run, without modifying it.\n"
                  << "-walletreadonly authenticates the wallet via stdin at startup; local getwalletinfo/getbalance only.\n"
                  << "Offline development wallet modes (stop the node first; passphrase via stdin):\n"
                  << "  -walletcreate, -walletnewaddress, -walletinfo, -walletbalance\n"
                  << "  -walletsign=ADDRESS,AMOUNT (decimal ABYTE, offline signed hex only)\n"
                  << "  -walletbackup=/absolute/private/path, -walletverifybackup=/absolute/private/path\n"
                  << "  -walletrestore=/absolute/private/path (new wallet only)\n";
        return 0;
    }
    try {
        std::string directory;
        std::string mode, backupName, paymentRequest;
        int listenPort = -1;
        std::vector<int> syncPorts;
        bool persistent = false, discovery = false, relay = false, persistMempool = true;
        bool walletReadOnly = false;
        for (int i = 1; i < argc; ++i) {
            const std::string arg(argv[i]);
            if (arg.compare(0, 9, "-datadir=") == 0 && directory.empty() && arg.size() > 9)
                directory = arg.substr(9);
            else if ((arg == "-init" || arg == "-check" || arg == "-walletcreate" ||
                      arg == "-walletnewaddress" || arg == "-walletinfo" ||
                      arg == "-walletbalance") && mode.empty())
                mode = arg;
            else if (mode.empty() && arg.compare(0, 12, "-walletsign=") == 0) {
                mode = "-walletsign";
                paymentRequest = arg.substr(12);
            }
            else if (mode.empty() && (arg.compare(0, 14, "-walletbackup=") == 0 ||
                     arg.compare(0, 20, "-walletverifybackup=") == 0 ||
                     arg.compare(0, 15, "-walletrestore=") == 0)) {
                const auto split = arg.find('=');
                mode = arg.substr(0, split);
                backupName = arg.substr(split + 1);
                if (backupName.empty()) throw std::runtime_error("Missing wallet backup path");
            }
            else if (arg.compare(0, 12, "-peerlisten=") == 0 && listenPort < 0)
                listenPort = P::ParsePort(arg.substr(12), true);
            else if (arg == "-persistpeers" && !persistent)
                persistent = true;
            else if (arg == "-discoverpeers" && !discovery)
                discovery = true;
            else if (arg == "-relaytx" && !relay)
                relay = true;
            else if (arg == "-walletreadonly" && !walletReadOnly)
                walletReadOnly = true;
            else if (arg == "-nopersistmempool" && persistMempool)
                persistMempool = false;
            else if (arg.compare(0, 10, "-peerport=") == 0) {
                const int port = P::ParsePort(arg.substr(10), false);
                if (syncPorts.size() >= P::MAX_PEERS ||
                    std::find(syncPorts.begin(), syncPorts.end(), port) != syncPorts.end())
                    throw std::runtime_error("Duplicate or excessive development peers");
                syncPorts.push_back(port);
            } else throw std::runtime_error("Unsupported or duplicate development option: " + arg);
        }
        if (!mode.empty() && walletReadOnly)
            throw std::runtime_error("-walletreadonly requires foreground development operation");
        if (!mode.empty() && (listenPort >= 0 || !syncPorts.empty() || persistent || discovery || relay || !persistMempool))
            throw std::runtime_error("Peer options require foreground development operation");
        if (std::find(syncPorts.begin(), syncPorts.end(), listenPort) != syncPorts.end())
            throw std::runtime_error("Cannot synchronise from this node's own peer port");
#if !defined(_WIN32)
        ::umask(0077);
#endif
        const auto root = L::CheckRoot(directory);
        if (mode == "-init") L::RequireEmptyForInit(root);
        else if (!L::HasIdentity(root))
            throw std::runtime_error("Not an initialised AustraByte development datadir; use -init on a new empty directory");
        L::RootLock lock(root);
        if (mode == "-init") L::RequireEmptyForInit(root);
        else if (!L::HasIdentity(root))
            throw std::runtime_error("Development identity changed");

        // Initialise only the native primitives used by the offline
        // connector. Legacy regtest params satisfy inherited helpers;
        // the actual genesis/consensus always come from X::Parameters.
        // Never read Yerbas configuration or use a default data directory.
        #if defined(_WIN32)
        if ((walletReadOnly || mode.compare(0, 7, "-wallet") == 0) &&
            AustrabytePrivateFile::DisableDumps() != 0)
            throw std::runtime_error("Unable to establish private wallet memory protection");
        #endif
        fPrintToDebugLog = false;
        fPrintToConsole = false;
        SetupEnvironment();
        SHA256AutoDetect();
        RandomInit();
        CryptoContext crypto;
        ECCVerifyHandle verify;
        // Key-only wallet operations do not open chainstate. Balance
        // queries use the same lock but need the full validation context.
        if (mode.compare(0, 7, "-wallet") == 0 &&
            mode != "-walletbalance" && mode != "-walletsign") {
            std::cout << AustrabyteWalletFile::Run(root, mode, backupName).write(2) << std::endl;
            return 0;
        }
        // Authenticate before opening the committed stores or listeners.
        ReadOnlyWallet wallet;
        if (walletReadOnly) wallet = LoadReadOnlyWallet(root);
        if (!BLSInit()) throw std::runtime_error("BLS initialisation failed");
        gArgs.ForceSetArg("-datadir", root.string());
        SelectParams(CBaseChainParams::REGTEST);
        InitSignatureCache();
        InitScriptExecutionCache();
        const auto fund = FixtureFund();
        if (mode == "-init") Provision(root, fund);

        const auto evoPath = root / "abyte-evodb";
        if (!fs::is_directory(fs::symlink_status(evoPath)))
            throw std::runtime_error("Committed development EvoDB directory missing");
        CEvoDB db(evoPath, 1 << 20, false, false);
        if (mode == "-walletbalance") {
            std::cout << OfflineWalletBalance(root, db, fund).write(2) << std::endl;
            return 0;
        }
        if (mode == "-walletsign") {
            std::cout << OfflineWalletSign(root, db, fund, paymentRequest).write(2) << std::endl;
            return 0;
        }
        X::OpenedChainstate opened;
        CValidationState state;
        if (!X::OpenRecoveredChainstate(db, root, fund, GetTime(), REPLAY_LIMIT, opened, state))
            throw std::runtime_error("Development chainstate startup failed: " + state.GetRejectReason());
        if (mode == "-init") L::WriteIdentity(root);
        if (mode == "-init" || mode == "-check") {
            std::cout << Info(opened).write(2) << std::endl;
        } else {
            Serve(root, db, fund, opened, listenPort, syncPorts, persistent, discovery, relay, persistMempool, wallet);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "austrabyted: " << e.what() << std::endl;
        return 1;
    }
}

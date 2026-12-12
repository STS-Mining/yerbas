// Distributed under the MIT software license, see COPYING.
// Independent, private, development-only process. Never starts Yerbas
// AppInit, HTTP RPC, peer networking, wallets or the public chain.
#if defined(HAVE_CONFIG_H)
#include "config/yerbas-config.h"
#endif
#include "austrabyte_local_control.h"
#include "consensus/austrabyte_native_startup.h"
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
#include <poll.h>

namespace A = AustrabyteConsensus;
namespace X = AustrabyteConsensus::Development;
namespace D = AustrabyteConsensus::Smartnodes::Persistence;
namespace L = AustrabyteLocal;

namespace {
constexpr size_t REPLAY_LIMIT = 256; // Bounded initial runtime, includes genesis.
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

UniValue Info(const X::OpenedChainstate& opened)
{
    const auto& tip = *opened.history.back();
    UniValue result(UniValue::VOBJ);
    result.push_back(Pair("chain", A::Network::DEVELOPMENT_ID));
    result.push_back(Pair("ticker", A::Network::TICKER));
    result.push_back(Pair("development_only", true));
    result.push_back(Pair("networkactive", false));
    result.push_back(Pair("wallet_enabled", false));
    result.push_back(Pair("mining_enabled", false));
    result.push_back(Pair("blocks", tip.index.nHeight));
    result.push_back(Pair("bestblockhash", tip.hash.GetHex()));
    result.push_back(Pair("genesis", opened.history.front()->hash.GetHex()));
    result.push_back(Pair("chainwork", tip.index.nChainWork.GetHex()));
    result.push_back(Pair("coin_generation", opened.generation));
    result.push_back(Pair("recovered", opened.recovered));
    result.push_back(Pair("replay_limit_including_genesis", static_cast<int>(REPLAY_LIMIT)));
    return result;
}

UniValue Dispatch(const std::string& command, const X::OpenedChainstate& opened)
{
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
class Listener {
    L::FD fd;
    fs::path path;
public:
    explicit Listener(const fs::path& root) {
        L::CheckSocketPath(root, true);
        fd.Reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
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

void Serve(const fs::path& root, const X::OpenedChainstate& opened)
{
    std::signal(SIGINT, SignalStop);
    std::signal(SIGTERM, SignalStop);
    Listener listener(root);
    while (!stopping) {
        pollfd ready{listener.Get(), POLLIN, 0};
        const int count = ::poll(&ready, 1, 200);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw L::SystemError("poll development control socket");
        if (!count) continue;
        if (!(ready.revents & POLLIN))
            throw std::runtime_error("Development control listener unavailable");
        L::FD client(::accept4(listener.Get(), nullptr, nullptr, SOCK_CLOEXEC));
        if (client.Get() < 0 && errno == EINTR) continue;
        if (client.Get() < 0) throw L::SystemError("accept development control request");
        try {
            L::SetSocketTimeouts(client.Get());
            // The root is mode 0700. Also verify the Linux peer credentials.
            ucred peer{};
            socklen_t length = sizeof(peer);
            if (::getsockopt(client.Get(), SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 ||
                length != sizeof(peer) || peer.uid != ::geteuid())
                throw std::runtime_error("Development control peer is not the owning user");
            UniValue response(UniValue::VOBJ);
            try {
                response.push_back(Pair("result", Dispatch(L::ReadLine(client.Get(), 128), opened)));
            } catch (const std::exception& e) {
                response.push_back(Pair("error", std::string(e.what())));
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
        std::cout << "AustraByte isolated Linux development node (no real funds or public network)\n"
                  << "Usage: austrabyted -datadir=/absolute/private/path [-init|-check]\n"
                  << "-init creates genesis in a new empty mode-0700 directory and exits.\n"
                  << "-check verifies/rebuilds chainstate and exits. Default: foreground local control.\n";
        return 0;
    }
    try {
        std::string directory;
        std::string mode;
        for (int i = 1; i < argc; ++i) {
            const std::string arg(argv[i]);
            if (arg.compare(0, 9, "-datadir=") == 0 && directory.empty() && arg.size() > 9)
                directory = arg.substr(9);
            else if ((arg == "-init" || arg == "-check") && mode.empty())
                mode = arg;
            else throw std::runtime_error("Unsupported or duplicate development option: " + arg);
        }
        ::umask(0077);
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
        fPrintToDebugLog = false;
        fPrintToConsole = false;
        SetupEnvironment();
        SHA256AutoDetect();
        RandomInit();
        CryptoContext crypto;
        ECCVerifyHandle verify;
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
        X::OpenedChainstate opened;
        CValidationState state;
        if (!X::OpenRecoveredChainstate(db, root, fund, GetTime(), REPLAY_LIMIT, opened, state))
            throw std::runtime_error("Development chainstate startup failed: " + state.GetRejectReason());
        if (mode == "-init") L::WriteIdentity(root);
        if (mode == "-init" || mode == "-check") {
            std::cout << Info(opened).write(2) << std::endl;
        } else {
            Serve(root, opened);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "austrabyted: " << e.what() << std::endl;
        return 1;
    }
}

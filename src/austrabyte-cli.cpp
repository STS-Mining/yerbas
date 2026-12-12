// Distributed under the MIT software license, see COPYING.
// Linux-only private development CLI, never connects to inherited RPC.
#if defined(HAVE_CONFIG_H)
#include "config/yerbas-config.h"
#endif
#include "austrabyte_local_control.h"
#include <univalue.h>
#include <iostream>

namespace L = AustrabyteLocal;

int main(int argc, char* argv[])
{
    if (argc == 2 && (std::string(argv[1]) == "-help" || std::string(argv[1]) == "--help")) {
        std::cout << "AustraByte isolated development CLI\n"
                  << "Usage: austrabyte-cli -datadir=/absolute/private/path command\n"
                  << "Commands: getblockchaininfo, getblockcount, getbestblockhash, stop\n";
        return 0;
    }
    try {
        if (argc != 3 || std::string(argv[1]).compare(0, 9, "-datadir=") != 0)
            throw std::runtime_error("Use -datadir=/absolute/private/path and one command");
        const std::string command(argv[2]);
        if (command.empty() || command.size() > 128 || command.find_first_of("\r\n") != std::string::npos)
            throw std::runtime_error("Invalid development command");
        const auto root = L::CheckRoot(std::string(argv[1]).substr(9));
        if (!L::HasIdentity(root)) throw std::runtime_error("Not an AustraByte development datadir");
        L::CheckSocketPath(root, false);
        L::FD fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
        if (fd.Get() < 0) throw L::SystemError("create development control client");
        L::SetSocketTimeouts(fd.Get());
        const auto address = L::SocketAddress(root);
        if (::connect(fd.Get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
            throw L::SystemError("connect to development node");
        ucred peer{};
        socklen_t length = sizeof(peer);
        if (::getsockopt(fd.Get(), SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 ||
            length != sizeof(peer) || peer.uid != ::geteuid())
            throw std::runtime_error("Development control server is not the owning user");
        L::SendAll(fd.Get(), command + "\n");
        UniValue reply;
        if (!reply.read(L::ReadLine(fd.Get(), 65536)) || !reply.isObject())
            throw std::runtime_error("Invalid development control reply");
        if (reply.exists("error"))
            throw std::runtime_error(reply["error"].get_str());
        if (!reply.exists("result")) throw std::runtime_error("Missing development control result");
        const auto& result = reply["result"];
        std::cout << (result.isStr() ? result.get_str() : result.write(2)) << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "austrabyte-cli: " << e.what() << std::endl;
        return 1;
    }
}

// Distributed under the MIT software license, see COPYING.
// Linux-only private development CLI, never connects to inherited RPC.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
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
                  << "Suggested directory: $HOME/.austrabyte-development (explicit canonical path required).\n"
                  << "No default directory or configuration file is loaded; -conf is unsupported.\n"
                  << "Commands: getblockchaininfo, getblockcount, getbestblockhash, getchain, getpeerinfo, stop\n"
                  << "            syncfrom /absolute/peer/datadir, submitblock hex (development only)\n"
                  << "            addpeer PORT, removepeer PORT (requires -persistpeers)\n"
                  << "            getmempoolinfo, getrawmempool, sendrawtransaction HEX (local only)\n"
                  << "            getwalletinfo, getbalance (requires daemon -walletreadonly; read-only)\n";
        std::cout << "            getdashboardinfo (one same-user read-only snapshot; no keys or spending)\n";
        return 0;
    }
    try {
        if ((argc != 3 && argc != 4) || std::string(argv[1]).compare(0, 9, "-datadir=") != 0)
            throw std::runtime_error("Use -datadir=/absolute/private/path command [argument]");
        std::string command(argv[2]);
        const bool needsArg = command == "syncfrom" || command == "submitblock" ||
                              command == "addpeer" || command == "removepeer" ||
                              command == "sendrawtransaction";
        if ((needsArg && argc != 4) || (!needsArg && argc != 3))
            throw std::runtime_error("Incorrect number of development command arguments");
        if (needsArg) command += " " + std::string(argv[3]);
        if (command.empty() || command.size() > L::MAX_REQUEST || command.find_first_of("\r\n") != std::string::npos)
            throw std::runtime_error("Invalid development command");
        const auto root = L::CheckRoot(std::string(argv[1]).substr(9));
        L::FD fd;
        L::ConnectControl(root, fd, 30);
        L::SendAll(fd.Get(), command + "\n");
        UniValue reply;
        if (!reply.read(L::ReadLine(fd.Get(), L::MAX_RESPONSE)) || !reply.isObject())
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

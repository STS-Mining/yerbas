// Distributed under the MIT software license, see COPYING.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
#endif
#include "austrabytedevelopmentwindow.h"
#include "austrabyte_local_control.h"
#include <QApplication>
#include "austrabyteqtplugins.h"
#include <iostream>
#include <string>

int main(int argc, char* argv[])
{
    if (argc == 2 && (std::string(argv[1]) == "-help" || std::string(argv[1]) == "--help")) {
        std::cout << "AustraByte private development Qt wallet (read-only)\n"
                  << "Usage: austrabyte-qt -datadir=/absolute/private/path\n"
                  << "Connects only to an already running same-user AustraByte development node.\n"
                  << "Explicit canonical directory required; no config, default path or wallet migration.\n"
                  << "The node must enable authenticated read-only wallet access to display balances.\n";
        return 0;
    }
    if (argc != 2 || std::string(argv[1]).compare(0, 9, "-datadir=") != 0 || std::string(argv[1]).size() <= 9) {
        std::cerr << "austrabyte-qt: Use -datadir=/absolute/private/path; no configuration file is supported\n";
        return 1;
    }
    const auto directory = QString::fromLocal8Bit(argv[1] + 9);
    try {
        const auto root = AustrabyteLocal::CheckRoot(directory.toStdString());
        if (!AustrabyteLocal::HasIdentity(root))
            throw std::runtime_error("Select an initialized AustraByte development directory");
    } catch (const std::exception& error) {
        std::cerr << "austrabyte-qt: " << error.what() << std::endl;
        return 1;
    }
    // Never enter the inherited Qt main, settings, payment handler or AppInit.
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("AustraByte Development");
    QCoreApplication::setApplicationName("AustraByte Development");
    QCoreApplication::setApplicationVersion("development");
    AustraByteDevelopmentWindow window(directory);
    window.show();
    return app.exec();
}

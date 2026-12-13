// Distributed under the MIT software license, see COPYING.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
#endif
#include "austrabytelocalclient.h"
#include "austrabyte_local_control.h"
#include "consensus/austrabyte_genesis.h"
#include "consensus/austrabyte_network.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <stdexcept>

namespace L = AustrabyteLocal;
namespace A = AustrabyteConsensus;

namespace {
bool flag(const QJsonObject& object, const char* name, bool value)
{
    const auto item = object.value(QLatin1String(name));
    return item.isBool() && item.toBool() == value;
}

void require(bool valid, const char* message)
{
    if (!valid) throw std::runtime_error(message);
}
}

AustraByteLocalClient::AustraByteLocalClient(const QString& path, QObject* parent)
    : QObject(parent), directory(path)
{
#if !defined(_WIN32)
    deadline.setSingleShot(true);
    deadline.setInterval(3000); // Absolute budget, including trickled replies.
    socket.setReadBufferSize(static_cast<qint64>(L::MAX_RESPONSE) + 1);
    connect(&deadline, &QTimer::timeout, this, [this] { fail(tr("Private node response timed out")); });
    connect(&socket, &QLocalSocket::connected, this, [this] {
        if (!active) return;
        if (!AustrabytePosix::OwningPeer(static_cast<int>(socket.socketDescriptor()))) {
            fail(tr("Private node is not owned by this user"));
            return;
        }
        const QByteArray command("getdashboardinfo\n");
        if (socket.write(command) != command.size()) fail(tr("Unable to query private node"));
    });
    connect(&socket, &QLocalSocket::readyRead, this, &AustraByteLocalClient::readReply);
    connect(&socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        if (active) fail(tr("Private node unavailable: %1").arg(socket.errorString()));
    });
    connect(&socket, &QLocalSocket::disconnected, this, [this] {
        if (active && socket.bytesAvailable()) readReply();
        if (active) fail(tr("Private node closed an incomplete response"));
    });
#endif
}

AustraByteLocalClient::~AustraByteLocalClient()
{
    active = false;
    deadline.stop();
#if defined(_WIN32)
    if (worker.joinable()) worker.join();
#endif
    QObject::disconnect(&socket, nullptr, this, nullptr);
    socket.abort();
}

bool AustraByteLocalClient::refresh()
{
    if (active) return false;
    try {
        const auto root = L::CheckRoot(directory.toStdString());
        require(L::HasIdentity(root), "Select an initialized AustraByte development directory");
#if defined(_WIN32)
        if (worker.joinable()) worker.join();
        active = true;
        buffer.clear();
        // Do not bypass the kernel owner/token check with QLocalSocket.
        // The same bounded native control adapter used by the CLI runs
        // off the UI thread. No overlapping request or external program.
        worker = std::thread([this, root] {
            QByteArray reply;
            QString error;
            try {
                L::FD connection;
                L::ConnectControl(root, connection, 3);
                L::SendAll(connection.Get(), "getdashboardinfo\n");
                const auto response = L::ReadLine(connection.Get(), L::MAX_RESPONSE);
                reply = QByteArray(response.data(), static_cast<qsizetype>(response.size())) + '\n';
            } catch (const std::exception& failure) {
                error = QString::fromUtf8(failure.what()).left(256);
            }
            QMetaObject::invokeMethod(this, [this, reply, error] { receiveWindowsReply(reply, error); },
                Qt::QueuedConnection);
        });
#else
        L::CheckSocketPath(root, false);
        buffer.clear();
        active = true;
        deadline.start();
        socket.connectToServer(QString::fromStdString((root / L::SOCKET_FILE).string()), QIODevice::ReadWrite);
#endif
        return true;
    } catch (const std::exception& error) {
        active = false;
        Q_EMIT unavailable(QString::fromUtf8(error.what()).left(256));
        return false;
    }
}

void AustraByteLocalClient::fail(const QString& message)
{
    if (!active) return;
    active = false;
    deadline.stop();
    socket.abort();
    buffer.clear();
    Q_EMIT unavailable(message.left(256));
}

void AustraByteLocalClient::readReply()
{
    if (!active) return;
    buffer += socket.readAll();
    parseReply();
}

#if defined(_WIN32)
void AustraByteLocalClient::receiveWindowsReply(const QByteArray& reply, const QString& error)
{
    if (worker.joinable()) worker.join();
    if (!active) return;
    if (!error.isEmpty()) { fail(error); return; }
    buffer = reply;
    parseReply();
    if (active) fail(tr("Private node closed an incomplete response"));
}
#endif

void AustraByteLocalClient::parseReply()
{
    if (!active) return;
    if (buffer.size() > static_cast<qint64>(L::MAX_RESPONSE)) {
        fail(tr("Private node response exceeds the development limit"));
        return;
    }
    const auto newline = buffer.indexOf('\n');
    if (newline < 0) return;
    try {
        require(newline == buffer.size() - 1, "Invalid private node response framing");
        QJsonParseError parse;
        const auto document = QJsonDocument::fromJson(buffer, &parse);
        require(parse.error == QJsonParseError::NoError && document.isObject(), "Invalid private node response JSON");
        const auto reply = document.object();
        if (reply.contains("error")) {
            const auto message = reply.value("error").toString(tr("Private node rejected the query"));
            fail(message);
            return;
        }
        require(reply.size() == 1 && reply.value("result").isObject(), "Invalid private node result envelope");
        const auto snapshot = reply.value("result").toObject();
        validate(snapshot);
        active = false;
        deadline.stop();
        socket.abort();
        buffer.clear();
        Q_EMIT snapshotReady(snapshot);
    } catch (const std::exception& error) {
        fail(QString::fromUtf8(error.what()));
    }
}

void AustraByteLocalClient::validate(const QJsonObject& snapshot)
{
    const QRegularExpression hash("^[0-9a-f]{64}$");
    require(snapshot.size() == 5 && snapshot.value("chain").isObject() &&
        snapshot.value("mempool").isObject() && snapshot.value("peers").isObject() &&
        snapshot.value("pending").isArray(), "Incomplete private dashboard snapshot");
    const auto chain = snapshot.value("chain").toObject();
    const auto pool = snapshot.value("mempool").toObject();
    const auto peers = snapshot.value("peers").toObject();
    require(chain.value("application") == QLatin1String(L::APPLICATION) &&
        chain.value("chain") == QLatin1String(A::Network::DEVELOPMENT_ID) &&
        chain.value("ticker") == QLatin1String(A::Network::TICKER) &&
        chain.value("genesis") == QLatin1String(A::DEVELOPMENT_GENESIS_BLOCK_ID),
        "Node is not the pinned private AustraByte development chain");
    require(flag(chain, "development_only", true) && flag(chain, "networkactive", false) &&
        flag(chain, "wallet_spending_enabled", false) && flag(chain, "mining_enabled", false),
        "Node does not match the private read-only development profile");
    const auto tip = chain.value("bestblockhash").toString();
    const auto height = chain.value("blocks").toDouble(-1);
    const auto limit = chain.value("replay_limit_including_genesis").toDouble(-1);
    require(hash.match(tip).hasMatch() && height >= 0 && height == std::floor(height) &&
        limit > 0 && limit <= 256 && limit == std::floor(limit) && height < limit,
        "Invalid private chain tip");
    require(pool.value("bestblockhash") == tip && pool.value("size").isDouble(), "Private pool tip mismatch");
    const auto pending = snapshot.value("pending").toArray();
    require(pending.size() == pool.value("size").toDouble() && pending.size() <= 1024,
        "Incomplete private transaction pool");
    QSet<QString> ids;
    for (const auto& item : pending) {
        const auto id = item.toString();
        require(item.isString() && hash.match(id).hasMatch() && !ids.contains(id), "Invalid private pending transaction");
        ids.insert(id);
    }
    require(flag(peers, "loopback_only", true) && peers.value("peers").isArray() &&
        peers.value("peers").toArray().size() <= 4, "Invalid private peer profile");
    for (const auto& value : peers.value("peers").toArray()) {
        const auto peer = value.toObject();
        const auto port = peer.value("port").toInt();
        require(value.isObject() && port > 0 && port <= 65535, "Invalid private peer port");
    }
    require(chain.value("wallet_readonly_enabled").isBool(), "Missing private wallet access state");
    const auto wallet = snapshot.value("wallet");
    if (!chain.value("wallet_readonly_enabled").toBool()) {
        require(wallet.isNull(), "Wallet data returned without read-only access");
        return;
    }
    require(wallet.isObject(), "Missing read-only private wallet snapshot");
    const auto view = wallet.toObject();
    require(view.value("application") == chain.value("application") &&
        view.value("chain") == chain.value("chain") && view.value("ticker") == chain.value("ticker") &&
        view.value("bestblockhash") == tip && view.value("blocks") == chain.value("blocks") &&
        flag(view, "watch_only", true) && flag(view, "private_keys_loaded", false) && flag(view, "spending_enabled", false),
        "Private wallet identity, access or tip mismatch");
    require(view.value("balances_abyte").isObject() && view.value("addresses").isArray(), "Incomplete private wallet view");
    const auto balances = view.value("balances_abyte").toObject();
    const QRegularExpression amount("^-?(0|[1-9][0-9]{0,10})\\.[0-9]{8}$");
    for (const auto* name : {"available_confirmed", "confirmed_total", "immature_coinbase", "registered_collateral",
                              "reserved_confirmed", "pending_net", "projected_total"}) {
        const auto value = balances.value(QLatin1String(name));
        require(value.isString() && amount.match(value.toString()).hasMatch() &&
            (QLatin1String(name) == QLatin1String("pending_net") || !value.toString().startsWith('-')),
            "Invalid exact private wallet amount");
    }
}

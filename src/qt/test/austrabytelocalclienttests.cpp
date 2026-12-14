// Distributed under the MIT software license, see COPYING.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
#endif
#include "austrabytelocalclienttests.h"
#include "qt/austrabytelocalclient.h"
#include "qt/austrabytedevelopmentwindow.h"
#include "austrabyte_local_control.h"
#include <QApplication>
#include "qt/austrabyteqtplugins.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QLocalServer>
#include <QPushButton>
#include <QPixmap>
#include <QRawFont>
#include <QSignalSpy>
#include <QTest>
#include <QTabWidget>
#include <stdexcept>
#include <sys/stat.h>
#if defined(_WIN32)
#include <thread>
#endif


#if defined(_WIN32)
namespace {
namespace L = AustrabyteLocal;
namespace F = AustrabyteWindowsFile;
void privateFixtureDirectory(const QString& path)
{
    // Test-only initialization of a newly created disposable directory.
    const auto descriptor = F::PrivateDescriptor();
    if (!descriptor || !::SetFileSecurityW(path.toStdWString().c_str(),
        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        descriptor.get()))
        throw std::runtime_error("Unable to protect disposable Qt fixture directory");
}
class ReplyFixture {
    std::thread worker;
public:
    ReplyFixture(const QString& path, QByteArray packet, bool slow = false)
    {
        auto root = L::CheckRoot(path.toStdString());
        // Construct the authenticated listener before starting the worker.
        auto listener = std::make_shared<L::Listener>(root);
        worker = std::thread([listener, packet, slow] {
            try {
                auto connection = listener->Accept(5000);
                if (!connection || L::ReadLine(connection.Get(), L::MAX_REQUEST) != "getdashboardinfo")
                    return;
                if (slow) {
                    ::Sleep(3200);
                    return;
                }
                L::SendAll(connection.Get(), std::string(packet.constData(), static_cast<size_t>(packet.size())));
            } catch (const std::exception&) {}
        });
    }
    ~ReplyFixture() { if (worker.joinable()) worker.join(); }
};
}
#else
namespace {
void privateFixtureDirectory(const QString&) {}
}
#endif

QString AustraByteLocalClientTests::fixtureTemplate(const QString& name)
{
#if defined(_WIN32)
    return QDir::tempPath() + QLatin1Char('/') + name;
#else
    // The permissioned QLocalServer creates an additional temporary socket
    // before renaming it. Keep both socket paths below sockaddr_un limits,
    // including in the independent source build with a longer TMPDIR.
    // QTemporaryDir creates an exclusive, owner-only directory and removes it.
    const QString root = QDir(QStringLiteral("/tmp")).canonicalPath();
    if (root.isEmpty())
        throw std::runtime_error("Cannot resolve the private Qt fixture temporary root");
    return root + QLatin1Char('/') + name;
#endif
}

QString AustraByteLocalClientTests::binary(const QString& name) const
{
    QDir build(QCoreApplication::applicationDirPath());
    if (build.dirName() == ".libs") build.cdUp();
    build.cdUp();
    build.cdUp();
#if defined(_WIN32)
    return build.absoluteFilePath(name + ".exe");
#else
    return build.absoluteFilePath(name);
#endif
}

QByteArray AustraByteLocalClientTests::run(const QString& name, const QStringList& arguments, const QByteArray& input)
{
    QProcess process;
    process.start(binary(name), arguments);
    if (!process.waitForStarted(10000))
        throw std::runtime_error("Private fixture " + name.toStdString() + " did not start: " + process.errorString().toStdString());
    if (!input.isEmpty()) process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit || process.exitCode())
        throw std::runtime_error("Private fixture " + name.toStdString() + " failed (exit " +
            std::to_string(process.exitCode()) + "): " + process.readAllStandardError().toStdString());
    return process.readAllStandardOutput();
}

void AustraByteLocalClientTests::initTestCase()
{
    try {
    const auto font = QRawFont::fromFont(QApplication::font());
    QVERIFY(font.isValid());
    QVERIFY(font.supportsCharacter(static_cast<uint>('A')));
    QVERIFY(font.supportsCharacter(static_cast<uint>('0')));
    QVERIFY(directory.isValid());
    privateFixtureDirectory(directory.path());
    const QString path = "-datadir=" + directory.path();
    run("austrabyted", {path, "-init"});
    const QByteArray secret("disposable Qt test passphrase\n");
    run("austrabyted", {path, "-walletcreate"}, secret + secret);
    node.start(binary("austrabyted"), {path, "-walletreadonly"});
    QVERIFY(node.waitForStarted(10000));
    node.write(secret);
    node.closeWriteChannel();
#if defined(_WIN32)
    const auto endpoint = AustrabyteWindows::Endpoint(
        AustrabyteLocal::PipeSuffix(fs::path(directory.path().toStdString())));
    QTRY_VERIFY_WITH_TIMEOUT(node.state() == QProcess::NotRunning ||
        ::WaitNamedPipeW(endpoint.c_str(), 10) != FALSE, 20000);
    QVERIFY2(node.state() != QProcess::NotRunning, node.readAllStandardError().constData());
#else
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(directory.path() + "/abyte-control.sock"), 20000);
#endif
    sample = QJsonDocument::fromJson(run("austrabyte-cli", {path, "getdashboardinfo"})).object();
    QVERIFY(!sample.isEmpty());
    AustraByteLocalClient::validate(sample);
    } catch (const std::exception& error) {
        QFAIL(error.what());
    }
}

void AustraByteLocalClientTests::livePrivateSnapshot()
{
    AustraByteLocalClient client(directory.path());
    QSignalSpy ready(&client, &AustraByteLocalClient::snapshotReady);
    QSignalSpy errors(&client, &AustraByteLocalClient::unavailable);
    QVERIFY(client.refresh());
    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 5000);
    QCOMPARE(errors.count(), 0);
    const auto snapshot = qvariant_cast<QJsonObject>(ready.at(0).at(0));
    QCOMPARE(snapshot, sample);
    QVERIFY(!client.busy());
}

void AustraByteLocalClientTests::exactAmountRendering()
{
    QTemporaryDir fake(fixtureTemplate(QStringLiteral("abyte-qt-amount-XXXXXX")));
    QVERIFY(fake.isValid());
    privateFixtureDirectory(fake.path());
    AustrabyteLocal::WriteIdentity(fs::path(fake.path().toStdString()));
    auto snapshot = sample;
    auto wallet = snapshot.value("wallet").toObject();
    auto balances = wallet.value("balances_abyte").toObject();
    balances.insert("available_confirmed", "1234567890.12345678");
    balances.insert("confirmed_total", "1234567890.12345678");
    balances.insert("pending_net", "-0.00000001");
    balances.insert("projected_total", "1234567890.12345677");
    wallet.insert("balances_abyte", balances);
    snapshot.insert("wallet", wallet);
    const auto packet = QJsonDocument(QJsonObject{{"result", snapshot}}).toJson(QJsonDocument::Compact) + '\n';
#if defined(_WIN32)
    ReplyFixture server(fake.path(), packet);
#else
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QVERIFY2(server.listen(fake.path() + "/abyte-control.sock"),
             qPrintable(fake.path() + QStringLiteral(": ") + server.errorString()));
    connect(&server, &QLocalServer::newConnection, &server, [&server, packet] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, packet] {
            if (!socket->canReadLine()) return;
            QCOMPARE(socket->readLine(), QByteArray("getdashboardinfo\n"));
            socket->write(packet);
            socket->disconnectFromServer();
        });
    });
#endif
    AustraByteDevelopmentWindow window(fake.path());
    auto* available = window.findChild<QLabel*>("available_confirmed");
    auto* pending = window.findChild<QLabel*>("pending_net");
    auto* projected = window.findChild<QLabel*>("projected_total");
    QVERIFY(available && pending && projected);
    QTRY_COMPARE_WITH_TIMEOUT(available->text(), QString("1234567890.12345678"), 5000);
    QCOMPARE(pending->text(), QString("-0.00000001"));
    QCOMPARE(projected->text(), QString("1234567890.12345677"));
}

void AustraByteLocalClientTests::privateWindowAndDisconnect()
{
    QFile wallet(directory.path() + "/abyte-wallet-v1.dat");
    QVERIFY(wallet.open(QIODevice::ReadOnly));
    const auto before = wallet.readAll();
    wallet.close();
    AustraByteDevelopmentWindow window(directory.path());
    window.show();
    auto* state = window.findChild<QLabel*>("connectionState");
    auto* available = window.findChild<QLabel*>("available_confirmed");
    auto* addresses = window.findChild<QListWidget*>("developmentAddresses");
    QVERIFY(state && available && addresses);
    auto* mark = window.findChild<QLabel*>("austrabyteBrandMark");
    QVERIFY(mark && !mark->pixmap().isNull());
    QVERIFY(!window.windowIcon().isNull());
    QTRY_VERIFY_WITH_TIMEOUT(state->text().startsWith("Connected"), 5000);
    QCOMPARE(available->text(), QString("0.00000000"));
    QVERIFY(addresses->count() > 0);
    auto* tabs = window.findChild<QTabWidget*>("developmentTabs");
    QVERIFY(tabs);
    tabs->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(available->isVisible(), 5000);
    QVERIFY(QDir().mkpath("test-results"));
    QVERIFY(window.grab().save("test-results/austrabyte-private-wallet.png"));
    run("austrabyte-cli", {"-datadir=" + directory.path(), "stop"});
    QVERIFY(node.waitForFinished(10000));
    auto* refresh = window.findChild<QPushButton*>("refreshDevelopmentSnapshot");
    QVERIFY(refresh);
    QTest::mouseClick(refresh, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(state->text().startsWith("Not connected"), 5000);
    QCOMPARE(available->text(), QString::fromUtf8("—"));
    QCOMPARE(addresses->count(), 0);
    QVERIFY(wallet.open(QIODevice::ReadOnly));
    QCOMPARE(wallet.readAll(), before);
}

void AustraByteLocalClientTests::rejectForeignDirectories()
{
    QTemporaryDir foreign(fixtureTemplate(QStringLiteral("abyte-qt-foreign-XXXXXX")));
    QVERIFY(foreign.isValid());
    privateFixtureDirectory(foreign.path());
    QFile sentinel(foreign.path() + "/wallet.dat");
    QVERIFY(sentinel.open(QIODevice::WriteOnly));
    QCOMPARE(sentinel.write("legacy wallet sentinel"), qint64(22));
    sentinel.close();
    AustraByteLocalClient client(foreign.path());
    QSignalSpy errors(&client, &AustraByteLocalClient::unavailable);
    QVERIFY(!client.refresh());
    QCOMPARE(errors.count(), 1);
    QProcess gui;
    gui.start(binary("qt/austrabyte-qt"), {"-datadir=" + foreign.path()});
    QVERIFY(gui.waitForFinished(10000));
    QCOMPARE(gui.exitStatus(), QProcess::NormalExit);
    QVERIFY(gui.exitCode() != 0);
    QCOMPARE(QDir(foreign.path()).entryList(QDir::Files), QStringList{"wallet.dat"});
    QVERIFY(sentinel.open(QIODevice::ReadOnly));
    QCOMPARE(sentinel.readAll(), QByteArray("legacy wallet sentinel"));
}

void AustraByteLocalClientTests::rejectIdentityAndPrivilegeChanges()
{
    for (const auto* key : {"application", "chain", "ticker", "genesis"}) {
        auto broken = sample;
        auto chain = broken.value("chain").toObject();
        chain.insert(QLatin1String(key), "foreign");
        broken.insert("chain", chain);
        QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
    }
    for (const auto* key : {"networkactive", "mining_enabled", "wallet_spending_enabled"}) {
        auto broken = sample;
        auto chain = broken.value("chain").toObject();
        chain.insert(QLatin1String(key), true);
        broken.insert("chain", chain);
        QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
    }
    auto broken = sample;
    auto wallet = broken.value("wallet").toObject();
    wallet.insert("private_keys_loaded", true);
    broken.insert("wallet", wallet);
    QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
}

void AustraByteLocalClientTests::rejectAmountsAndTipChanges()
{
    for (const auto& amount : {"1e3", "1.000000001", "-1.00000000", "NaN"}) {
        auto broken = sample;
        auto wallet = broken.value("wallet").toObject();
        auto balances = wallet.value("balances_abyte").toObject();
        balances.insert("available_confirmed", amount);
        wallet.insert("balances_abyte", balances);
        broken.insert("wallet", wallet);
        QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
    }
    auto broken = sample;
    auto pool = broken.value("mempool").toObject();
    pool.insert("bestblockhash", QString(64, '0'));
    broken.insert("mempool", pool);
    QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
    broken = sample;
    broken.remove("wallet");
    QVERIFY_EXCEPTION_THROWN(AustraByteLocalClient::validate(broken), std::runtime_error);
}

void AustraByteLocalClientTests::rejectedPacket(const QByteArray& packet)
{
    QTemporaryDir fake(fixtureTemplate(QStringLiteral("abyte-qt-packet-XXXXXX")));
    QVERIFY(fake.isValid());
    privateFixtureDirectory(fake.path());
    AustrabyteLocal::WriteIdentity(fs::path(fake.path().toStdString()));
#if defined(_WIN32)
    ReplyFixture server(fake.path(), packet);
#else
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QVERIFY2(server.listen(fake.path() + "/abyte-control.sock"),
             qPrintable(fake.path() + QStringLiteral(": ") + server.errorString()));
    connect(&server, &QLocalServer::newConnection, &server, [&server, packet] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, packet] {
            if (!socket->canReadLine()) return;
            QCOMPARE(socket->readLine(), QByteArray("getdashboardinfo\n"));
            socket->write(packet);
            socket->disconnectFromServer();
        });
    });
#endif
    AustraByteLocalClient client(fake.path());
    QSignalSpy errors(&client, &AustraByteLocalClient::unavailable);
    QSignalSpy ready(&client, &AustraByteLocalClient::snapshotReady);
    QVERIFY(client.refresh());
    QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 5000);
    QCOMPARE(ready.count(), 0);
}

void AustraByteLocalClientTests::rejectBrokenFrames()
{
    rejectedPacket("not JSON\n");
    rejectedPacket("{\"result\":{}}\n{\"result\":{}}\n");
    rejectedPacket("{\"result\":");
    rejectedPacket(QByteArray(static_cast<int>(AustrabyteLocal::MAX_RESPONSE) + 1, 'x') + '\n');
    rejectedPacket("{\"result\":{}}\n");
}

void AustraByteLocalClientTests::timeoutAndOverlap()
{
    QTemporaryDir fake(fixtureTemplate(QStringLiteral("abyte-qt-slow-XXXXXX")));
    QVERIFY(fake.isValid());
    privateFixtureDirectory(fake.path());
    AustrabyteLocal::WriteIdentity(fs::path(fake.path().toStdString()));
#if defined(_WIN32)
    ReplyFixture server(fake.path(), {}, true);
#else
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QVERIFY2(server.listen(fake.path() + "/abyte-control.sock"),
             qPrintable(fake.path() + QStringLiteral(": ") + server.errorString()));
#endif
    AustraByteLocalClient client(fake.path());
    QSignalSpy errors(&client, &AustraByteLocalClient::unavailable);
    QVERIFY(client.refresh());
    QVERIFY(!client.refresh());
    QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 5000);
    QVERIFY(!client.busy());
}

void AustraByteLocalClientTests::rejectImplicitAndConfigurationPaths()
{
    for (const auto& args : {QStringList{}, QStringList{"-conf=legacy.conf"}, QStringList{"-datadir="},
                             QStringList{"-datadir=relative"}}) {
        QProcess gui;
        gui.start(binary("qt/austrabyte-qt"), args);
        QVERIFY(gui.waitForFinished(10000));
        QCOMPARE(gui.exitStatus(), QProcess::NormalExit);
        QVERIFY(gui.exitCode() != 0);
    }
    QVERIFY(run("qt/austrabyte-qt", {"-help"}).contains("AustraByte private development Qt wallet"));
}

void AustraByteLocalClientTests::cleanupTestCase()
{
    if (node.state() != QProcess::NotRunning) {
        node.kill();
        node.waitForFinished(5000);
    }
}

QTEST_MAIN(AustraByteLocalClientTests)

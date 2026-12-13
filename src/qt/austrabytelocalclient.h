// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_QT_LOCAL_CLIENT_H
#define AUSTRABYTE_QT_LOCAL_CLIENT_H

#include <QByteArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QTimer>
#if defined(_WIN32)
#include <thread>
#endif

// Read-only adapter for the independently validated private runtime.
// No inherited application initialization, QSettings, HTTP or TCP fallback.
class AustraByteLocalClient : public QObject
{
    Q_OBJECT
    QString directory;
    QLocalSocket socket;
#if defined(_WIN32)
    std::thread worker;
    void receiveWindowsReply(const QByteArray& reply, const QString& error);
#endif
    QTimer deadline;
    QByteArray buffer;
    bool active{false};
    void fail(const QString& message);
    void readReply();
    void parseReply();

public:
    explicit AustraByteLocalClient(const QString& directory, QObject* parent = nullptr);
    ~AustraByteLocalClient() override;
    bool refresh();
    bool busy() const { return active; }
    static void validate(const QJsonObject& snapshot);

Q_SIGNALS:
    void snapshotReady(const QJsonObject& snapshot);
    void unavailable(const QString& message);
};
#endif

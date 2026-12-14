// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_QT_LOCAL_CLIENT_TESTS_H
#define AUSTRABYTE_QT_LOCAL_CLIENT_TESTS_H
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QDir>

class AustraByteLocalClientTests : public QObject
{
    Q_OBJECT
    static QString fixtureTemplate(const QString& name);
    QTemporaryDir directory{fixtureTemplate(QStringLiteral("abyte-qt-XXXXXX"))};
    QProcess node;
    QJsonObject sample;
    QString binary(const QString& name) const;
    QByteArray run(const QString& name, const QStringList& arguments, const QByteArray& input = {});
    void rejectedPacket(const QByteArray& packet);

private Q_SLOTS:
    void initTestCase();
    void livePrivateSnapshot();
    void exactAmountRendering();
    void privateWindowAndDisconnect();
    void rejectForeignDirectories();
    void rejectIdentityAndPrivilegeChanges();
    void rejectAmountsAndTipChanges();
    void rejectBrokenFrames();
    void timeoutAndOverlap();
    void rejectImplicitAndConfigurationPaths();
    void cleanupTestCase();
};
#endif

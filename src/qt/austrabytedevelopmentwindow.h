// Distributed under the MIT software license, see COPYING.
#ifndef AUSTRABYTE_QT_DEVELOPMENT_WINDOW_H
#define AUSTRABYTE_QT_DEVELOPMENT_WINDOW_H

#include "austrabytelocalclient.h"
#include <QHash>
#include <QMainWindow>

class QLabel;
class QListWidget;
class QTableWidget;

class AustraByteDevelopmentWindow : public QMainWindow
{
    AustraByteLocalClient client;
    QHash<QString, QLabel*> fields;
    QLabel* connection;
    QLabel* walletState;
    QListWidget* addresses;
    QTableWidget* peers;
    QTableWidget* pending;
    void refresh();
    void display(const QJsonObject& snapshot);
    void unavailable(const QString& message);
public:
    explicit AustraByteDevelopmentWindow(const QString& directory, QWidget* parent = nullptr);
};
#endif

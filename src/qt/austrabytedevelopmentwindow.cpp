// Distributed under the MIT software license, see COPYING.
#if defined(HAVE_CONFIG_H)
#include "config/austrabyte-config.h"
#endif
#include "austrabytedevelopmentwindow.h"
#include <QDateTime>
#include <QFormLayout>
#include <QFont>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QPair>
#include <QPushButton>
#include <QPixmap>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
QLabel* plain(const QString& text, QWidget* parent = nullptr)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QTableWidget* table(const QStringList& columns)
{
    auto* widget = new QTableWidget(0, columns.size());
    widget->setHorizontalHeaderLabels(columns);
    widget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    widget->verticalHeader()->hide();
    widget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    widget->setSelectionBehavior(QAbstractItemView::SelectRows);
    return widget;
}
}

AustraByteDevelopmentWindow::AustraByteDevelopmentWindow(const QString& directory, QWidget* parent)
    : QMainWindow(parent), client(directory, this)
{
    setWindowTitle(tr("AustraByte Development — ABYTE"));
    setWindowIcon(QIcon(":/austrabyte/icon"));
    setObjectName("austrabyteDevelopmentWindow");
    resize(960, 680);
    setMinimumSize(680, 480);
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(16);
    auto* heading = plain(tr("AustraByte"));
    QFont titleFont = heading->font();
    titleFont.setPointSize(28);
    titleFont.setBold(true);
    heading->setFont(titleFont);
    auto* identity = new QHBoxLayout;
    auto* mark = new QLabel;
    mark->setObjectName("austrabyteBrandMark");
    mark->setPixmap(QPixmap(":/austrabyte/icon").scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    identity->addWidget(mark);
    identity->addWidget(heading, 1);
    layout->addLayout(identity);
    layout->addWidget(plain(tr("Private development wallet · ABYTE · Read-only")));
    connection = plain(tr("Connecting to private node…"));
    connection->setObjectName("connectionState");
    layout->addWidget(connection);
    auto* tabs = new QTabWidget;
    tabs->setObjectName("developmentTabs");
    layout->addWidget(tabs, 1);

    auto addField = [this](QFormLayout* form, const QString& key, const QString& title) {
        auto* value = plain("—");
        value->setObjectName(key);
        fields.insert(key, value);
        form->addRow(title, value);
    };
    auto* overview = new QWidget;
    auto* overviewForm = new QFormLayout(overview);
    overviewForm->setVerticalSpacing(18);
    addField(overviewForm, "blockHeight", tr("Block height"));
    addField(overviewForm, "chainTip", tr("Best block"));
    addField(overviewForm, "pendingCount", tr("Pending transactions"));
    addField(overviewForm, "peerCount", tr("Loopback peers"));
    overviewForm->addRow(tr("Directory"), plain(directory));
    overviewForm->addRow(tr("Network"), plain(tr("Isolated AustraByte development chain")));
    tabs->addTab(overview, tr("Overview"));

    auto* wallet = new QWidget;
    auto* walletLayout = new QVBoxLayout(wallet);
    walletState = plain(tr("Waiting for wallet access state"));
    walletState->setObjectName("walletState");
    walletLayout->addWidget(walletState);
    auto* walletForm = new QFormLayout;
    walletForm->setVerticalSpacing(12);
    for (const auto& field : QList<QPair<QString, QString>>{
            {"available_confirmed", tr("Available confirmed")}, {"confirmed_total", tr("Confirmed total")},
            {"immature_coinbase", tr("Immature rewards")}, {"registered_collateral", tr("Registered collateral")},
            {"reserved_confirmed", tr("Reserved confirmed")}, {"pending_net", tr("Pending net change")},
            {"projected_total", tr("Projected total")}}) {
        addField(walletForm, field.first, field.second + " (ABYTE)");
    }
    walletLayout->addLayout(walletForm);
    walletLayout->addWidget(plain(tr("Owned development addresses")));
    addresses = new QListWidget;
    addresses->setObjectName("developmentAddresses");
    addresses->setSelectionMode(QAbstractItemView::ExtendedSelection);
    walletLayout->addWidget(addresses, 1);
    tabs->addTab(wallet, tr("Wallet"));

    peers = table({tr("Port"), tr("Successful syncs"), tr("Downloaded blocks"), tr("Last error")});
    peers->setObjectName("developmentPeers");
    tabs->addTab(peers, tr("Peers"));
    pending = table({tr("Pending transaction ID")});
    pending->setObjectName("developmentPending");
    tabs->addTab(pending, tr("Transactions"));

    auto* refreshButton = new QPushButton(tr("Refresh"));
    refreshButton->setObjectName("refreshDevelopmentSnapshot");
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    layout->addWidget(refreshButton, 0, Qt::AlignRight);
    layout->addWidget(plain(tr("Derived from Yerbas, Dash and Bitcoin Core · MIT licence · See COPYING")));
    setCentralWidget(page);
    connect(&client, &AustraByteLocalClient::snapshotReady, this, &AustraByteDevelopmentWindow::display);
    connect(&client, &AustraByteLocalClient::unavailable, this, &AustraByteDevelopmentWindow::unavailable);
    auto* timer = new QTimer(this);
    timer->setInterval(10000);
    connect(timer, &QTimer::timeout, this, [this] { refresh(); });
    timer->start();
    QTimer::singleShot(0, this, [this] { refresh(); });
}

void AustraByteDevelopmentWindow::refresh()
{
    if (client.busy()) return;
    connection->setText(tr("Checking private node…"));
    client.refresh();
}

void AustraByteDevelopmentWindow::unavailable(const QString& message)
{
    connection->setText(tr("Not connected · %1").arg(message));
    for (auto* field : fields) field->setText("—");
    walletState->setText(tr("Wallet data unavailable. Displayed balances have been cleared."));
    addresses->clear();
    peers->setRowCount(0);
    pending->setRowCount(0);
}

void AustraByteDevelopmentWindow::display(const QJsonObject& snapshot)
{
    const auto chain = snapshot.value("chain").toObject();
    const auto peerList = snapshot.value("peers").toObject().value("peers").toArray();
    const auto transactions = snapshot.value("pending").toArray();
    fields["blockHeight"]->setText(QString::number(chain.value("blocks").toInt()));
    fields["chainTip"]->setText(chain.value("bestblockhash").toString());
    fields["pendingCount"]->setText(QString::number(transactions.size()));
    fields["peerCount"]->setText(QString::number(peerList.size()));
    addresses->clear();
    const auto wallet = snapshot.value("wallet");
    if (wallet.isNull()) {
        walletState->setText(tr("Wallet access is disabled in the running private node."));
        for (auto it = fields.begin(); it != fields.end(); ++it)
            if (it.key().contains('_')) it.value()->setText("—");
    } else {
        walletState->setText(tr("Authenticated read-only view · Private keys remain offline"));
        const auto view = wallet.toObject();
        const auto balances = view.value("balances_abyte").toObject();
        for (auto it = balances.begin(); it != balances.end(); ++it)
            if (fields.contains(it.key())) fields[it.key()]->setText(it.value().toString());
        for (const auto& value : view.value("addresses").toArray()) addresses->addItem(value.toString());
    }
    peers->setRowCount(peerList.size());
    int row = 0;
    for (const auto& value : peerList) {
        const auto peer = value.toObject();
        int column = 0;
        for (const auto* key : {"port", "sync_successes", "downloaded_blocks", "last_error"}) {
            const auto entry = peer.value(QLatin1String(key));
            const auto text = entry.isString() ? entry.toString() : QString::number(entry.toDouble(), 'f', 0);
            peers->setItem(row, column++, new QTableWidgetItem(text));
        }
        ++row;
    }
    pending->setRowCount(transactions.size());
    for (int index = 0; index < transactions.size(); ++index)
        pending->setItem(index, 0, new QTableWidgetItem(transactions[index].toString()));
    connection->setText(tr("Connected · Updated %1").arg(QDateTime::currentDateTime().toString("HH:mm:ss")));
}

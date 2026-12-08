#include "wlan_page.h"
#include "core/toolbox/toolbox_contract.h"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QVBoxLayout>

using namespace testtools;
namespace {
QString value(const JsonValue& v, const char* key)
{
    return QString::fromStdString(jsonString(v, key));
}
} // namespace
WlanPage::WlanPage(QWidget* parent, BackgroundTaskGroup& tasks)
    : BoardToolPage(parent, tasks, "wlan.status")
{
    setObjectName("wlanToolPage");
    auto* bar = new QHBoxLayout;
    body_->addLayout(bar);
    adapters_ = new QComboBox(this);
    adapters_->setObjectName("wlanAdapter");
    adapters_->setAccessibleName(QStringLiteral("无线网卡"));
    bar->addWidget(adapters_, 1);
    radio_ = new QPushButton(QStringLiteral("开启 WLAN"), this);
    radio_->setObjectName("wlanRadio");
    bar->addWidget(radio_);
    scan_ = new QPushButton(QStringLiteral("扫描热点"), this);
    scan_->setObjectName("wlanScan");
    bar->addWidget(scan_);
    summary_ = new QLabel(this);
    summary_->setObjectName("wlanSummary");
    summary_->setWordWrap(true);
    summary_->setTextFormat(Qt::PlainText);
    body_->addWidget(summary_);
    hotspots_ = new QTreeWidget(this);
    hotspots_->setObjectName("wlanHotspots");
    hotspots_->setRootIsDecorated(false);
    hotspots_->setAccessibleName(QStringLiteral("可用热点"));
    hotspots_->setHeaderLabels({QStringLiteral("热点名称"),
                                QStringLiteral("频率"),
                                QStringLiteral("信号"),
                                QStringLiteral("认证方式"), QStringLiteral("BSSID")});
    hotspots_->header()->setStretchLastSection(false);
    hotspots_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 5; ++i)
        hotspots_->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    body_->addWidget(hotspots_, 1);
    auto* row = new QHBoxLayout;
    body_->addLayout(row);
    join_ = new QPushButton(QStringLiteral("连接所选热点…"), this);
    join_->setObjectName("wlanJoin");
    join_->setProperty("primary", true);
    row->addWidget(join_);
    disconnect_ = new QPushButton(QStringLiteral("断开当前热点"), this);
    disconnect_->setObjectName("wlanDisconnect");
    row->addWidget(disconnect_);
    row->addStretch();
    connect(adapters_, &QComboBox::currentIndexChanged, this, [this] {
        selectedInterface_ = adapters_->currentText();
        reload();
    });
    connect(hotspots_, &QTreeWidget::itemSelectionChanged, this, &WlanPage::updateActions);
    connect(scan_, &QPushButton::clicked, this, [this] { submit("wlan.scan", query()); });
    connect(join_, &QPushButton::clicked, this, &WlanPage::connectHotspot);
    connect(
        disconnect_, &QPushButton::clicked, this, [this] { submit("wlan.disconnect", query()); });
    connect(radio_, &QPushButton::clicked, this, [this] {
        const bool on = jsonBoolean(data_, "radio");
        const auto origin = session_;
        if (on && QMessageBox::question(
                      this,
                      QStringLiteral("关闭板端 WLAN"),
                      QStringLiteral("关闭设备 %1 的 WLAN 会断开无线连接。").arg(targetName()),
                      QMessageBox::Ok | QMessageBox::Cancel,
                      QMessageBox::Cancel) != QMessageBox::Ok)
            return;
        if (session_.serial == origin.serial && session_.generation == origin.generation)
            submit("wlan.radio", JsonValue::object({{"enabled", JsonValue(!on)}}));
    });
    populate();
    updateActions();
}
JsonValue WlanPage::query() const
{
    auto args = JsonValue::object();
    if (!selectedInterface_.isEmpty())
        args.objectItems()["interface"] = JsonValue(selectedInterface_.toStdString());
    return args;
}
void WlanPage::chooseInterface(const QString& name)
{
    selectedInterface_ = name;
    reload();
}
void WlanPage::populate()
{
    const auto previous = hotspots_->currentItem()
                              ? hotspots_->currentItem()->data(0, Qt::UserRole).toString()
                              : QString();
    const int scroll = hotspots_->verticalScrollBar()->value();
    QSignalBlocker adapterBlock(adapters_), tableBlock(hotspots_);
    adapters_->clear();
    hotspots_->clear();
    if (!data_.isObject()) {
        summary_->setText(QStringLiteral("连接板端服务后可查看 WLAN 状态。"));
        selectedInterface_.clear();
        return;
    }
    if (const auto* items = data_.find("interfaces"))
        for (const auto& item : items->arrayItems())
            adapters_->addItem(QString::fromStdString(item.stringValue()));
    selectedInterface_ = value(data_, "interface");
    adapters_->setCurrentIndex(adapters_->findText(selectedInterface_));
    const bool on = jsonBoolean(data_, "radio"), associated = jsonBoolean(data_, "associated");
    QStringList ips;
    if (const auto* addrs = data_.find("ipv4"))
        for (const auto& ip : addrs->arrayItems())
            ips << QString::fromStdString(ip.stringValue());
    QString summary =
        !on          ? QStringLiteral("WLAN 已关闭")
        : associated ? QStringLiteral("已连接 %1 · %2")
                           .arg(value(data_, "ssid"),
                                ips.isEmpty() ? QStringLiteral("等待 IPv4 地址") : ips.join(", "))
        : selectedInterface_.isEmpty() ? QStringLiteral("WLAN 已开启，未发现无线网卡")
                                       : QStringLiteral("WLAN 已开启 · 尚未连接热点");
    if (const auto* items = data_.find("aps"))
        for (const auto& item : items->arrayItems()) {
            auto security = value(item, "security"), label = security.toUpper();
            if (security == "open")
                label = QStringLiteral("开放");
            if (security == "unsupported")
                label = QStringLiteral("暂不支持");
            auto* row = new QTreeWidgetItem(
                hotspots_,
                {value(item, "ssid"), value(item, "frequency"), value(item, "signal"), label, value(item, "bssid")});
            auto bssid = value(item, "bssid");
            row->setData(0, Qt::UserRole, bssid);
            row->setData(0, Qt::UserRole + 1, security);
            row->setToolTip(0, bssid);
            row->setToolTip(3, value(item, "security_label"));
            if (bssid == previous ||
                (previous.isEmpty() &&
                 bssid.compare(value(data_, "bssid"), Qt::CaseInsensitive) == 0))
                hotspots_->setCurrentItem(row);
        }
    hotspots_->verticalScrollBar()->setValue(scroll);
    if (!value(data_, "scan_error").isEmpty())
        summary += " · " + value(data_, "scan_error");
    else if (on && !selectedInterface_.isEmpty() && !hotspots_->topLevelItemCount())
        summary += QStringLiteral(" · 暂无热点，点击扫描更新");
    summary_->setText(summary);
}
void WlanPage::resizeEvent(QResizeEvent* event)
{
    BoardToolPage::resizeEvent(event);
    hotspots_->setColumnHidden(4, width() < 680);
}
void WlanPage::updateActions()
{
    const bool on = jsonBoolean(data_, "radio"), iface = !selectedInterface_.isEmpty();
    radio_->setText(on ? QStringLiteral("关闭 WLAN…") : QStringLiteral("开启 WLAN"));
    radio_->setEnabled(canUse("wlan.radio"));
    scan_->setEnabled(canUse("wlan.scan") && on && iface);
    const auto* selected = hotspots_->currentItem();
    const bool current = selected && jsonBoolean(data_, "associated") &&
                         selected->data(0, Qt::UserRole).toString().compare(value(data_, "bssid"), Qt::CaseInsensitive) == 0;
    join_->setEnabled(canUse("wlan.connect") && on && iface && selected && !current &&
                      selected->data(0, Qt::UserRole + 1).toString() != "unsupported");
    disconnect_->setEnabled(canUse("wlan.disconnect") && on && iface &&
                            jsonBoolean(data_, "associated"));
}
void WlanPage::connectHotspot()
{
    const auto* row = hotspots_->currentItem();
    if (!row || !join_->isEnabled())
        return;
    auto args = query();
    const auto origin = session_;
    const auto ssid = row->text(0), bssid = row->data(0, Qt::UserRole).toString(),
               security = row->data(0, Qt::UserRole + 1).toString();
    args.objectItems()["ssid"] = JsonValue(ssid.toStdString());
    args.objectItems()["bssid"] = JsonValue(bssid.toStdString());
    args.objectItems()["security"] = JsonValue(security.toStdString());
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("连接板端 WLAN"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* target = new QLabel(QStringLiteral("开发板 %1 · %2\n%3 · %4")
                                  .arg(targetName(), selectedInterface_, ssid, bssid),
                              &dialog);
    target->setTextFormat(Qt::PlainText);
    layout->addWidget(target);
    auto* key = new QLineEdit(&dialog);
    key->setObjectName("wlanPassword");
    key->setPlaceholderText(QStringLiteral("热点密码"));
    key->setAccessibleName(QStringLiteral("热点密码"));
    key->setEchoMode(QLineEdit::Password);
    key->setMaxLength(64);
    layout->addWidget(key);
    key->setVisible(security != "open");
    auto* note = new QLabel(QStringLiteral("连接后由板端系统管理此热点配置。"), &dialog);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(&dialog);
    layout->addWidget(buttons);
    auto* ok = buttons->addButton(QStringLiteral("连接热点"), QDialogButtonBox::AcceptRole);
    ok->setObjectName("wlanConfirm");
    buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    auto validate = [&] {
        ok->setEnabled(validWifiCredential(security.toStdString(), key->text().toStdString()));
    };
    connect(key, &QLineEdit::textChanged, &dialog, validate);
    validate();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && session_.serial == origin.serial &&
        session_.generation == origin.generation &&
        selectedInterface_.toStdString() == jsonString(args, "interface"))
        submit("wlan.connect", std::move(args), key->text().toStdString());
    key->clear();
}

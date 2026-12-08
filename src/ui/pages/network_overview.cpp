#include "network_overview.h"
#include "core/toolbox/toolbox_contract.h"
#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QHeaderView>
#include <QtGui/QResizeEvent>
#include <algorithm>
#include <tuple>

using namespace testtools;
namespace {
QString str(const JsonValue& data, const char* key) { return QString::fromStdString(jsonString(data, key)); }
QStringList strings(const JsonValue& data, const char* key)
{
    QStringList values;
    if (const auto* entries = data.find(key); entries && entries->isArray())
        for (const auto& value : entries->arrayItems()) if (value.isString()) values << QString::fromStdString(value.stringValue());
    return values;
}
bool liveLink(const JsonValue& item)
{
    const auto state = jsonString(item, "operstate");
    return jsonBoolean(item, "up") && (state.empty() || state == "up");
}
QLabel* valueLabel(QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText); label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}
JsonValue readBoard(const ToolboxSession& session, const char* method, JsonValue args)
{
    std::string error;
    auto connection = session.openInventoryConnection ? session.openInventoryConnection(error) : session.openConnection(error);
    if (!connection) throw std::runtime_error(error);
    try {
        auto data = toolboxRpc(*connection, method, args);
        connection->close();
        return data;
    } catch (...) { connection->close(); throw; }
}
}

NetworkOverview::NetworkOverview(QWidget* parent, BackgroundTaskGroup& tasks, std::shared_ptr<IToolboxHost> host)
    : QWidget(parent), tasks_(tasks), host_(std::move(host))
{
    auto* root = new QVBoxLayout(this); root->setContentsMargins(12,12,12,10); root->setSpacing(9);
    auto* toolbar = new QHBoxLayout;
    source_ = new QComboBox(this); source_->setObjectName("networkInfoSource");
    source_->addItems({QStringLiteral("开发板"), QStringLiteral("本机（只读）")}); source_->setCurrentIndex(1);
    source_->setAccessibleName(QStringLiteral("查看对象")); toolbar->addWidget(source_);
    interfaces_ = new QComboBox(this); interfaces_->setObjectName("networkInfoInterface");
    interfaces_->setAccessibleName(QStringLiteral("网口")); interfaces_->setPlaceholderText(QStringLiteral("请选择网口"));
    interfaces_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); toolbar->addWidget(interfaces_, 1);
    toolbarSpacer_ = new QWidget(this);
    toolbar->addWidget(toolbarSpacer_, 1);
    refresh_ = new QPushButton(QStringLiteral("刷新"), this); refresh_->setObjectName("networkInfoRefresh"); toolbar->addWidget(refresh_);
    connect_ = new QPushButton(QStringLiteral("连接服务"), this); toolbar->addWidget(connect_); root->addLayout(toolbar);
    portList_=new QTreeWidget(this); portList_->setObjectName("networkPorts"); portList_->setAccessibleName(QStringLiteral("网卡列表"));
    portList_->setRootIsDecorated(false); portList_->setHeaderLabels({QStringLiteral("网卡"),QStringLiteral("接口类型"),QStringLiteral("链路"),QStringLiteral("IPv4")});
    portList_->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    portList_->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    portList_->header()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    portList_->setMaximumHeight(145); portList_->setMinimumHeight(86); root->addWidget(portList_);
    connect(portList_,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item){
        if (item) interfaces_->setCurrentIndex(interfaces_->findData(item->data(0,Qt::UserRole)));
    });
    status_ = valueLabel(this); status_->setObjectName("networkInfoStatus"); root->addWidget(status_);
    auto* card = new QFrame(this); card->setObjectName("featureCard");
    auto* fields = new QFormLayout(card); fields->setContentsMargins(14,10,14,10);
    fields->setLabelAlignment(Qt::AlignLeft); fields->setHorizontalSpacing(22); fields->setVerticalSpacing(6);
    addresses_ = valueLabel(card); gateways_ = valueLabel(card); dns_ = valueLabel(card); profile_ = valueLabel(card);
    fields->addRow(QStringLiteral("当前 IPv4"), addresses_); fields->addRow(QStringLiteral("默认网关"), gateways_);
    fields->addRow(QStringLiteral("DNS"), dns_); fields->addRow(QStringLiteral("地址配置"), profile_); root->addWidget(card);

    routes_ = new QPlainTextEdit(this); routes_->setObjectName("networkInfoRoutes");
    routes_->setReadOnly(true); routes_->setMinimumHeight(48); routes_->setAccessibleName(QStringLiteral("所选网口的 IPv4 路由"));
    routes_->hide();
    outcome_ = valueLabel(this); outcome_->setObjectName("networkConfigResult"); outcome_->hide(); root->addWidget(outcome_);
    auto* actions = new QHBoxLayout;
    edit_ = new QPushButton(QStringLiteral("设置板端 IPv4…"), this); edit_->setObjectName("networkEditIpv4"); edit_->setProperty("primary", true);
    actions->addWidget(edit_);
    wireless_=new QPushButton(QStringLiteral("管理 WLAN"),this); actions->addWidget(wireless_);
    test_=new QPushButton(QStringLiteral("用此网口测速"),this); test_->setObjectName("networkTestSelected"); actions->addWidget(test_);
    connect(wireless_,&QPushButton::clicked,this,[this]{if (manageWlan) manageWlan(str(selected_,"id"));});
    connect(test_,&QPushButton::clicked,this,[this]{if (testWired) testWired(str(selected_,"id"),strings(selected_,"ipv4").value(0));});
    cancel_ = new QPushButton(QStringLiteral("停止操作"), this); cancel_->hide(); actions->addWidget(cancel_);
    review_ = new QPushButton(QStringLiteral("复核结束"), this); review_->hide(); actions->addWidget(review_);
    actions->addStretch(); root->addLayout(actions);
    auto* routeToggle=new QToolButton(this); routeToggle->setText(QStringLiteral("IPv4 路由详情")); routeToggle->setCheckable(true);
    routeToggle->setObjectName("networkRouteDetails"); routeToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); routeToggle->setArrowType(Qt::RightArrow);
    connect(routeToggle,&QToolButton::toggled,this,[this,routeToggle](bool open){ routes_->setVisible(open); routeToggle->setArrowType(open?Qt::DownArrow:Qt::RightArrow); });
    root->addWidget(routeToggle,0,Qt::AlignLeft); root->addWidget(routes_,1); root->addStretch();
    connect(refresh_, &QPushButton::clicked, this, &NetworkOverview::refresh);
    connect(interfaces_, &QComboBox::currentIndexChanged, this, &NetworkOverview::selectInterface);
    auto* linkTimer = new QTimer(this);
    linkTimer->setInterval(4000);
    connect(linkTimer, &QTimer::timeout, this, &NetworkOverview::checkSelectedLink);
    linkTimer->start();
    connect(source_, &QComboBox::currentIndexChanged, this, [this] { userSource_ = true; refresh(); });
    connect(edit_, &QPushButton::clicked, this, &NetworkOverview::edit);
    connect(connect_, &QPushButton::clicked, this, [this] { if (connectBoard) connectBoard(); });
    connect(cancel_, &QPushButton::clicked, this, [this] { if (stopTask) stopTask(taskId_); });
    connect(review_, &QPushButton::clicked, this, [this] { if (reviewTask) reviewTask(); });
    render();
}
void NetworkOverview::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const bool compact=event->size().width()<680;
    interfaces_->setVisible(compact);
    toolbarSpacer_->setVisible(!compact);
    portList_->setVisible(!compact);
}
void NetworkOverview::setActive(bool active)
{
    if (active_ == active) return;
    active_ = active;
    if (active) refresh();
    else { ++revision_; busy_ = false; }
}
void NetworkOverview::setContext(const AdbDevice& device, const ToolboxSession& session, const std::vector<std::string>& caps)
{
    const auto has = [&](const char* id) { return std::find(caps.begin(), caps.end(), id) != caps.end(); };
    const bool inventory = has("network.interface.list") || has("toolbox.v1");
    const bool details = has("network.interface.details"), configure = has("network.ipv4.configure");
    if (device.serial == device_.serial && device.state == device_.state && session.generation == session_.generation &&
        session.serial == session_.serial && inventory == inventoryCap_ && details == detailsCap_ && configure == configureCap_) return;
    device_ = device; session_ = session; inventoryCap_ = inventory; detailsCap_ = details; configureCap_ = configure;
    if (!userSource_) { QSignalBlocker block(source_); source_->setCurrentIndex(device.serial.empty() ? 1 : 0); }
    refresh();
}
void NetworkOverview::setTaskState(const ToolboxSnapshot& task, bool blocked)
{
    blocked_ = blocked || task.active || task.remotePending;
    const bool config = task.capability == "network.ipv4.configure";
    const bool own = task.serial == session_.serial && bool(session_.openConnection);
    cancel_->setVisible(config && task.active); cancel_->setEnabled(!task.cancelling);
    review_->setVisible(config && task.remotePending); review_->setEnabled(own);
    taskId_ = task.id;
    edit_->setEnabled(!busy_ && !blocked_ && configureCap_ && details_.find("settings") &&
                      jsonBoolean(selected_, "physical") && jsonInteger(selected_, "index") > 0 && source_->currentIndex() == 0);
}
void NetworkOverview::refresh()
{
    const bool local = source_->currentIndex() == 1;
    const auto previous = interfaces_->currentData().toString();
    const auto revision = ++revision_;
    { QSignalBlocker block(interfaces_), list(portList_); interfaces_->clear(); portList_->clear(); }
    inventory_ = {}; selected_ = {}; details_ = {}; busy_ = false; issue_.clear();
    if (!active_ || (!local && (!session_.openConnection || session_.serial != device_.serial || !inventoryCap_))) { render(); return; }
    busy_ = true; render();
    QPointer<NetworkOverview> guard(this);
    tasks_.start([guard, revision, local, previous, host = host_, session = session_] {
        JsonValue data; QString issue;
        try {
            if (local && !host) throw std::runtime_error("本机网卡信息不可用");
            data = local ? host->interfaces() : readBoard(session, "network.interface.list", JsonValue::object());
            issue = str(data, "error");
            if (!data.find("interfaces") || !data.find("interfaces")->isArray()) throw std::runtime_error("网口列表格式无效");
        } catch (const std::exception& e) { issue = QString::fromUtf8(e.what()); }
        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, revision, previous, data = std::move(data), issue] {
            if (!guard || guard->revision_ != revision) return;
            guard->inventory_ = data; guard->busy_ = false; guard->issue_ = issue;
            auto* combo = guard->interfaces_;
            QSignalBlocker block(combo), list(guard->portList_);
            int best = -1;
            std::tuple<bool, bool, bool, bool, bool> bestRank;
            if (const auto* items = data.find("interfaces"); items && items->isArray()) for (const auto& item : items->arrayItems()) {
                const auto id = str(item, "id");
                auto label = str(item, "name"); if (label.isEmpty()) label = id;
                const bool connected = liveLink(item);
                if (jsonBoolean(item,"wireless")) label+=QStringLiteral(" · WLAN");
                else if (guard->source_->currentIndex()==0 && jsonBoolean(item,"physical")) label+=QStringLiteral(" · 有线");
                if (!connected) label += QStringLiteral(" · 链路未就绪");
                combo->addItem(label, id);
                const auto name=str(item,"name").isEmpty() ? id : str(item,"name");
                const auto type=jsonBoolean(item,"wireless") ? QStringLiteral("WLAN") : jsonBoolean(item,"physical") ? QStringLiteral("有线") :
                    jsonBoolean(item,"loopback") ? QStringLiteral("回环") : QStringLiteral("其他");
                auto* row=new QTreeWidgetItem(guard->portList_,{name,type,connected ? QStringLiteral("已连接") : QStringLiteral("未就绪"),strings(item,"ipv4").join(", ")});
                row->setData(0,Qt::UserRole,id);
                const bool addressed = !strings(item, "ipv4").isEmpty();
                const auto rank = std::make_tuple(!jsonBoolean(item, "loopback"), connected && addressed,
                                                   jsonBoolean(item, "physical"), connected, addressed);
                if (best < 0 || rank > bestRank) { bestRank = rank; best = combo->count()-1; }
            }
            const int prior = combo->findData(previous);
            combo->setCurrentIndex(prior >= 0 ? prior : best);
            guard->selectInterface();
        }, Qt::QueuedConnection);
    });
}
void NetworkOverview::checkSelectedLink()
{
    if (!active_ || !isVisible() || busy_ || blocked_ || checkingLink_ || QApplication::activeModalWidget() ||
        source_->currentIndex() != 0 || !session_.openConnection || session_.serial != device_.serial ||
        !jsonBoolean(selected_, "physical")) return;

    checkingLink_ = true;
    QPointer<NetworkOverview> guard(this);
    tasks_.start([guard, revision = revision_, session = session_, before = selected_] {
        bool changed = true;
        try {
            auto inventory = readBoard(session, "network.interface.list", JsonValue::object());
            const auto* ports = inventory.find("interfaces");
            if (ports && ports->isArray()) for (const auto& port : ports->arrayItems()) {
                if (jsonString(port, "id") != jsonString(before, "id")) continue;
                changed = liveLink(port) != liveLink(before) || jsonInteger(port, "index") != jsonInteger(before, "index") ||
                          jsonString(port, "mac") != jsonString(before, "mac") || strings(port, "ipv4") != strings(before, "ipv4");
                break;
            }
        } catch (const std::exception&) {
            // The normal refresh displays the system error if the read still fails.
        }
        if (guard) QMetaObject::invokeMethod(guard, [guard, revision, changed] {
            if (!guard) return;
            guard->checkingLink_ = false;
            if (changed && guard->revision_ == revision && guard->active_ && !guard->blocked_ && !QApplication::activeModalWidget())
                guard->refresh();
        }, Qt::QueuedConnection);
    });
}
void NetworkOverview::selectInterface()
{
    const auto revision = ++revision_;
    selected_ = {}; details_ = {}; busy_ = false;
    { QSignalBlocker block(portList_); portList_->setCurrentItem(portList_->topLevelItem(interfaces_->currentIndex())); }
    const auto id = interfaces_->currentData().toString().toStdString();
    if (const auto* items = inventory_.find("interfaces"); items && items->isArray())
        for (const auto& item : items->arrayItems()) if (jsonString(item, "id") == id) { selected_ = item; break; }
    if (source_->currentIndex() == 1) { details_ = selected_; render(); return; }
    if (!selected_.isObject() || !detailsCap_ || !session_.openConnection) { render(); return; }
    busy_ = true; issue_.clear(); render();
    QPointer<NetworkOverview> guard(this);
    tasks_.start([guard, revision, id, session = session_] {
        JsonValue data; QString error;
        try {
            data = readBoard(session, "network.interface.details", JsonValue::object({{"interface", JsonValue(id)}}));
            if (jsonString(data, "schema") != "network.interface.details/v1" || jsonString(data, "interface") != id)
                throw std::runtime_error("网口详情与请求不符");
        } catch (const std::exception& e) { data = {}; error = QString::fromUtf8(e.what()); }
        if (guard) QMetaObject::invokeMethod(guard, [guard, revision, data = std::move(data), error] {
            if (!guard || guard->revision_ != revision) return;
            guard->busy_ = false; guard->details_ = data; guard->issue_ = error; guard->render();
        }, Qt::QueuedConnection);
    });
}
void NetworkOverview::render()
{
    const bool board = source_->currentIndex() == 0;
    const bool connected = session_.openConnection && inventoryCap_ && session_.serial == device_.serial;
    QString status;
    if (board && !connected) status = device_.serial.empty() ? QStringLiteral("选择开发板后可连接服务，读取网口。") :
        QStringLiteral("开发板 %1 · 连接板端服务后读取网口").arg(QString::fromStdString(device_.serial));
    else if (!issue_.isEmpty()) status = issue_;
    else if (busy_) status = QStringLiteral("正在读取网口信息…");
    else if (!selected_.isObject()) status = QStringLiteral("未发现可查看的网口");
    else {
        status = board ? QStringLiteral("开发板 %1 · ").arg(QString::fromStdString(device_.serial)) : QString();
        status += liveLink(selected_) ? QStringLiteral("链路已连接") : QStringLiteral("链路未就绪");
        const auto mbps = board ? jsonInteger(selected_, "speed_mbps") : jsonInteger(selected_, "speed_bps") / 1000000;
        if (mbps > 0) status += QStringLiteral(" · %1 Mbps").arg(mbps);
        if (!str(selected_, "mac").isEmpty()) status += " · " + str(selected_, "mac");
    }
    status_->setText(status);
    refresh_->setEnabled(!busy_ && (!board || connected)); interfaces_->setEnabled(interfaces_->count() > 0);
    connect_->setVisible(board && !connected); connect_->setEnabled(device_.state == "device");
    auto addrs = strings(details_, "addresses");
    if (addrs.isEmpty()) addrs = strings(selected_, "ipv4");
    const auto missing = selected_.isObject() && !busy_ ? QStringLiteral("未配置或未返回") : QStringLiteral("—");
    addresses_->setText(addrs.isEmpty() ? missing : addrs.join("   "));
    const auto gateways = strings(details_, "gateways"), dns = strings(details_, "dns");
    gateways_->setText(gateways.isEmpty() ? missing : gateways.join("   "));
    dns_->setText(!dns.isEmpty() ? dns.join("   ") : board && selected_.isObject() && !busy_ && !details_.find("dns")
        ? QStringLiteral("系统未返回实时 DNS") : missing);
    const auto* saved = details_.find("settings");
    const auto mode = jsonString(saved ? *saved : details_, "mode");
    QString profile = mode == "dhcp" ? QStringLiteral("自动获取（DHCP）") : mode == "static" ? QStringLiteral("固定 IPv4") : missing;
    if (saved && mode == "static") {
        profile += "  " + str(*saved, "cidr");
        const auto gw = str(*saved, "gateway"); if (!gw.isEmpty()) profile += QStringLiteral(" · 网关 %1").arg(gw);
        const auto configuredDns = strings(*saved, "dns");
        if (!configuredDns.isEmpty()) profile += QStringLiteral(" · DNS %1").arg(configuredDns.join(", "));
    }
    if (board && selected_.isObject() && !busy_ && !saved) {
        const auto error = str(details_, "settings_error");
        if (!jsonBoolean(selected_, "physical")) profile = QStringLiteral("只读 · 仅物理以太网口支持配置");
        else profile = error.isEmpty() ? QStringLiteral("只读 · 当前服务未返回配置") : QStringLiteral("只读 · %1").arg(error.trimmed());
    }
    profile_->setText(profile);
    auto routing = strings(details_, "routes").join('\n');
    if (routing.isEmpty()) routing = str(details_, "route_error");
    routes_->setPlainText(routing);
    routes_->setPlaceholderText(busy_ ? QStringLiteral("正在读取…") : details_.find("routes") ?
        QStringLiteral("该网口没有 IPv4 路由") : QStringLiteral("暂无路由信息"));
    if (saved && saved->find("active") && !jsonBoolean(*saved,"active"))
        profile_->setText(mode=="unconfigured" ? QStringLiteral("尚无专用配置，可预设固定 IP") : profile+QStringLiteral(" · 已保存，尚未激活"));
    const bool wired=jsonBoolean(selected_,"physical");
    wireless_->setVisible(board && jsonBoolean(selected_,"wireless"));
    test_->setVisible(board && wired); test_->setEnabled(!busy_ && liveLink(selected_) && !strings(selected_,"ipv4").isEmpty());
    edit_->setVisible(board && wired);
    edit_->setEnabled(board && !busy_ && !blocked_ && configureCap_ && saved && jsonBoolean(selected_, "physical") && jsonInteger(selected_, "index") > 0);
}
void NetworkOverview::showOutcome(const ToolboxSnapshot& task)
{
    const auto* args = task.report.find("arguments");
    const auto iface = args ? str(*args, "interface") : QString();
    auto message = QString::fromStdString(task.message);
    if (!task.detail.empty()) message += QStringLiteral(" · ") + QString::fromStdString(task.detail);
    if (task.remotePending) message += QStringLiteral("。设置可能已保存，请在原设备复核");
    outcome_->setText(QStringLiteral("设备 %1 · %2 · %3").arg(QString::fromStdString(task.serial), iface, message));
    outcome_->show();
    if (!task.active && task.serial == session_.serial && source_->currentIndex() == 0) refresh();
}

void NetworkOverview::edit()
{
    const auto* saved = details_.find("settings");
    if (!edit_->isEnabled() || !saved) return;
    const auto revision = revision_;
    ToolboxRequest request; request.session = session_; request.capability = "network.ipv4.configure";
    const auto name = jsonString(selected_, "id");
    auto identity = JsonValue::object({{"interface", JsonValue(name)}, {"index", JsonValue(jsonInteger(selected_, "index"))},
        {"mac", JsonValue(jsonString(selected_, "mac"))}, {"profile", JsonValue(jsonString(*saved, "profile"))}});
    QDialog dialog(this); dialog.setWindowTitle(QStringLiteral("设置板端 IPv4")); dialog.setMinimumWidth(410);
    auto* layout = new QVBoxLayout(&dialog);
    auto* target = valueLabel(&dialog);
    target->setText(QStringLiteral("开发板 %1 · %2\n%3").arg(QString::fromStdString(session_.serial), QString::fromStdString(name), str(selected_, "mac")));
    layout->addWidget(target);
    auto* form = new QFormLayout; layout->addLayout(form);
    auto* mode = new QComboBox(&dialog); mode->setObjectName("networkAddressMode");
    mode->addItem(QStringLiteral("自动获取（DHCP）"), "dhcp"); mode->addItem(QStringLiteral("固定 IPv4"), "static");
    mode->setCurrentIndex(jsonString(*saved, "mode") == "dhcp" ? 0 : 1); form->addRow(QStringLiteral("地址模式"), mode);
    auto* address = new QLineEdit(&dialog); address->setObjectName("networkFixedAddress"); form->addRow(QStringLiteral("IPv4 地址"), address);
    auto* prefix = new QSpinBox(&dialog); prefix->setRange(1,32); prefix->setValue(24); form->addRow(QStringLiteral("子网前缀长度"), prefix);
    auto* gateway = new QLineEdit(str(*saved, "gateway"), &dialog); gateway->setPlaceholderText(QStringLiteral("可留空")); form->addRow(QStringLiteral("默认网关"), gateway);
    auto configured = str(*saved, "cidr");
    if (configured.isEmpty()) configured = strings(details_, "addresses").value(0);
    const auto cidr = configured.split('/'); address->setText(cidr.value(0));
    bool valid = false; const int bits = cidr.value(1).toInt(&valid); if (valid && bits >= 1 && bits <= 32) prefix->setValue(bits);
    const auto servers = strings(*saved, "dns");
    auto* primary = new QLineEdit(servers.value(0), &dialog); auto* secondary = new QLineEdit(servers.value(1), &dialog);
    primary->setPlaceholderText(QStringLiteral("可留空")); secondary->setPlaceholderText(QStringLiteral("可留空"));
    form->addRow(QStringLiteral("首选 DNS"), primary); form->addRow(QStringLiteral("备用 DNS"), secondary);
    auto toggle = [=] { for (int row = 1; row < form->rowCount(); ++row) form->setRowVisible(row, mode->currentIndex() == 1); };
    connect(mode, &QComboBox::currentIndexChanged, &dialog, toggle); toggle();
    auto* note = valueLabel(&dialog); note->setText(QStringLiteral("应用后会替换该网口的 IPv4 配置并保存。现有网络连接可能中断。")); if (jsonString(*saved, "profile") != "android-ethernet")
        note->setText(QStringLiteral("将有线连接配置绑定到此网口并保存。重新激活网口时，现有连接可能中断。"));
    const bool waiting=!liveLink(selected_);
    if (waiting) note->setText(QStringLiteral("此网口尚未接通。配置将保存到开发板，接线后可刷新核对实际地址。"));
    layout->addWidget(note);
    const auto explanation = note->text();
    const auto resetHint = [note, explanation] { note->setText(explanation); };
    for (auto* field : {address, gateway, primary, secondary}) connect(field, &QLineEdit::textChanged, &dialog, resetHint);
    connect(prefix, &QSpinBox::valueChanged, &dialog, resetHint);
    connect(mode, &QComboBox::currentIndexChanged, &dialog, resetHint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    auto* submit = buttons->addButton(waiting ? QStringLiteral("保存到开发板") : QStringLiteral("应用到开发板"), QDialogButtonBox::AcceptRole); submit->setObjectName("networkConfirmIpv4");
    submit->setAutoDefault(false); buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(buttons); connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(submit, &QPushButton::clicked, &dialog, [&] {
        if (revision != revision_ || !edit_->isEnabled()) { note->setText(QStringLiteral("设备或网口已变化，请关闭后重新读取。")); submit->setEnabled(false); return; }
        request.arguments = identity; auto& fields = request.arguments.objectItems();
        fields["mode"] = JsonValue(mode->currentData().toString().toStdString());
        if (mode->currentIndex() == 1) {
            fields["address"] = JsonValue(address->text().trimmed().toStdString()); fields["prefix"] = JsonValue(prefix->value());
            fields["gateway"] = JsonValue(gateway->text().trimmed().toStdString());
            JsonValue::Array dns;
            for (auto* field : {primary, secondary}) if (!field->text().trimmed().isEmpty()) dns.emplace_back(field->text().trimmed().toStdString());
            fields["dns"] = JsonValue::array(std::move(dns));
        }
        std::string error;
        if (!validateToolArguments(request.capability, request.arguments, error) || !apply || !apply(request, error)) {
            note->setText(QString::fromStdString(error)); return;
        }
        dialog.accept();
    });
    dialog.exec();
}

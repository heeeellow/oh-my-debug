#include "board_tool_page.h"
#include "core/toolbox/toolbox_contract.h"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

using namespace testtools;
BoardToolPage::BoardToolPage(QWidget* parent, BackgroundTaskGroup& tasks, std::string method)
    : QWidget(parent), method_(std::move(method)),
      prefix_(method_.substr(0, method_.find('.') + 1)), tasks_(tasks)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    auto* header = new QHBoxLayout;
    layout->addLayout(header);
    targetLabel_ = new QLabel(this);
    targetLabel_->setWordWrap(true);
    targetLabel_->setTextFormat(Qt::PlainText);
    header->addWidget(targetLabel_, 1);
    connect_ = new QPushButton(QStringLiteral("连接板端服务"), this);
    header->addWidget(connect_);
    refresh_ = new QPushButton(QStringLiteral("刷新状态"), this);
    header->addWidget(refresh_);
    body_ = new QVBoxLayout;
    layout->addLayout(body_, 1);
    result_ = new QLabel(this);
    result_->setWordWrap(true);
    result_->setTextFormat(Qt::PlainText);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_->setObjectName(QString::fromStdString(prefix_.substr(0, prefix_.size() - 1)) +
                           "TaskResult");
    result_->hide();
    layout->addWidget(result_);
    auto* footer = new QHBoxLayout;
    layout->addLayout(footer);
    stop_ = new QPushButton(QStringLiteral("停止任务"), this);
    footer->addWidget(stop_);
    stop_->hide();
    review_ = new QPushButton(QStringLiteral("复核结束状态"), this);
    footer->addWidget(review_);
    review_->hide();
    footer->addStretch();
    connect(connect_, &QPushButton::clicked, this, [this] {
        if (connectBoard)
            connectBoard();
    });
    connect(refresh_, &QPushButton::clicked, this, [this] { reload(); });
    connect(stop_, &QPushButton::clicked, this, [this] {
        if (cancelTask)
            cancelTask(jobId_);
    });
    connect(review_, &QPushButton::clicked, this, [this] {
        if (reviewTask)
            reviewTask();
    });
    if (method_ == "wlan.status") {
        auto* timer = new QTimer(this);
        timer->setInterval(5000);
        connect(timer, &QTimer::timeout, this, [this] {
            if (active_ && isVisible() && !loading_ && !blocked_ &&
                !QApplication::activeModalWidget() && session_.openConnection &&
                session_.serial == target_.serial && std::find(caps_.begin(), caps_.end(), method_) != caps_.end())
                reload(true);
        });
        timer->start();
    }
    updateHeader();
}
QString BoardToolPage::targetName() const
{
    return QString::fromStdString(target_.serial);
}
bool BoardToolPage::canUse(const std::string& id) const
{
    return session_.openConnection && session_.serial == target_.serial && data_.isObject() &&
           (!loading_ || backgroundRead_) && !blocked_ && std::find(caps_.begin(), caps_.end(), id) != caps_.end();
}
void BoardToolPage::updateHeader()
{
    const bool connected = session_.openConnection && session_.serial == target_.serial;
    const bool has = std::find(caps_.begin(), caps_.end(), method_) != caps_.end();
    QString state;
    if (target_.serial.empty())
        state = QStringLiteral("请在顶部选择开发板");
    else if (!connected)
        state = QStringLiteral("等待连接板端服务");
    else if (!has)
        state = QStringLiteral("当前固件未提供此功能");
    else if (loading_ && !backgroundRead_)
        state = QStringLiteral("正在读取…");
    else
        state = error_;
    targetLabel_->setText(target_.serial.empty()
                              ? state
                              : QStringLiteral("开发板 %1").arg(targetName()) +
                                    (state.isEmpty() ? QString() : " · " + state));
    connect_->setVisible(!connected);
    connect_->setEnabled(target_.state == "device");
    refresh_->setEnabled(connected && has && !loading_);
}
void BoardToolPage::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    if (active)
        reload();
    else {
        ++rev_;
        loading_ = false;
    }
}
void BoardToolPage::setContext(const AdbDevice& target,
                               const ToolboxSession& session,
                               const std::vector<std::string>& caps)
{
    if (target.serial == target_.serial && target.state == target_.state &&
        session.serial == session_.serial && session.generation == session_.generation &&
        caps == caps_)
        return;
    target_ = target;
    session_ = session;
    caps_ = caps;
    data_ = {};
    error_.clear();
    resetSelection();
    populate();
    reload();
}
void BoardToolPage::reload(bool background)
{
    const auto rev = ++rev_;
    loading_ = false;
    error_.clear();
    if (!active_ || !session_.openConnection || session_.serial != target_.serial ||
        std::find(caps_.begin(), caps_.end(), method_) == caps_.end()) {
        updateHeader();
        updateActions();
        return;
    }
    loading_ = true;
    backgroundRead_ = background && data_.isObject();
    updateHeader();
    updateActions();
    QPointer<BoardToolPage> guard(this);
    tasks_.start([guard, rev, session = session_, method = method_, params = query()] {
        JsonValue data;
        QString error;
        try {
            std::string why;
            auto client = session.openInventoryConnection ? session.openInventoryConnection(why)
                                                          : session.openConnection(why);
            if (!client)
                throw std::runtime_error(why);
            try {
                data = toolboxRpc(*client, method, params);
            } catch (...) {
                client->close();
                throw;
            }
            client->close();
            const auto schema = method == "wlan.status" ? "wlan.status/v1" : "pwm.inventory/v1";
            if (jsonString(data, "schema") != schema)
                throw std::runtime_error("板端返回的清单格式不匹配");
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
            data = {};
        }
        if (guard)
            QMetaObject::invokeMethod(
                guard,
                [guard, rev, data = std::move(data), error] {
                    if (!guard || rev != guard->rev_)
                        return;
                    guard->loading_ = false;
                    const bool changed = !guard->backgroundRead_ || serializeJson(data) != serializeJson(guard->data_);
                    guard->backgroundRead_ = false;
                    guard->error_ = error;
                    if (changed) {
                        guard->data_ = data;
                        guard->populate();
                    }
                    guard->updateHeader();
                    guard->updateActions();
                },
                Qt::QueuedConnection);
    });
}
void BoardToolPage::setTask(const ToolboxSnapshot& state, bool blocked)
{
    blocked_ = blocked || state.active || state.remotePending;
    const bool our = state.capability.rfind(prefix_, 0) == 0;
    jobId_ = state.id;
    stop_->setVisible(our && state.active);
    stop_->setEnabled(!state.cancelling);
    review_->setVisible(our && state.remotePending);
    review_->setEnabled(session_.openConnection && state.serial == session_.serial);
    updateActions();
}
void BoardToolPage::outcome(const ToolboxSnapshot& state)
{
    QString message =
        QStringLiteral("设备 %1 · %2")
            .arg(QString::fromStdString(state.serial), QString::fromStdString(state.message));
    if (const auto* args = state.report.find("arguments"); args && args->isObject()) {
        if (state.capability == "pwm.output") {
            message += QStringLiteral(" · %1 通道 %2 · %3 Hz / %4%")
                           .arg(QString::fromStdString(jsonString(*args, "chip")))
                           .arg(jsonInteger(*args, "channel"))
                           .arg(jsonInteger(*args, "frequency_hz"))
                           .arg(jsonInteger(*args, "duty_permille") / 10.0, 0, 'f', 1);
            const auto* values = state.progress.find("data");
            if (const auto* result = state.progress.find("result"); result && result->isObject())
                values = result->find("observations");
            if (values && !jsonString(*values, "period_ns").empty()) {
                message += QStringLiteral(" · 驱动读回周期 %1 ns，有效时间 %2 ns")
                               .arg(QString::fromStdString(jsonString(*values, "period_ns")),
                                    QString::fromStdString(jsonString(*values, "duty_ns")));
            }
        } else if (state.capability == "wlan.connect") {
            message += QStringLiteral(" · %1 / %2")
                           .arg(QString::fromStdString(jsonString(*args, "interface")),
                                QString::fromStdString(jsonString(*args, "ssid")));
        }
    }
    if (!state.detail.empty())
        message += " · " + QString::fromStdString(state.detail);
    result_->setText(message);
    result_->show();
    if (!state.active && state.serial == session_.serial)
        reload();
}
bool BoardToolPage::submit(const std::string& cap, JsonValue args, std::string secret)
{
    if (!canUse(cap) || !apply)
        return false;
    ToolboxRequest request;
    request.session = session_;
    request.capability = cap;
    request.arguments = std::move(args);
    request.wifiCredential = std::move(secret);
    std::string error;
    if (apply(std::move(request), error))
        return true;
    result_->setText(QString::fromStdString(error));
    result_->show();
    return false;
}

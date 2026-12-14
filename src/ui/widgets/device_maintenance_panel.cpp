#include "ui/widgets/device_maintenance_panel.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

namespace {
using A = testtools::MaintenanceAction;
using O = testtools::MaintenanceOutcome;
QString actionName(A action)
{
    switch (action) {
    case A::Logcat:
        return QStringLiteral("导出 Logcat");
    case A::Dmesg:
        return QStringLiteral("导出 dmesg");
    case A::RootRemount:
        return QStringLiteral("Root 与 Remount");
    case A::Reboot:
        return QStringLiteral("重启设备");
    case A::Loader:
        return QStringLiteral("进入 Loader");
    }
    return {};
}
QString text(const std::string& value)
{
    return testtools::ui::fromUtf8(value);
}
} // namespace
DeviceMaintenancePanel::DeviceMaintenancePanel(
    QWidget* parent, std::shared_ptr<testtools::DeviceMaintenanceService> service)
    : QWidget(parent),
      service_(service ? std::move(service) : testtools::createDeviceMaintenanceService())
{
    setObjectName("deviceMaintenancePanel");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    auto card = [&](const QString& title) {
        auto* frame = new QFrame(this);
        frame->setObjectName("featureCard");
        auto* inner = new QVBoxLayout(frame);
        inner->setContentsMargins(16, 14, 16, 14);
        inner->setSpacing(10);
        auto* heading = new QLabel(title, frame);
        heading->setObjectName("sectionLabel");
        inner->addWidget(heading);
        layout->addWidget(frame);
        return inner;
    };
    auto* logs = card(QStringLiteral("诊断日志"));
    auto* hint = new QLabel(QStringLiteral("Logcat 适用于 Android。"), this);
    hint->setObjectName("mutedLabel");
    hint->setWordWrap(true);
    logs->addWidget(hint);
    auto* exports = new QHBoxLayout;
    auto button = [&](A action, const char* name) {
        auto* value = new QPushButton(actionName(action) + (testtools::disruptive(action) ? QString() : QStringLiteral("…")), this);
        value->setObjectName(name);
        connect(value, &QPushButton::clicked, this, [this, action] { start(action); });
        return value;
    };
    logcat_ = button(A::Logcat, "maintenanceLogcat");
    dmesg_ = button(A::Dmesg, "maintenanceDmesg");
    for (auto* value : {logcat_, dmesg_}) {
        value->setIcon(testtools::ui::appIcon(testtools::ui::Icon::Download));
        value->setIconSize({20, 20});
        exports->addWidget(value);
    }
    exports->addStretch();
    logs->addLayout(exports);
    auto* controls = card(QStringLiteral("设备维护"));
    target_ = new QLabel(this);
    target_->setObjectName("maintenanceTarget");
    target_->setWordWrap(true);
    target_->setTextFormat(Qt::PlainText);
    target_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    controls->addWidget(target_);
    auto* actions = new QHBoxLayout;
    root_ = button(A::RootRemount, "maintenanceRoot");
    reboot_ = button(A::Reboot, "maintenanceReboot");
    loader_ = button(A::Loader, "maintenanceLoader");
    for (auto* value : {root_, reboot_, loader_})
        actions->addWidget(value);
    actions->addStretch();
    controls->addLayout(actions);
    loaderHint_ = new QLabel(this); loaderHint_->setObjectName("maintenanceLoaderHint");
    loaderHint_->setWordWrap(true); loaderHint_->setTextFormat(Qt::PlainText);
    controls->addWidget(loaderHint_);
    status_ = new QLabel(this);
    status_->setObjectName("maintenanceStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    controls->addWidget(status_);
    artifact_ = new QLabel(this);
    artifact_->setObjectName("maintenanceArtifact");
    artifact_->setWordWrap(true);
    artifact_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    artifact_->setTextFormat(Qt::PlainText);
    artifact_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    controls->addWidget(artifact_);
    auto* footer = new QHBoxLayout;
    auto* toggle = new QToolButton(this);
    toggle->setText(QStringLiteral("查看详情"));
    toggle->setCheckable(true);
    toggle->setObjectName("maintenanceDetailsToggle");
    footer->addWidget(toggle);
    footer->addStretch();
    cancel_ = new QPushButton(QStringLiteral("停止任务"), this);
    cancel_->setObjectName("maintenanceCancel");
    footer->addWidget(cancel_);
    controls->addLayout(footer);
    detail_ = new QPlainTextEdit(this);
    detail_->setObjectName("maintenanceDetails");
    detail_->setReadOnly(true);
    detail_->setMinimumHeight(100);
    detail_->setMaximumHeight(160);
    detail_->hide();
    controls->addWidget(detail_);
    connect(toggle, &QToolButton::toggled, detail_, &QWidget::setVisible);
    connect(cancel_, &QPushButton::clicked, this, [this] { cancelTask(service_->snapshot().id); });
    timer_ = new QTimer(this);
    timer_->setInterval(150);
    connect(timer_, &QTimer::timeout, this, &DeviceMaintenancePanel::poll);
    timer_->start();
    updateControls();
}
DeviceMaintenancePanel::~DeviceMaintenancePanel()
{
    service_->cancel();
    service_->cancelLoaderProbe();
    tasks_.wait();
}
void DeviceMaintenancePanel::setDevice(const testtools::AdbDevice& device)
{
    device_ = device;
    service_->setLoaderTarget(device);
    updateControls();
}
testtools::MaintenanceSnapshot DeviceMaintenancePanel::snapshot() const
{
    return service_->snapshot();
}
void DeviceMaintenancePanel::cancelTask(std::uint64_t id)
{
    service_->cancel(id);
    poll();
}
void DeviceMaintenancePanel::shutdown()
{
    closing_ = true;
    service_->cancelLoaderProbe();
    service_->cancel();
    updateControls();
}
void DeviceMaintenancePanel::start(A action)
{
    if (closing_ || service_->snapshot().active || device_.serial.empty() ||
        device_.state != "device" || qEnvironmentVariableIsSet("TESTTOOLS_OFFLINE"))
        return;
    testtools::MaintenanceRequest request;
    request.device = device_;
    request.action = action;
    if (testtools::disruptive(action)) {
        const auto blockers =
            conflicts ? conflicts(request.device) : testtools::MaintenanceConflicts{};
        if (blockers.any()) {
            emit activityChanged(QStringLiteral("请先结束该设备的活动任务，再执行维护"));
            return;
        }
        const auto message =
            action == A::RootRemount
                ? QStringLiteral("请求 Root 后执行 Remount，ADB 可能短暂断开。")
            : action == A::Loader
                ? QStringLiteral("切换到 Loader 会断开 ADB。")
                : QStringLiteral("设备将立即重启，ADB 会断开。");
        QMessageBox confirm(
            QMessageBox::Warning,
            actionName(action),
            QStringLiteral("设备：%1\n\n%2").arg(text(request.device.serial), message),
            QMessageBox::Cancel,
            this);
        confirm.setObjectName("maintenanceConfirmation");
        confirm.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        auto* apply = confirm.addButton(actionName(action), QMessageBox::AcceptRole);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.setEscapeButton(QMessageBox::Cancel);
        confirm.exec();
        if (confirm.clickedButton() != apply)
            return;
    } else {
        const auto name =
            (action == A::Logcat ? QStringLiteral("logcat-") : QStringLiteral("dmesg-")) +
            QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + QStringLiteral(".log");
        const auto path = QFileDialog::getSaveFileName(
            this,
            actionName(action),
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/" + name,
            QStringLiteral("日志文件 (*.log);;所有文件 (*)"));
        if (path.isEmpty())
            return;
        request.output = std::filesystem::path(path.toStdWString());
        // 保存对话框保留系统默认的覆盖确认；未存在的目标不授权覆盖稍后出现的同名文件。
        request.overwrite = QFileInfo::exists(path);
    }
    startRequest(std::move(request));
}
void DeviceMaintenancePanel::startRequest(testtools::MaintenanceRequest request)
{
    if (closing_ || qEnvironmentVariableIsSet("TESTTOOLS_OFFLINE"))
        return;
    if (device_.serial != request.device.serial || device_.state != "device" ||
        device_.description != request.device.description) {
        emit activityChanged(QStringLiteral("设备上下文已变化，未执行原操作"));
        return;
    }
    std::string error;
    const auto blockers = conflicts ? conflicts(request.device) : testtools::MaintenanceConflicts{};
    if (!service_->prepare(std::move(request), blockers, error)) {
        emit activityChanged(text(error));
        return;
    }
    wasActive_ = true;
    updateControls();
    emit taskChanged();
    tasks_.start([service = service_] { service->executePrepared(); });
}
void DeviceMaintenancePanel::updateControls()
{
    const auto state = service_->snapshot();
    const auto blockers = conflicts ? conflicts(device_) : testtools::MaintenanceConflicts{};
    const bool ready = !closing_ && !state.active && !device_.serial.empty() &&
                       device_.state == "device" && !qEnvironmentVariableIsSet("TESTTOOLS_OFFLINE");
    logcat_->setEnabled(ready);
    dmesg_->setEnabled(ready);
    root_->setEnabled(ready && !blockers.any());
    reboot_->setEnabled(ready && !blockers.any());
    const auto conflictHint = QStringLiteral("请先结束该设备的文件任务、设备串口、板卡任务、投屏或服务准备");
    root_->setToolTip(
        blockers.any() ? conflictHint
                       : QStringLiteral("在 Android 上请求 Root 并执行 Remount"));
    reboot_->setToolTip(blockers.any()
                            ? conflictHint
                            : QStringLiteral("重启当前设备"));
    const auto support = service_->loaderSupport(device_);
    const auto loaderReason = !ready ? (state.active ? QStringLiteral("维护任务进行中") :
        (closing_ ? QStringLiteral("正在关闭") : QStringLiteral("请选择已连接的 ADB 设备"))) :
        blockers.any() ? conflictHint : text(support.reason);
    loader_->setEnabled(ready && !blockers.any() && support.state == testtools::LoaderSupportState::Supported);
    loader_->setToolTip(loaderReason);
    const bool awaitingLoader = !state.active && state.id && state.request.action == A::Loader &&
                                state.result.offlineObserved &&
                                (device_.serial.empty() || (device_.serial == state.request.device.serial &&
                                                           device_.state != "device"));
    loaderHint_->setText(awaitingLoader ? QStringLiteral("请在烧录工具中确认 Loader")
                                       : QStringLiteral("Loader：") + loaderReason);
    loaderHint_->setVisible(awaitingLoader || (ready && !loader_->isEnabled()));
    cancel_->setVisible(state.active);
    cancel_->setEnabled(state.active && !state.cancelling && !closing_);
    cancel_->setText(state.cancelling                              ? QStringLiteral("正在停止…")
                     : testtools::disruptive(state.request.action) ? QStringLiteral("停止等待")
                                                                   : QStringLiteral("取消导出"));
    if (device_.serial.empty()) {
        target_->setText(QStringLiteral("未选择 ADB 设备"));
    } else {
        auto connection = device_.state == "device" ? QStringLiteral("ADB 已连接")
                                : device_.state == "unauthorized" ? QStringLiteral("ADB 待授权")
                                : device_.state == "offline" ? QStringLiteral("ADB 离线")
                                                             : QStringLiteral("ADB 不可用");
        if (state.active && state.request.device.serial == device_.serial) {
            if (state.progress.stage == testtools::MaintenanceStage::WaitingOnline)
                connection = QStringLiteral("ADB 离线");
            if (state.progress.stage == testtools::MaintenanceStage::WaitingRoot)
                connection = QStringLiteral("正在检查 ADB");
        }
        target_->setText(QStringLiteral("%1 · %2").arg(text(device_.serial), connection));
    }
    const auto phase = state.active ? state.progress.message : state.result.message;
    status_->setVisible(state.id != 0);
    if (state.id) {
        const auto format = state.active ? QStringLiteral("%1 · %2\n%3")
                                         : QStringLiteral("上次操作 · %2 · %1\n%3");
        status_->setText(format
                             .arg(text(state.request.device.serial),
                                  actionName(state.request.action),
                                  text(phase)));
        if (state.active && !testtools::disruptive(state.request.action))
            status_->setText(status_->text() +
                             QStringLiteral(" · %1 KiB").arg(state.progress.bytes / 1024));
        status_->setStyleSheet(state.active                           ? "color:#87652f;"
                               : state.result.outcome == O::Completed ? "color:#5d715f;"
                               : state.result.outcome == O::Partial   ? "color:#87652f;"
                                                                      : "color:#a34a42;");
    }
    const auto artifact = state.active ? state.progress.artifact : state.result.artifact;
    artifact_->setVisible(!artifact.empty());
    if (!artifact.empty())
        artifact_->setText((!state.active && state.result.outcome == O::Completed
                                ? QStringLiteral("日志文件：")
                                : QStringLiteral("部分日志：")) +
                           QString::fromStdWString(artifact.wstring()));
    auto details = state.id == 0 ? QString() : QStringLiteral("目标设备：%1\n动作：%2\n%3\n%4")
                                             .arg(text(state.request.device.serial),
                                                  actionName(state.request.action),
                                                  text(phase),
                                                  text(state.result.detail));
    if (!details.isEmpty()) details += QStringLiteral("\n\n");
    details += QStringLiteral("Loader：") + text(support.reason);
    if (!support.evidence.empty()) details += "\n" + text(support.evidence);
    if (detail_->toPlainText() != details)
        detail_->setPlainText(details);
}
void DeviceMaintenancePanel::poll()
{
    tasks_.reapFinished();
    const auto state = service_->snapshot();
    if (!closing_ && isVisible() && !state.active && !qEnvironmentVariableIsSet("TESTTOOLS_OFFLINE")) {
        const auto probe = service_->prepareLoaderProbe();
        if (probe.id) tasks_.start([service = service_, probe] { service->executeLoaderProbe(probe); });
    }
    updateControls();
    if (wasActive_ && !state.active) {
        wasActive_ = false;
        emit activityChanged(text(state.request.device.serial) + QStringLiteral(" · ") +
                             text(state.result.message));
        emit taskChanged();
    }
    if (closing_ && !state.active && tasks_.retainedTaskCount() == 0 && !shutdownEmitted_) {
        shutdownEmitted_ = true;
        timer_->stop();
        emit shutdownFinished();
    }
}

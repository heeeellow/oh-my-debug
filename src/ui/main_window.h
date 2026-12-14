#pragma once

#include "application/agent/agent_service_status.h"
#include "application/agent/board_info_service.h"
#include "application/device/device_discovery.h"
#include "application/device/device_maintenance_service.h"
#include "application/serial/serial_port_claims.h"
#include "application/support/background_task_group.h"

#include <QtWidgets/QMainWindow>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;
class QWidget;
class QToolButton;
class QMenu;
class SerialWorkspace;
class SerialTerminalWorkspace;
class FileTransferWorkspace;
class ScreenMirrorPanel;
class DeviceMaintenancePanel;
class BoardInfoPanel;
class ToolboxWorkspace;
namespace testtools {
class IAgentConnection;
}

// 应用主窗口：统一编排顶部设备/服务状态栏、左侧功能导航树、
// 串口调试工作区、独立串口终端、ADB 文件传输、屏幕镜像及连接与设备信息页。
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    explicit MainWindow(QWidget* parent = nullptr,
                        std::shared_ptr<testtools::DeviceMaintenanceService> maintenance = {},
                        std::shared_ptr<testtools::BoardInfoService> boardInfo = {});
    ~MainWindow() override;
    bool navigateTo(const QString& pageName);
    bool setSerialModeForDiagnostics(const QString& modeName);

  protected:
    void closeEvent(QCloseEvent* event) override;

  private:
    friend class MainWindowUiChecks;
    enum class StatusTone { Neutral, Good, Warning, Error };

    enum PageIndex { SerialPage = 0, DeviceInfoPage, FileTransferPage, MirrorPage, TerminalPage, GpioPage, NetworkPage, PwmPage };

    void buildUi();
    QWidget* buildTopBar();
    QWidget* buildNavigation();
    QWidget* buildSerialPage(bool terminal = false);
    bool agentSerialBusy() const;
    QWidget* buildDeviceInfoPage();
    QWidget* buildFileTransferPage();
    QWidget* buildMirrorPage();
    QWidget* wrapAdbPage(const QString& title, QWidget* content);
    void setAdbExpanded(bool expanded);
    void setSerialExpanded(bool expanded);
    void updateNavigation();
    QWidget* wrapPage(const QString& title,
                      const QString& subtitle,
                      QWidget* content,
                      bool scrollable = true);
    QPushButton* addNavigationButton(const QString& text, int pageIndex, const QString& serialMode = {});

    void refreshDevices();
    void openAdbTerminal();
    void updateAdbTerminalControls();
    void startDeviceScan(bool automatic);
    void deploySelectedAgent();
    void connectSelectedAgent(bool allowDeploy);
    void stopSelectedAgent();
    void disconnectAgent(const QString& reason = {});
    void setAgentStatus(const QString& text, StatusTone tone, const QString& detail = {});
    void updateAgentControls();
    void checkServiceHealth();
    void updateServicePresentation();
    void prepareForShutdown();
    void applyDeviceScan(testtools::DeviceScanResult result, bool automatic);
    void applySelectedDevice();
    testtools::AdbDevice selectedDevice() const;
    void showPage(int pageIndex);
    void setToolboxExpanded(bool expanded);
    void setAdbStatus(const QString& text, StatusTone tone = StatusTone::Good);
    void setActivity(const QString& message);
    void updateTasks(bool rebuildMenu = false);
    bool recordingsPending() const;
    void updateDeviceControls();
    void updateMaintenanceState();
    testtools::MaintenanceConflicts maintenanceConflicts(const testtools::AdbDevice&) const;

    QComboBox* deviceCombo_ = nullptr;
    QLabel* adbStatusLabel_ = nullptr;
    QLabel* agentStatusLabel_ = nullptr;
    QLabel* topServiceStatus_ = nullptr;
    QPushButton* topServiceButton_ = nullptr;
    QPushButton *serialGroupButton_ = nullptr, *adbGroupButton_ = nullptr;
    QPushButton* toolboxGroupButton_ = nullptr;
    QWidget *toolboxGroupRow_ = nullptr, *toolboxChildren_ = nullptr;
    QToolButton* toolboxExpandButton_ = nullptr;
    int lastToolboxPage_ = GpioPage;
    ToolboxWorkspace* toolbox_ = nullptr;
    bool toolboxShutdownComplete_ = false;
    QTimer* serviceHealthTimer_ = nullptr;
    bool serviceProbeActive_ = false, agentCleanupPending_ = false;
    int serviceHealthFailures_ = 0;
    testtools::AgentServiceState serviceState_ = testtools::AgentServiceState::Disconnected;
    QString serviceDetail_;
    QPushButton* refreshButton_ = nullptr;
    QPushButton* adbTerminalButton_ = nullptr;
    QLabel* adbShellIdentity_ = nullptr;
    std::vector<QPushButton*> terminalButtons_;
    QWidget* serialChildren_ = nullptr;
    QToolButton* serialExpandButton_ = nullptr;
    QWidget* adbChildren_ = nullptr;
    QToolButton* adbExpandButton_ = nullptr;
    QWidget* serialGroupRow_ = nullptr;
    QWidget* adbGroupRow_ = nullptr;
    int lastAdbPage_ = MirrorPage;
    int lastSerialPage_ = SerialPage;
    bool closeRequested_ = false;
    bool fileShutdownComplete_ = false;
    FileTransferWorkspace* fileWorkspace_ = nullptr;
    ScreenMirrorPanel* screenMirrorPanel_ = nullptr;
    bool mirrorShutdownComplete_ = false;
    bool maintenanceShutdownComplete_ = false, maintenanceBlocking_ = false;
    bool boardShutdownComplete_ = false;
    std::shared_ptr<testtools::BoardInfoService> boardInfoService_;
    BoardInfoPanel* boardInfoPanel_ = nullptr;
    std::shared_ptr<testtools::DeviceMaintenanceService> maintenanceService_;
    DeviceMaintenancePanel* maintenancePanel_ = nullptr;
    QTimer* deviceRefreshTimer_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    SerialWorkspace* serialWorkspace_ = nullptr;
    SerialTerminalWorkspace* terminalWorkspace_ = nullptr;
    std::shared_ptr<testtools::SerialPortClaims> portClaims_ =
        std::make_shared<testtools::SerialPortClaims>();
    QLabel* activityLabel_ = nullptr;
    QToolButton* taskButton_ = nullptr;
    QMenu* taskMenu_ = nullptr;
    QTimer* taskTimer_ = nullptr;
    QLabel* agentDeviceValue_ = nullptr;
    QPushButton* deployAgentButton_ = nullptr;
    QPushButton* disconnectAgentButton_ = nullptr;
    QPushButton* stopAgentButton_ = nullptr;
    QLabel* agentConnectionDetail_ = nullptr;
    QLabel* agentVersionValue_ = nullptr;
    QLabel* agentCapabilitiesValue_ = nullptr;
    QLabel* agentModelValue_ = nullptr;
    QLabel* agentManufacturerValue_ = nullptr;
    QLabel* agentHardwareValue_ = nullptr;
    QLabel* agentOsValue_ = nullptr;
    QLabel* agentBuildValue_ = nullptr;
    QLabel* agentSecurityValue_ = nullptr;
    std::shared_ptr<testtools::IAgentConnection> agentClient_;
    std::vector<QPushButton*> navigationButtons_;
    testtools::BackgroundTaskGroup scanTasks_;
    testtools::BackgroundTaskGroup agentTasks_;
    testtools::BackgroundTaskGroup terminalTasks_;
    QString agentSummary_ = QStringLiteral("未连接");
    QString lastDeviceScanSignature_;
    QString preferredDeviceSerial_;
    testtools::AdbDevice appliedDevice_;
    std::string agentAdbSerial_;
    std::uint16_t agentForwardPort_ = 0;
    std::uint64_t agentGeneration_ = 0;
    std::shared_ptr<std::atomic<bool>> scanCancel_;
    std::chrono::steady_clock::time_point nextAdbRetry_;
    bool scanning_ = false;
    bool automaticScan_ = false, deviceScanFailed_ = false;
    bool adbServerChecked_ = false;
    bool terminalLaunching_ = false;
    bool agentConnecting_ = false;
    bool passiveAgentProbe_ = false;
    bool serialBusy_ = false;
    bool shuttingDown_ = false;
};

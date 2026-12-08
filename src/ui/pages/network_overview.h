#pragma once
#include "application/support/background_task_group.h"
#include "application/toolbox/toolbox_service.h"
#include "core/serial/serial_types.h"
#include <QtWidgets/QWidget>

class QTreeWidget; class QLabel; class QComboBox; class QPushButton; class QPlainTextEdit;

class NetworkOverview final : public QWidget {
  public:
    NetworkOverview(QWidget* parent, testtools::BackgroundTaskGroup& tasks, std::shared_ptr<testtools::IToolboxHost> host);
    void setActive(bool active);
    void setContext(const testtools::AdbDevice& device, const testtools::ToolboxSession& session,
                    const std::vector<std::string>& capabilities);
    void setTaskState(const testtools::ToolboxSnapshot& task, bool blocked);
    void showOutcome(const testtools::ToolboxSnapshot& task);
    std::function<void(QString)> manageWlan;
    std::function<void(QString,QString)> testWired;
    std::function<void()> connectBoard, reviewTask;
    std::function<void(std::uint64_t)> stopTask;
    std::function<bool(testtools::ToolboxRequest, std::string&)> apply;
  protected:
    void resizeEvent(QResizeEvent*) override;
  private:
    void refresh();
    void checkSelectedLink();
    void selectInterface();
    void render();
    void edit();
    testtools::BackgroundTaskGroup& tasks_;
    std::shared_ptr<testtools::IToolboxHost> host_;
    testtools::AdbDevice device_;
    testtools::ToolboxSession session_;
    testtools::JsonValue inventory_, selected_, details_;
    std::uint64_t revision_ = 0, taskId_ = 0;
    bool active_ = false, busy_ = false, blocked_ = false, userSource_ = false;
    bool checkingLink_ = false;
    bool inventoryCap_ = false, detailsCap_ = false, configureCap_ = false;
    QString issue_;
    QWidget* toolbarSpacer_;
    QTreeWidget* portList_;
    QComboBox *source_, *interfaces_;
    QLabel *status_, *addresses_, *gateways_, *dns_, *profile_, *outcome_;
    QPlainTextEdit* routes_;
    QPushButton *refresh_, *connect_, *edit_, *wireless_, *test_, *cancel_, *review_;
};

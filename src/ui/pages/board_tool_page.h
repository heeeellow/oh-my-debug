#pragma once
#include "application/support/background_task_group.h"
#include "application/toolbox/toolbox_service.h"
#include "core/serial/serial_types.h"
#include <QtWidgets/QWidget>
class QLabel;
class QPushButton;
class QVBoxLayout;
class BoardToolPage : public QWidget {
  public:
    BoardToolPage(QWidget* parent, testtools::BackgroundTaskGroup& tasks, std::string method);
    void setActive(bool active);
    void setContext(const testtools::AdbDevice&,
                    const testtools::ToolboxSession&,
                    const std::vector<std::string>&);
    void setTask(const testtools::ToolboxSnapshot&, bool blocked);
    void outcome(const testtools::ToolboxSnapshot&);
    std::function<void()> connectBoard, reviewTask;
    std::function<void(std::uint64_t)> cancelTask;
    std::function<bool(testtools::ToolboxRequest, std::string&)> apply;

  protected:
    QVBoxLayout* body_;
    testtools::JsonValue data_;
    testtools::ToolboxSession session_;
    void reload(bool background = false);
    bool canUse(const std::string& capability) const;
    bool submit(const std::string& capability, testtools::JsonValue args, std::string secret = {});
    virtual testtools::JsonValue query() const
    {
        return testtools::JsonValue::object();
    }
    virtual void populate() = 0;
    virtual void updateActions() = 0;
    virtual void resetSelection() {}
    QString targetName() const;

  private:
    void updateHeader();
    const std::string method_, prefix_;
    testtools::BackgroundTaskGroup& tasks_;
    testtools::AdbDevice target_;
    std::vector<std::string> caps_;
    QLabel *targetLabel_, *result_;
    QPushButton *refresh_, *connect_, *stop_, *review_;
    std::uint64_t rev_ = 0, jobId_ = 0;
    bool active_ = false, loading_ = false, backgroundRead_ = false, blocked_ = false;
    QString error_;
};

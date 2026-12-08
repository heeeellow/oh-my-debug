#pragma once
#include "board_tool_page.h"
class QComboBox;
class QTreeWidget;
class WlanPage final : public BoardToolPage {
  public:
    WlanPage(QWidget*, testtools::BackgroundTaskGroup&);
    void chooseInterface(const QString& name);

  private:
    void resizeEvent(QResizeEvent* event) override;
    void populate() override;
    void updateActions() override;
    void resetSelection() override
    {
        selectedInterface_.clear();
    }
    testtools::JsonValue query() const override;
    void connectHotspot();
    QString selectedInterface_;
    QComboBox* adapters_;
    QTreeWidget* hotspots_;
    QLabel* summary_;
    QPushButton *radio_, *scan_, *join_, *disconnect_;
};

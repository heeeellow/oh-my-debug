#pragma once
#include "board_tool_page.h"
class QTreeWidget;
class QSpinBox;
class QDoubleSpinBox;
class PwmPage final : public BoardToolPage {
  public:
    PwmPage(QWidget*, testtools::BackgroundTaskGroup&);

  private:
    void populate() override;
    void updateActions() override;
    void startOutput();
    QTreeWidget* channels_;
    QLabel* hint_;
    QSpinBox *frequency_, *seconds_;
    QDoubleSpinBox* duty_;
    QPushButton* output_;
};

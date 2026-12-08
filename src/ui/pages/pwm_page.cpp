#include "pwm_page.h"
#include "core/toolbox/toolbox_contract.h"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <cmath>
using namespace testtools;
PwmPage::PwmPage(QWidget* parent, BackgroundTaskGroup& tasks)
    : BoardToolPage(parent, tasks, "pwm.channel.list")
{
    setObjectName("pwmToolPage");
    channels_ = new QTreeWidget(this);
    channels_->setObjectName("pwmChannels");
    channels_->setRootIsDecorated(false);
    channels_->setAccessibleName(QStringLiteral("PWM 通道"));
    channels_->setHeaderLabels(
        {QStringLiteral("控制器"), QStringLiteral("通道"), QStringLiteral("使用状态")});
    channels_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    channels_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    body_->addWidget(channels_, 1);
    hint_ = new QLabel(this);
    hint_->setTextFormat(Qt::PlainText);
    hint_->setWordWrap(true);
    body_->addWidget(hint_);
    auto* form = new QHBoxLayout;
    body_->addLayout(form);
    auto group = [&](QString name, QWidget* field) {
        auto* col = new QVBoxLayout;
        auto* label = new QLabel(name, this);
        label->setBuddy(field);
        col->addWidget(label);
        col->addWidget(field);
        form->addLayout(col, 1);
    };
    frequency_ = new QSpinBox(this);
    frequency_->setObjectName("pwmFrequency");
    frequency_->setRange(1, 1000000);
    frequency_->setValue(1000);
    frequency_->setSuffix(" Hz");
    group(QStringLiteral("频率"), frequency_);
    duty_ = new QDoubleSpinBox(this);
    duty_->setObjectName("pwmDuty");
    duty_->setRange(0, 100);
    duty_->setDecimals(1);
    duty_->setSingleStep(0.1);
    duty_->setValue(50);
    duty_->setSuffix(" %");
    group(QStringLiteral("有效占空比"), duty_);
    seconds_ = new QSpinBox(this);
    seconds_->setObjectName("pwmSeconds");
    seconds_->setRange(1, 300);
    seconds_->setValue(5);
    seconds_->setSuffix(QStringLiteral(" 秒"));
    group(QStringLiteral("输出时长"), seconds_);
    output_ = new QPushButton(QStringLiteral("开始输出…"), this);
    output_->setProperty("primary", true);
    output_->setObjectName("pwmStart");
    body_->addWidget(output_, 0, Qt::AlignLeft);
    connect(channels_, &QTreeWidget::itemSelectionChanged, this, &PwmPage::updateActions);
    connect(output_, &QPushButton::clicked, this, &PwmPage::startOutput);
    populate();
    updateActions();
}
void PwmPage::populate()
{
    auto* current = channels_->currentItem();
    const QString previous = current ? current->data(0, Qt::UserRole + 1).toString() : QString();
    const int index = current ? current->data(1, Qt::UserRole).toInt() : -1;
    QSignalBlocker block(channels_);
    channels_->clear();
    QTreeWidgetItem* selected = nullptr;
    if (const auto* items = data_.find("channels"))
        for (const auto& item : items->arrayItems()) {
            QString chip = QString::fromStdString(jsonString(item, "chip")),
                    controller = QString::fromStdString(jsonString(item, "controller"));
            int channel = static_cast<int>(jsonInteger(item, "channel"));
            bool available = jsonBoolean(item, "available");
            auto* row = new QTreeWidgetItem(
                channels_,
                {QString::fromStdString(jsonString(item, "name")),
                 chip + " / " + QString::number(channel),
                 available ? QStringLiteral("可申请输出")
                           : QStringLiteral("只读 · ") +
                                 QString::fromStdString(jsonString(item, "reason"))});
            row->setData(0, Qt::UserRole, chip);
            row->setData(0, Qt::UserRole + 1, controller);
            row->setData(1, Qt::UserRole, channel);
            row->setData(2, Qt::UserRole, available);
            row->setToolTip(0, controller);
            auto period = jsonString(item, "period_ns"), duty = jsonString(item, "duty_ns");
            if (!period.empty())
                row->setToolTip(
                    2,
                    QStringLiteral("周期 %1 ns · 有效时间 %2 ns")
                        .arg(QString::fromStdString(period), QString::fromStdString(duty)));
            if (controller == previous && channel == index)
                selected = row;
        }
    if (selected)
        channels_->setCurrentItem(selected);
    else if (channels_->topLevelItemCount())
        channels_->setCurrentItem(channels_->topLevelItem(0));
}
void PwmPage::updateActions()
{
    auto* row = channels_->currentItem();
    const bool available = row && row->data(2, Qt::UserRole).toBool();
    output_->setEnabled(available && canUse("pwm.output"));
    if (!row)
        hint_->setText(data_.isObject()
                           ? QStringLiteral("板端没有枚举到 PWM 通道，请核对驱动和设备树。")
                           : QStringLiteral("连接板端服务后读取 PWM 通道。"));
    else if (!available)
        hint_->setText(row->text(2));
    else
        hint_->setText(QStringLiteral("到时或点击停止后，板端关闭并释放本次申请的通道。"));
}
void PwmPage::startOutput()
{
    auto* row = channels_->currentItem();
    if (!output_->isEnabled() || !row)
        return;
    const auto origin = session_;
    auto args = JsonValue::object(
        {{"controller", JsonValue(row->data(0, Qt::UserRole + 1).toString().toStdString())},
         {"chip", JsonValue(row->data(0, Qt::UserRole).toString().toStdString())},
         {"channel", JsonValue(row->data(1, Qt::UserRole).toInt())},
         {"frequency_hz", JsonValue(frequency_->value())},
         {"duty_permille", JsonValue(static_cast<int>(std::lround(duty_->value() * 10)))},
         {"duration_sec", JsonValue(seconds_->value())}});
    QMessageBox box(QMessageBox::Question,
                    QStringLiteral("确认 PWM 输出"),
                    QStringLiteral("设备 %1 · %2 · %3\n%4 Hz，%5% 占空比，输出 %6 秒。")
                        .arg(targetName(), row->text(0), row->text(1))
                        .arg(frequency_->value())
                        .arg(duty_->value())
                        .arg(seconds_->value()),
                    QMessageBox::NoButton,
                    this);
    box.setTextFormat(Qt::PlainText);
    auto* start = box.addButton(QStringLiteral("开始输出"), QMessageBox::AcceptRole);
    box.setDefaultButton(box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole));
    box.exec();
    if (box.clickedButton() == start && session_.serial == origin.serial &&
        session_.generation == origin.generation)
        submit("pwm.output", std::move(args));
}

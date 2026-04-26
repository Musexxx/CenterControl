#include "workorderselectiondialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QScrollArea>
#include <QFrame>
#include <QJsonObject>

WorkOrderSelectionDialog::WorkOrderSelectionDialog(const QJsonArray& orders, QWidget *parent)
    : QDialog(parent), orderList(orders)
{
    setWindowTitle("选择要加载的工单");
    setMinimumWidth(500);  // 增加宽度以显示更多信息

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // 添加说明标签
    QLabel* label = new QLabel("请选择要加载的工单：", this);
    mainLayout->addWidget(label);

    // 创建滚动区域
    QScrollArea* scrollArea = new QScrollArea(this);
    QWidget* scrollContent = new QWidget(scrollArea);
    QVBoxLayout* scrollLayout = new QVBoxLayout(scrollContent);

    // 添加全选按钮
    QCheckBox* selectAllBox = new QCheckBox("全选", this);
    mainLayout->addWidget(selectAllBox);

    // 添加工单选项
    for (const QJsonValue& value : orders) {
        QJsonObject order = value.toObject();
        QString orderNumber = order["orderNumber"].toString();
        int totalCount = order["totalCount"].toInt();
        int completedCount = order["completedCount"].toInt();
        int duplicateCount = order["duplicateCount"].toInt();
        bool isStopped = order["isCountingStopped"].toBool();

        // 创建更详细的工单信息显示
        QString checkBoxText = QString("工单号: %1  |  总数量: %2  |  已完成: %3  |  重复: %4  |  状态: %5")
                                   .arg(orderNumber)
                                   .arg(totalCount)
                                   .arg(completedCount)
                                   .arg(duplicateCount)
                                   .arg(isStopped ? "已停止" : "进行中");

        QCheckBox* checkBox = new QCheckBox(checkBoxText, scrollContent);
        checkBox->setChecked(true);  // 默认选中

        // 设置工具提示
        checkBox->setToolTip(QString(
                                 "工单号: %1\n"
                                 "总数量: %2\n"
                                 "已完成: %3\n"
                                 "剩余数量: %4\n"
                                 "重复数量: %5\n"
                                 "状态: %6"
                                 ).arg(orderNumber)
                                 .arg(totalCount)
                                 .arg(completedCount)
                                 .arg(totalCount - completedCount)
                                 .arg(duplicateCount)
                                 .arg(isStopped ? "已停止" : "进行中"));

        checkBoxes.append(checkBox);
        scrollLayout->addWidget(checkBox);
    }

    // 设置全选按钮的连接
    connect(selectAllBox, &QCheckBox::stateChanged, [this](int state) {
        for (auto* box : checkBoxes) {
            box->setChecked(state == Qt::Checked);
        }
    });

    scrollContent->setLayout(scrollLayout);
    scrollArea->setWidget(scrollContent);
    scrollArea->setWidgetResizable(true);
    mainLayout->addWidget(scrollArea);

    // 添加按钮
    QHBoxLayout* buttonLayout = new QHBoxLayout;
    QPushButton* okButton = new QPushButton("确定", this);
    QPushButton* cancelButton = new QPushButton("取消", this);

    // 设置按钮样式
    okButton->setStyleSheet(
        "QPushButton {"
        "    background-color: #2196F3;"
        "    color: white;"
        "    border: none;"
        "    padding: 5px 20px;"
        "    border-radius: 3px;"
        "}"
        "QPushButton:hover { background-color: #1976D2; }"
        );

    cancelButton->setStyleSheet(
        "QPushButton {"
        "    background-color: #F5F5F5;"
        "    border: 1px solid #DDDDDD;"
        "    padding: 5px 20px;"
        "    border-radius: 3px;"
        "}"
        "QPushButton:hover { background-color: #EEEEEE; }"
        );

    buttonLayout->addWidget(okButton);
    buttonLayout->addWidget(cancelButton);
    mainLayout->addLayout(buttonLayout);

    connect(okButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    // 调整窗口大小
    resize(600, 400);
}

QStringList WorkOrderSelectionDialog::getSelectedOrders() const
{
    QStringList selectedOrders;
    for (int i = 0; i < checkBoxes.size(); ++i) {
        if (checkBoxes[i]->isChecked()) {
            selectedOrders.append(
                orderList[i].toObject()["orderNumber"].toString()
                );
        }
    }
    return selectedOrders;
}

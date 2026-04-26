#include "mainwindow.h"
#include "workorderselectiondialog.h"
#include "logdeletiondialog.h"
#include "autoclosemessagebox.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QDebug>
#include <QApplication>
#include <exception>
#include <QProgressDialog>
#include <QCloseEvent>
#include <QColor>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QThread>
#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>
#include <QFileInfo>
#include <QAbstractItemModel>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <algorithm>

void MainWindow::setupUI()
{
    setWindowTitle("工单管理中控系统");
    resize(1200, 700);

    QWidget* centralWidget = new QWidget(this);
    setCentralWidget(centralWidget);
    QVBoxLayout* mainLayout = new QVBoxLayout(centralWidget);

    // 创建顶部按钮区域
    QHBoxLayout* topLayout = new QHBoxLayout();

    QPushButton *addButton = new QPushButton("添加工单", this);
    connect(addButton, &QPushButton::clicked, this, &MainWindow::onAddWorkOrder);

    topLayout->addWidget(addButton);
    topLayout->addStretch();

    mainLayout->addLayout(topLayout);

    // 创建表格
    tableWidget = new QTableWidget(this);
    tableWidget->setColumnCount(9);
    tableWidget->setHorizontalHeaderLabels({
        "工单号", "已完成","已上传", "总数量", "剩余数量",
        "失败数量", "重复次数", "状态", "操作"
    });

    // 设置表格样式
    tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    tableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    tableWidget->horizontalHeader()->setSectionResizeMode(8, QHeaderView::Fixed);  // 操作列
    tableWidget->setColumnWidth(8, 400);  // 操作列宽度固定

    mainLayout->addWidget(tableWidget);
}

void MainWindow::updateRowColors()
{
    for (int row = 0; row < tableWidget->rowCount(); ++row) {
        QTableWidgetItem* orderItem = tableWidget->item(row, 0);
        if (!orderItem) continue;

        QString orderNumber = orderItem->text();
        if (!workOrders.contains(orderNumber)) continue;

        WorkOrder* order = workOrders[orderNumber];

        // 设置行的背景色
        QColor bgColor;
        if (order->isCountingStopped) {
            bgColor = QColor(200, 200, 200);  // 灰色表示已停止
        } else if (order->completedCount > order->totalCount) {
            bgColor = QColor(255, 192, 192);  // 红色表示超过
        } else if (order->completedCount == order->totalCount) {
            bgColor = QColor(144, 238, 144);  // 绿色表示完成
        } else {
            // 计算剩余百分比
            double remainingPercent = ((double)(order->totalCount - order->completedCount) / order->totalCount) * 100;
            if (remainingPercent <= 10) {
                bgColor = QColor(255, 255, 0);  // 黄色表示剩余不足10%
            } else {
                bgColor = QColor(255, 255, 255);  // 白色表示正常进行中
            }
        }

        for (int col = 0; col < tableWidget->columnCount() - 1; ++col) {
            QTableWidgetItem* item = tableWidget->item(row, col);
            if (item) {
                item->setBackground(bgColor);
            }
        }
    }
}
void MainWindow::createActionButtons(int row)
{
    QWidget* widget = new QWidget();
    QHBoxLayout* layout = new QHBoxLayout(widget);
    layout->setContentsMargins(5, 2, 5, 2);
    layout->setSpacing(5);

    // 创建按钮并设置样式
    auto createButton = [](const QString& text, const QString& colorStr) {
        QPushButton* btn = new QPushButton(text);
        btn->setMinimumWidth(70);

        // 将颜色字符串转换为QColor对象
        QColor color(colorStr);

        btn->setStyleSheet(
            QString("QPushButton {"
                    "    background-color: %1;"
                    "    color: white;"
                    "    border: none;"
                    "    padding: 5px;"
                    "    border-radius: 3px;"
                    "}"
                    "QPushButton:hover {"
                    "    background-color: %2;"
                    "}"
                    "QPushButton:pressed {"
                    "    background-color: %3;"
                    "}")
                .arg(color.name())
                .arg(color.lighter(110).name())
                .arg(color.darker(110).name())
            );
        return btn;
    };

    // 更新总量按钮
    QPushButton* updateBtn = createButton("更新总量", "#2196F3");
    updateBtn->setProperty("row", row);
    connect(updateBtn, &QPushButton::clicked, this, &MainWindow::onUpdateTotal);

    // 停止计数按钮
    QString orderNumber = tableWidget->item(row, 0)->text();
    bool isStopped = workOrders[orderNumber]->isCountingStopped;
    QPushButton* stopBtn = createButton(
        isStopped ? "继续计数" : "停止计数",
        isStopped ? "#4CAF50" : "#FF9800"
        );
    stopBtn->setProperty("row", row);
    connect(stopBtn, &QPushButton::clicked, this, &MainWindow::onStopCounting);

    // 删除工单按钮
    QPushButton* deleteBtn = createButton("删除工单", "#F44336");
    deleteBtn->setProperty("row", row);
    connect(deleteBtn, &QPushButton::clicked, this, &MainWindow::onDeleteWorkOrder);

    // 删除指定log按钮
    QPushButton* deleteLogBtn = createButton("删除指定log", "#9C27B0");
    deleteLogBtn->setProperty("row", row);
    connect(deleteLogBtn, &QPushButton::clicked, this, &MainWindow::onDeleteSpecificLog);

    // 上传按钮
    QPushButton* uploadBtn = createButton("上传", "#009688");
    uploadBtn->setProperty("row", row);
    connect(uploadBtn, &QPushButton::clicked, this, &MainWindow::onUpload);

    // 添加查看溢出按钮
    QPushButton* viewOverlogBtn = createButton("查看溢出", "#607D8B");  // 使用深灰蓝色
    viewOverlogBtn->setProperty("row", row);
    connect(viewOverlogBtn, &QPushButton::clicked, this, [this, row]() {
        QString orderNumber = tableWidget->item(row, 0)->text();
        checkOverlogFolder(orderNumber);
    });

    layout->addWidget(updateBtn);
    layout->addWidget(stopBtn);
    layout->addWidget(deleteBtn);
    layout->addWidget(deleteLogBtn);
    layout->addWidget(uploadBtn);
    layout->addWidget(viewOverlogBtn);  // 添加新按钮
    layout->addStretch();

    tableWidget->setCellWidget(row, 8, widget);
}

// 添加处理溢出文件夹的函数
void MainWindow::checkOverlogFolder(const QString& orderNumber)
{
    try {
        QString orderPath = archivePath + "/" + orderNumber;
        QString overlogPath = orderPath + "/overlog";
        QDir overlogDir(overlogPath);

        if (!overlogDir.exists()) {
            QMessageBox::information(this, "提示",
                                     QString("工单 %1 无溢出文件夹").arg(orderNumber));
            return;
        }

        // 检查是否有.log文件
        QStringList logFiles = overlogDir.entryList(QStringList() << "*.log", QDir::Files);
        if (logFiles.isEmpty()) {
            QMessageBox::information(this, "提示",
                                     QString("工单 %1 的溢出文件夹中无日志文件").arg(orderNumber));
            return;
        }

        // 打开文件夹
        QDesktopServices::openUrl(QUrl::fromLocalFile(overlogPath));
        LOG_INFO(QString("打开工单 %1 的溢出文件夹").arg(orderNumber));

    } catch (const std::exception& e) {
        LOG_ERROR(QString("打开溢出文件夹时发生错误: %1").arg(e.what()));
        QMessageBox::critical(this, "错误",
                              QString("打开溢出文件夹时发生错误: %1").arg(e.what()));
    }
}
void MainWindow::updateTable()
{
    try {
        tableWidget->setRowCount(workOrders.size());
        int row = 0;

        static QMap<QString, int> lastCompletedCounts;

        QStringList sortedKeys;
        sortedKeys.reserve(workOrders.size());
        for (auto it = workOrders.begin(); it != workOrders.end(); ++it) {
            sortedKeys.append(it.key());
        }
        std::sort(sortedKeys.begin(), sortedKeys.end());

        for (const QString &key : sortedKeys) {
            WorkOrder *order = workOrders[key];

            if (order->completedCount > order->totalCount
                && (!lastCompletedCounts.contains(order->orderNumber)
                    || lastCompletedCounts[order->orderNumber] != order->completedCount)) {

                lastCompletedCounts[order->orderNumber] = order->completedCount;

                QTimer::singleShot(0, this, [this, order]() {
                    QString warningText = QString("工单 %1 已超量！\n"
                                                  "完成数量：%2\n"
                                                  "总数量：%3")
                                              .arg(order->orderNumber)
                                              .arg(order->completedCount)
                                              .arg(order->totalCount);

                    AutoCloseMessageBox *box = new AutoCloseMessageBox(warningText, 5000, this);
                    box->show();
                });
            } else if (order->completedCount <= order->totalCount) {
                lastCompletedCounts.remove(order->orderNumber);
            }

            updateRow(row, order);
            createActionButtons(row);
            row++;
        }

        if (m_workOrderCoordinator) {
            QList<QString> tracked;
            for (const QString &key : sortedKeys) {
                if (!workOrders[key]->isCountingStopped) {
                    tracked.append(key);
                }
            }
            m_workOrderCoordinator->syncTrackedOrders(tracked);
        }
    } catch (const std::exception &e) {
        LOG_ERROR(QString("更新表格时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::updateRow(int row, WorkOrder* order)
{
    try {
        QTableWidgetItem* items[] = {
            new QTableWidgetItem(order->orderNumber),
            new QTableWidgetItem(QString::number(order->completedCount)),
            new QTableWidgetItem(QString::number(order->uploadedCount)),
            new QTableWidgetItem(QString::number(order->totalCount)),
            new QTableWidgetItem(QString::number(order->getRemainingCount())),
            new QTableWidgetItem(QString::number(order->failedCount)),
            new QTableWidgetItem(QString::number(order->duplicateCount)),
            new QTableWidgetItem(order->isCountingStopped ? "已停止" : "进行中")
        };
        // 计算完成率和设置颜色
        double completionRate = (double)order->completedCount / order->totalCount;
        QColor rowColor;

        if (order->completedCount > order->totalCount) {
            rowColor = QColor(255, 200, 200);  // 浅红色
        } else if (order->getRemainingCount() <= 0) {
            rowColor = QColor(200, 255, 200);  // 浅绿色
        } else if (order->getRemainingCount() <= order->totalCount * 0.1) {
            rowColor = QColor(255, 255, 200);  // 浅黄色
        }

        // 应用样式到所有列
        for (int i = 0; i < 8; i++) {
            items[i]->setTextAlignment(Qt::AlignCenter);
            if (rowColor.isValid()) {
                items[i]->setBackground(rowColor);
            }
            tableWidget->setItem(row, i, items[i]);
        }
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新行时发生异常: %1").arg(e.what()));
    }
}

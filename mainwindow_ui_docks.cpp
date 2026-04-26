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

void MainWindow::setupMessagesDock()
{
    try {
        LOG_INFO("开始设置消息提示窗口");

        // 创建 dock widget
        if (!messagesDock) {
            messagesDock = new QDockWidget(tr("消息提示"), this);
            messagesDock->setObjectName("messagesDock");
            messagesDock->setAllowedAreas(Qt::BottomDockWidgetArea);
            messagesDock->setFeatures(QDockWidget::DockWidgetMovable |
                                      QDockWidget::DockWidgetFloatable);
        }

        // 创建列表控件
        if (!messagesList) {
            messagesList = new QListWidget(messagesDock);
            messagesList->setMinimumHeight(100);
            messagesList->setMaximumHeight(200);

            // 设置样式表
            messagesList->setStyleSheet(
                "QListWidget {"
                "    background-color: #f5f5f5;"
                "    border: 1px solid #ddd;"
                "    border-radius: 4px;"
                "}"
                "QListWidget::item {"
                "    padding: 6px;"
                "    border-bottom: 1px solid #eee;"
                "}"
                "QListWidget::item:selected {"
                "    background-color: #e3f2fd;"
                "    color: #1976d2;"
                "}"
                );

            // 添加初始提示信息
            QListWidgetItem* placeholderItem = new QListWidgetItem("暂无消息...");
            placeholderItem->setTextAlignment(Qt::AlignCenter);
            placeholderItem->setFlags(placeholderItem->flags() & ~Qt::ItemIsSelectable);
            messagesList->addItem(placeholderItem);

            // 设置自动滚动到底部
            connect(messagesList->model(), &QAbstractItemModel::rowsInserted,
                    messagesList, &QListWidget::scrollToBottom);
        }

        // 设置 dock widget 的主控件
        messagesDock->setWidget(messagesList);

        // 添加到主窗口底部
        addDockWidget(Qt::BottomDockWidgetArea, messagesDock);

        // 始终显示 dock
        messagesDock->show();

        LOG_INFO("消息提示窗口设置完成");

    } catch (const std::exception& e) {
        LOG_ERROR(QString("设置消息提示窗口失败：%1").arg(e.what()));
        throw;
    }
}
void MainWindow::addMessage(const QString& message, const QColor& color )
{
    if (!messagesList) return;

    // 如果只有占位消息，先清除
    if (messagesList->count() == 1 &&
        messagesList->item(0)->text() == "暂无消息...") {
        messagesList->clear();
    }

    // 添加时间戳
    QString timeStamp = QDateTime::currentDateTime().toString("HH:mm:ss");
    QListWidgetItem* item = new QListWidgetItem(QString("[%1] %2").arg(timeStamp).arg(message));
    item->setForeground(color);

    // 限制消息数量，保留最新的100条
    while (messagesList->count() >= 100) {
        delete messagesList->takeItem(0);
    }

    messagesList->addItem(item);
}

// 设置定时同步功能
void MainWindow::setupSyncTimer()
{
    try {
        // 创建定时器
        syncTimer = new QTimer(this);
        
        // 设置定时器间隔为1分钟（60000毫秒）
        syncTimer->setInterval(60000);
        
        // 连接定时器信号到同步槽函数
        connect(syncTimer, &QTimer::timeout, this, &MainWindow::syncAllWorkOrderCounts);
        
        // 启动定时器
        syncTimer->start();
        
        LOG_INFO("定时同步功能已启动，间隔时间: 60秒");
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("设置定时同步功能时发生异常: %1").arg(e.what()));
    }
}

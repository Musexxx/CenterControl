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
        setupWorkOrderTableMonitor();
        
        LOG_INFO("定时同步功能已启动，间隔时间: 60秒");
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("设置定时同步功能时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::setupWorkOrderTableMonitor()
{
    if (workOrderTableFilePath.isEmpty()) {
        LOG_WARNING("未配置 WorkOrderSync/TableFilePath，跳过工单表同步监控");
        return;
    }

    if (!m_workOrderTableWatcher) {
        m_workOrderTableWatcher = new QFileSystemWatcher(this);
        connect(m_workOrderTableWatcher, &QFileSystemWatcher::fileChanged,
                this, [this](const QString &) { reloadWorkOrderTableIfChanged(true); });
    }

    const QFileInfo tableInfo(workOrderTableFilePath);
    const QString canonicalPath = tableInfo.exists() ? tableInfo.canonicalFilePath() : QString();
    const QString watchPath = canonicalPath.isEmpty() ? workOrderTableFilePath : canonicalPath;
    if (!watchPath.isEmpty() && !m_workOrderTableWatcher->files().contains(watchPath)) {
        m_workOrderTableWatcher->addPath(watchPath);
    }

    if (!m_workOrderTablePollTimer) {
        m_workOrderTablePollTimer = new QTimer(this);
        m_workOrderTablePollTimer->setInterval(workOrderTablePollIntervalMs);
        connect(m_workOrderTablePollTimer, &QTimer::timeout,
                this, [this]() { reloadWorkOrderTableIfChanged(false); });
    }
    m_workOrderTablePollTimer->start();

    LOG_INFO(QString("工单表同步监控已启动: file=%1, poll=%2ms")
                 .arg(workOrderTableFilePath)
                 .arg(workOrderTablePollIntervalMs));

    reloadWorkOrderTableIfChanged(true);
}

void MainWindow::reloadWorkOrderTableIfChanged(bool forceReload)
{
    if (workOrderTableFilePath.isEmpty()) {
        return;
    }

    QFileInfo fileInfo(workOrderTableFilePath);
    if (!fileInfo.exists() || !fileInfo.isFile()) {
        if (forceReload) {
            LOG_WARNING(QString("工单表文件不存在或不可访问: %1").arg(workOrderTableFilePath));
        }
        return;
    }

    const QDateTime modifiedUtc = fileInfo.lastModified().toUTC();
    const qint64 fileSize = fileInfo.size();
    if (!forceReload && modifiedUtc == m_workOrderTableLastModifiedUtc && fileSize == m_workOrderTableLastSize) {
        return;
    }

    bool ok = false;
    const QSet<QString> fileOrders = parseWorkOrderTableFile(&ok);
    if (!ok) {
        LOG_WARNING(QString("工单表读取失败，本次保持上一版缓存: %1").arg(workOrderTableFilePath));
        return;
    }

    m_workOrderTableLastModifiedUtc = modifiedUtc;
    m_workOrderTableLastSize = fileSize;
    m_dailyTableOrders = fileOrders;

    int importedCount = 0;
    for (const QString &orderNumber : fileOrders) {
        if (deletedWorkOrders.contains(orderNumber) || workOrders.contains(orderNumber)
            || m_pendingWorkOrders.contains(orderNumber)) {
            continue;
        }
        onNewWorkOrderReceived("TABLE", orderNumber);
        importedCount++;
    }

    // 某些编辑器会以原子替换方式写文件，fileChanged 后需要重新加监听。
    if (m_workOrderTableWatcher) {
        const QString canonicalPath = fileInfo.canonicalFilePath();
        const QString watchPath = canonicalPath.isEmpty() ? workOrderTableFilePath : canonicalPath;
        if (!watchPath.isEmpty() && !m_workOrderTableWatcher->files().contains(watchPath)) {
            m_workOrderTableWatcher->addPath(watchPath);
        }
    }

    LOG_INFO(QString("工单表刷新完成: 总计%1, 新增导入%2, 优先级=%3")
                 .arg(fileOrders.size())
                 .arg(importedCount)
                 .arg(dailyTablePriority));
}

QSet<QString> MainWindow::parseWorkOrderTableFile(bool *ok) const
{
    QSet<QString> orders;
    QFile file(workOrderTableFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (ok) {
            *ok = false;
        }
        return orders;
    }

    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString raw = in.readLine().trimmed();
        if (raw.isEmpty()) {
            continue;
        }

        QString orderNumber = raw;
        if (orderNumber.startsWith('#') || orderNumber.startsWith(';')) {
            continue;
        }
        orderNumber = orderNumber.simplified();
        orders.insert(orderNumber);
    }

    if (ok) {
        *ok = true;
    }
    return orders;
}

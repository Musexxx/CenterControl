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

void MainWindow::setupWebSocketServer()
{
    try {
        m_webSocketServer = new WebSocketServer(this);

        LOG_INFO("设置WebSocket服务器信号连接...");

        connect(m_webSocketServer, &WebSocketServer::clientConnected,
                this, &MainWindow::onClientConnected);
        connect(m_webSocketServer, &WebSocketServer::clientDisconnected,
                this, &MainWindow::onClientDisconnected);
        connect(m_webSocketServer, &WebSocketServer::newWorkOrderReceived,
                this, &MainWindow::onNewWorkOrderReceived);
        connect(m_webSocketServer, &WebSocketServer::connectionStatusChanged,
                this, &MainWindow::onWebSocketStatusChanged);

        LOG_INFO("WebSocket服务器信号连接完成");

        // 从配置文件读取端口号
        QSettings settings("config.ini", QSettings::IniFormat);
        int port = settings.value("WebSocket/Port", 8080).toInt();

        if (!m_webSocketServer->start(port)) {
            LOG_ERROR("WebSocket服务器启动失败");
        }

    } catch (const std::exception& e) {
        LOG_ERROR(QString("设置WebSocket服务器时发生错误：%1").arg(e.what()));
        throw;
    }
}
void MainWindow::setupConnectionsDock()
{
    try {
        LOG_INFO("开始设置连接状态显示窗口");

        // 创建 dock widget
        if (!connectedMachinesDock) {
            connectedMachinesDock = new QDockWidget(tr("已连接设备"), this);
            connectedMachinesDock->setObjectName("connectedMachinesDock");
            connectedMachinesDock->setAllowedAreas(Qt::RightDockWidgetArea | Qt::LeftDockWidgetArea);
            connectedMachinesDock->setFeatures(QDockWidget::DockWidgetMovable |
                                               QDockWidget::DockWidgetFloatable);
        }

        // 创建列表控件
        if (!connectedMachinesList) {
            connectedMachinesList = new QListWidget(connectedMachinesDock);
            connectedMachinesList->setMinimumWidth(150);

            // 设置样式表
            connectedMachinesList->setStyleSheet(
                "QListWidget {"
                "    background-color: #f5f5f5;"
                "    border: 1px solid #ddd;"
                "    border-radius: 4px;"
                "}"
                "QListWidget::item {"
                "    padding: 8px;"
                "    border-bottom: 1px solid #eee;"
                "}"
                "QListWidget::item:selected {"
                "    background-color: #e3f2fd;"
                "    color: #1976d2;"
                "}"
                );

            // 当没有机器连接时，添加提示信息
            QListWidgetItem* placeholderItem = new QListWidgetItem("等待设备连接...");
            placeholderItem->setTextAlignment(Qt::AlignCenter);
            placeholderItem->setFlags(placeholderItem->flags() & ~Qt::ItemIsSelectable); // 设置为不可选中
            connectedMachinesList->addItem(placeholderItem);
        }

        // 设置 dock widget 的主控件
        connectedMachinesDock->setWidget(connectedMachinesList);

        // 添加到主窗口右侧
        addDockWidget(Qt::RightDockWidgetArea, connectedMachinesDock);

        // 始终显示 dock
        connectedMachinesDock->show();

        LOG_INFO("连接状态显示窗口设置完成");

    } catch (const std::exception& e) {
        LOG_ERROR(QString("设置连接状态显示窗口失败：%1").arg(e.what()));
        throw;
    }
}
void MainWindow::onClientConnected(const QString& machineId)
{
    try {
        if (!connectedMachinesList || !connectedMachinesDock) {
            LOG_ERROR("连接状态显示控件未初始化");
            return;
        }

        LOG_INFO(QString("机器 %1 已连接").arg(machineId));

        // 如果列表中只有一个项目且是提示信息，则清空列表
        if (connectedMachinesList->count() == 1) {
            QListWidgetItem* item = connectedMachinesList->item(0);
            if (item && item->text() == "等待设备连接...") {
                connectedMachinesList->clear();
            }
        }

        // 检查是否已存在
        for (int i = 0; i < connectedMachinesList->count(); ++i) {
            QListWidgetItem* item = connectedMachinesList->item(i);
            if (item && item->data(Qt::UserRole).toString() == machineId) {
                return;  // 已存在，不重复添加
            }
        }

        // 添加新连接的机器
        QListWidgetItem* item = new QListWidgetItem(QString("机器 %1").arg(machineId));
        item->setData(Qt::UserRole, machineId);
        connectedMachinesList->addItem(item);

    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理客户端连接时发生错误：%1").arg(e.what()));
    }
}

void MainWindow::onClientDisconnected(const QString& machineId)
{
    try {
        if (!connectedMachinesList || !connectedMachinesDock) {
            LOG_ERROR("连接状态显示控件未初始化");
            return;
        }

        LOG_INFO(QString("机器 %1 已断开连接").arg(machineId));

        // 查找并移除断开连接的机器
        for (int i = 0; i < connectedMachinesList->count(); ++i) {
            QListWidgetItem* item = connectedMachinesList->item(i);
            if (item && item->data(Qt::UserRole).toString() == machineId) {
                delete connectedMachinesList->takeItem(i);
                break;
            }
        }

        // 如果没有连接的机器，显示提示信息
        if (connectedMachinesList->count() == 0) {
            QListWidgetItem* placeholderItem = new QListWidgetItem("等待设备连接...");
            placeholderItem->setTextAlignment(Qt::AlignCenter);
            placeholderItem->setFlags(placeholderItem->flags() & ~Qt::ItemIsSelectable);
            connectedMachinesList->addItem(placeholderItem);
        }

    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理客户端断开时发生错误：%1").arg(e.what()));
    }
}

void MainWindow::onNewWorkOrderReceived(const QString& machineId, const QString& orderNumber)
{
    LOG_INFO(QString("从机器 %1 接收到新工单: %2").arg(machineId).arg(orderNumber));

    try {
        if (deletedWorkOrders.contains(orderNumber)) {
            LOG_INFO(QString("工单 %1 在删除列表中，跳过添加").arg(orderNumber));
            return;
        }
        if (workOrders.contains(orderNumber)) {
            LOG_INFO(QString("工单 %1 已存在，跳过添加").arg(orderNumber));
            return;
        }
        if (m_pendingWorkOrders.contains(orderNumber)) {
            LOG_INFO(QString("工单 %1 正在初始化中，跳过重复请求").arg(orderNumber));
            return;
        }

        // 尝试从配置文件获取总量
        int totalCount = getWorkorderTotalCount(orderNumber);
        if (totalCount < 0) {
            LOG_WARNING(QString("工单 %1 在配置文件中未找到或配置信息有误，跳过添加").arg(orderNumber));
            return;
        }

        m_pendingWorkOrders.insert(orderNumber);

        // 使用QTimer延迟处理工单初始化
        QTimer::singleShot(0, this, [this, machineId, orderNumber, totalCount]() {
            try {
                initializeNewWorkOrder(machineId, orderNumber, totalCount);
            } catch (const std::exception& e) {
                LOG_ERROR(QString("初始化工单 %1 时发生错误: %2")
                              .arg(orderNumber).arg(e.what()));
                addMessage(QString("工单 %1 初始化失败: %2")
                               .arg(orderNumber).arg(e.what()), Qt::red);
            }
            m_pendingWorkOrders.remove(orderNumber);
        });

    } catch (const std::exception& e) {
        m_pendingWorkOrders.remove(orderNumber);
        LOG_ERROR(QString("添加工单时发生异常：%1").arg(e.what()));
    }
}

// 新增onNewWorkOrderReceived辅助函数，处理工单初始化
void MainWindow::initializeNewWorkOrder(const QString& machineId,
                                        const QString& orderNumber,
                                        int totalCount)
{
    try {
        // 检查并创建工单文件夹
        checkAndCreateOrderFolder(orderNumber);
        checkAndCreateUploadStatusFile(orderNumber);

        QString orderPath = archivePath + "/" + orderNumber;

        addMessage(QString("新工单已登记（归档轮询）: %1 (机器: %2)")
                       .arg(orderNumber)
                       .arg(machineId),
                   Qt::darkGreen);

        // 使用QTimer延迟处理文件扫描和上传
        QTimer::singleShot(100, this, [this, orderNumber, orderPath, totalCount]() {
            try {
                processWorkOrderFiles(orderNumber, orderPath, totalCount);
            } catch (const std::exception& e) {
                LOG_ERROR(QString("处理工单 %1 文件时发生错误: %2")
                              .arg(orderNumber).arg(e.what()));
                if (workOrders.contains(orderNumber)) {
                    delete workOrders[orderNumber];
                    workOrders.remove(orderNumber);
                }
                throw;
            }
        });

    } catch (const std::exception& e) {
        if (workOrders.contains(orderNumber)) {
            delete workOrders[orderNumber];
            workOrders.remove(orderNumber);
        }
        throw;
    }
}

// 新增onNewWorkOrderReceived辅助函数，处理工单文件
void MainWindow::processWorkOrderFiles(const QString& orderNumber,
                                       const QString& orderPath,
                                       int totalCount)
{
    QDir orderDir(orderPath);
    QStringList logFiles = orderDir.entryList(QStringList() << "*.log", QDir::Files);

    // 初始化上传状态
    QJsonObject status = readUploadStatus(orderNumber);
    QJsonObject logs = status["logs"].toObject();

    // 记录现有文件到上传状态
    for (const QString& logFile : logFiles) {
        QString ssdCode = QFileInfo(logFile).baseName();
        if (!logs.contains(ssdCode)) {
            logs[ssdCode] = false;
        }
    }
    status["logs"] = logs;
    saveUploadStatus(orderNumber, status);

    // 检查overlog文件夹
    QDir overlogDir(orderPath + "/overlog");
    int overlogCount = 0;
    if (overlogDir.exists()) {
        QStringList overlogFiles = overlogDir.entryList(QStringList() << "*.log", QDir::Files);
        overlogCount = overlogFiles.count();
    }

    // 检查completed文件夹
    QDir completedDir(orderPath + "/completed");
    int completedCount = 0;
    if (completedDir.exists()) {
        QStringList completedFiles = completedDir.entryList(QStringList() << "*.log", QDir::Files);
        completedCount = completedFiles.count();
    }

    int currentCount = logFiles.count() + overlogCount + completedCount;

    // 幂等初始化：已存在则复用对象，避免重复 new 覆盖造成泄漏。
    WorkOrder* workOrder = workOrders.value(orderNumber, nullptr);
    if (!workOrder) {
        workOrder = new WorkOrder(orderNumber, totalCount);
        workOrders.insert(orderNumber, workOrder);
    } else {
        workOrder->totalCount = totalCount;
    }
    workOrder->completedCount = currentCount;
    
    // 初始化已上传数量（从completed文件夹统计）
    updateUploadedCountFromCompleted(orderNumber);

    // 记录现有文件到上传状态（用于手动上传功能）
    for (const QString& logFile : logFiles) {
        QString ssdCode = QFileInfo(logFile).baseName();
        if (!logs.contains(ssdCode)) {
            logs[ssdCode] = false;
        }
    }
    status["logs"] = logs;
    saveUploadStatus(orderNumber, status);

    // 更新界面
    updateTable();

    LOG_INFO(QString("添加新工单：%1，总数量：%2，当前完成数量：%3，待上传文件：%4")
                 .arg(orderNumber)
                 .arg(totalCount)
                 .arg(currentCount)
                 .arg(logFiles.size()));

    addMessage(QString("工单 %1 初始化完成，待上传文件：%2")
                   .arg(orderNumber)
                   .arg(logFiles.size()), Qt::darkGreen);

    // 初始化自动上传管理器中的工单状态
    if (autoUploadManager) {
        autoUploadManager->setWorkOrderTotalCount(orderNumber, totalCount);
        autoUploadManager->setWorkOrderUploadedCount(orderNumber, workOrder->uploadedCount);
        autoUploadManager->updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
    }

    // 检查是否应该触发自动上传
    if (autoUploadManager && autoUploadEnabled) {
        LOG_INFO(QString("检查WebSocket工单 %1 是否需要自动上传").arg(orderNumber));
        autoUploadManager->checkAndUploadOrder(orderNumber);
    }

    checkArchivePollerStatus();
}
void MainWindow::updateConnectionsList()
{
    m_connectionsListWidget->clear();
    QStringList machines = m_webSocketServer->getConnectedMachines();

    for (const QString& machineId : machines) {
        QListWidgetItem* item = new QListWidgetItem(
            QIcon(":/icons/computer.png"),  // 假设有这个图标
            QString("机器 %1").arg(machineId)
            );
        item->setToolTip(QString("机器ID: %1\n状态: 已连接").arg(machineId));
        m_connectionsListWidget->addItem(item);
    }
}

void MainWindow::addWorkOrder(const QString& orderNumber)
{
    if (m_uniqueWorkOrders.contains(orderNumber)) {
        return;
    }

    m_uniqueWorkOrders.insert(orderNumber);

    // 从配置文件读取工单信息
    if (workorderSettings->contains(orderNumber + "/TotalCount")) {
        int totalCount = workorderSettings->value(orderNumber + "/TotalCount").toInt();

        // 创建新工单
        WorkOrder* order = new WorkOrder(orderNumber, totalCount);
        workOrders[orderNumber] = order;

        // 更新界面
        updateTable();
        LOG_INFO(QString("已添加新工单: %1, 总数: %2").arg(orderNumber).arg(totalCount));
    } else {
        LOG_WARNING(QString("工单配置文件中未找到工单信息: %1").arg(orderNumber));
    }
}

bool MainWindow::isWorkOrderExists(const QString& orderNumber) const
{
    return workOrders.contains(orderNumber);
}

void MainWindow::onWebSocketStatusChanged(const QString& status)
{
    statusBar()->showMessage(status);
}

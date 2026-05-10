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
#include <QMetaType>
#include <QDir>
#include <QDirIterator>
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

void MainWindow::loadConfig()
{
    LOG_INFO("开始加载配置");

    if (!QFile::exists("config.ini")) {
        LOG_WARNING("配置文件不存在");
        throw std::runtime_error("配置文件 config.ini 不存在");
    }

    QSettings settings("config.ini", QSettings::IniFormat);

    // 读取路径配置
    archivePath = settings.value("Path/ArchiveFolder", "").toString();
    workordersRootPath = settings.value("Path/WorkordersRoot", "").toString();

    if (archivePath.isEmpty()) {
        LOG_ERROR("配置文件中归档路径无效");
        throw std::runtime_error("配置文件中归档路径无效");
    }

    if (!validateNetworkPath(archivePath)) {
        LOG_ERROR(QString("无法访问归档路径: %1").arg(archivePath));
        throw std::runtime_error(QString("无法访问归档路径: %1").arg(archivePath).toStdString());
    }

    if (!workordersRootPath.isEmpty() && !validateNetworkPath(workordersRootPath)) {
        LOG_ERROR(QString("无法访问工单根路径: %1").arg(workordersRootPath));
        throw std::runtime_error(QString("无法访问工单根路径: %1").arg(workordersRootPath).toStdString());
    }

    archivePollIntervalMs = settings.value("ArchivePoll/IntervalMs", 3000).toInt();

    // 兼容旧的工单配置方式，如果WorkordersRoot为空则使用旧方式
    if (workordersRootPath.isEmpty()) {
        workorderConfigPath = settings.value("Path/WorkorderConfig", "").toString();
        if (workorderConfigPath.isEmpty()) {
            LOG_ERROR("配置文件中未指定工单配置路径");
            throw std::runtime_error("配置文件中未指定工单配置路径");
        }

        // 初始化工单配置对象
        workorderSettings = new QSettings(workorderConfigPath, QSettings::IniFormat);
        LOG_INFO("工单配置文件路径: " + workorderConfigPath);
    } else {
        LOG_INFO("使用新的工单配置方式，工单根路径: " + workordersRootPath);
        workorderSettings = nullptr; // 新方式不需要QSettings对象
    }

    // 读取自动上传配置
    autoUploadBatchSize = settings.value("AutoUpload/BatchSize", 20).toInt();
    autoUploadMaxRetryCount = settings.value("AutoUpload/MaxRetryCount", 3).toInt();
    autoUploadRetryDelay = settings.value("AutoUpload/RetryDelay", 5000).toInt();
    autoUploadTimeout = settings.value("AutoUpload/UploadTimeout", 60000).toInt();
    autoUploadEnabled = settings.value("AutoUpload/EnableAutoUpload", true).toBool();
    autoUploadCompletedFolderName = settings.value("AutoUpload/CompletedFolderName", "completed").toString();
    autoUploadBatchInterval = settings.value("AutoUpload/BatchInterval", 2000).toInt();
    autoUploadTimerInterval = settings.value("AutoUpload/TimerInterval", 600000).toInt();

    // 读取自动清理配置（整数：0 关闭，1 严格完成，>1 启用并放宽近完成清理）
    {
        const QVariant v = settings.value("AutoUpload/EnableAutoCleanup", 0);
        if (v.typeId() == QMetaType::Bool) {
            autoCleanupMode = v.toBool() ? 1 : 0;
        } else {
            autoCleanupMode = v.toInt();
        }
        if (autoCleanupMode < 0) {
            autoCleanupMode = 0;
        }
    }
    autoCleanupThreshold = settings.value("AutoUpload/AutoCleanupThreshold", 1000).toInt();
    dailyTablePriority = settings.value("WorkOrderSync/DailyTablePriority", 1).toInt();
    workOrderTablePollIntervalMs = settings.value("WorkOrderSync/PollIntervalMs", 10000).toInt();
    workOrderTableFilePath = settings.value("WorkOrderSync/TableFilePath", "").toString().trimmed();
    workOrderTablePollIntervalMs = qMax(1000, workOrderTablePollIntervalMs);
    dailyTablePriority = (dailyTablePriority == 0) ? 0 : 1;

    LOG_INFO(QString("自动上传配置 - 批量大小: %1, 最大重试: %2, 启用状态: %3, 定时遍历: %4秒")
                 .arg(autoUploadBatchSize)
                 .arg(autoUploadMaxRetryCount)
                 .arg(autoUploadEnabled ? "启用" : "禁用")
                 .arg(autoUploadTimerInterval / 1000));

    LOG_INFO(QString("自动清理配置 - 模式: %1 (0=关, 1=严格完成, >1=放宽近完成), 工单数阈值: %2")
                 .arg(autoCleanupMode)
                 .arg(autoCleanupThreshold));

    LOG_INFO(QString("工单表同步配置 - 文件: %1, 轮询间隔: %2 ms, DailyTablePriority: %3")
                 .arg(workOrderTableFilePath.isEmpty() ? "(未配置)" : workOrderTableFilePath)
                 .arg(workOrderTablePollIntervalMs)
                 .arg(dailyTablePriority));

    LOG_INFO(QString("归档轮询间隔: %1 ms").arg(archivePollIntervalMs));

    LOG_INFO("配置加载完成");
}

void MainWindow::checkArchivePollerStatus()
{
    LOG_INFO(QString("归档轮询状态: interval=%1ms, polling=%2, work_orders=%3")
                 .arg(archivePollIntervalMs)
                 .arg(m_workOrderCoordinator && m_workOrderCoordinator->isPolling() ? "yes" : "no")
                 .arg(workOrders.size()));
}

bool MainWindow::validateNetworkPath(const QString& path)
{
    try {
        // 检查路径是否为空
        if (path.isEmpty()) {
            return false;
        }

        // 使用QDir检查路径是否存在且可访问
        QDir dir(path);
        if (!dir.exists()) {
            LOG_WARNING(QString("路径不存在: %1").arg(path));
            return false;
        }

        // 轻量探测：只尝试读取首个条目，避免对大型 UNC 目录做全量枚举。
        QDirIterator iterator(path, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                              QDirIterator::NoIteratorFlags);
        if (iterator.hasNext()) {
            iterator.next();
            LOG_INFO(QString("成功验证网络路径: %1，首个条目: %2")
                         .arg(path, iterator.fileName()));
        } else {
            LOG_INFO(QString("成功验证网络路径: %1，目录为空").arg(path));
        }
        
        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(QString("验证网络路径时发生异常: %1 - %2").arg(path).arg(e.what()));
        return false;
    }
}
int MainWindow::getWorkorderTotalCount(const QString& orderNumber)
{
    try {
        // 优先使用新的工单配置方式（从NUM.txt文件读取）
        if (!workordersRootPath.isEmpty()) {
            QString numFilePath = workordersRootPath + "/" + orderNumber + "/NUM.txt";
            QFile numFile(numFilePath);
            
            if (numFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
                QTextStream in(&numFile);
                QString content = in.readAll().trimmed();
                numFile.close();
                
                bool ok;
                int totalCount = content.toInt(&ok);
                
                if (ok && totalCount > 0) {
                    LOG_INFO(QString("从NUM.txt文件读取工单 %1 总数: %2").arg(orderNumber).arg(totalCount));
                    return totalCount;
                } else {
                    LOG_WARNING(QString("NUM.txt文件内容无效: %1").arg(content));
                }
            } else {
                LOG_WARNING(QString("无法打开NUM.txt文件: %1").arg(numFilePath));
            }
        }
        
        // 如果新方式失败或未配置，回退到旧的配置方式
        if (workorderSettings) {
            // 创建锁文件
            QString lockFilePath = QFileInfo(workorderSettings->fileName()).path() + "/workorder.lock";
            QFile lockFile(lockFilePath);

            // 尝试获取文件锁
            if (!tryLockConfigFile(lockFile)) {
                LOG_ERROR(QString("无法获取配置文件锁 - 工单: %1").arg(orderNumber));
                return -1;
            }

            // 使用RAII方式确保锁文件被释放
            struct LockGuard {
                QFile& lockFile;
                MainWindow* window;
                LockGuard(QFile& f, MainWindow* w) : lockFile(f), window(w) {}
                ~LockGuard() { window->unlockConfigFile(lockFile); }
            } guard(lockFile, this);

            // 重新加载配置确保获取最新数据
            workorderSettings->sync();

            // 直接从 WorkOrders 组读取值
            workorderSettings->beginGroup("WorkOrders");
            bool ok;
            int totalCount = workorderSettings->value(orderNumber, -1).toInt(&ok);
            workorderSettings->endGroup();

            if (ok && totalCount > 0) {
                LOG_INFO(QString("从旧配置文件读取工单 %1 总数: %2").arg(orderNumber).arg(totalCount));
                return totalCount;
            }
        }

        LOG_ERROR(QString("无法获取工单 %1 的总数").arg(orderNumber));
        return -1;

    } catch (const std::exception& e) {
        LOG_ERROR(QString("读取工单配置时发生异常: %1").arg(e.what()));
        return -1;
    }
}

void MainWindow::saveWorkOrders()
{
    try {
        // 如果没有工单，删除保存文件并返回
        if (workOrders.isEmpty()) {
            QFile file(getWorkOrdersFilePath());
            if (file.exists()) {
                file.remove();
                LOG_INFO("没有工单信息需要保存，已删除保存文件");
            }
            return;
        }

        QJsonArray ordersArray;

        // 遍历当前所有工单
        for (auto it = workOrders.begin(); it != workOrders.end(); ++it) {
            QJsonObject orderObj;
            orderObj["orderNumber"] = it.key();
            orderObj["totalCount"] = it.value()->totalCount;
            orderObj["completedCount"] = it.value()->completedCount;
            orderObj["duplicateCount"] = it.value()->duplicateCount;
            orderObj["isCountingStopped"] = it.value()->isCountingStopped;
            ordersArray.append(orderObj);
        }

        QJsonDocument doc(ordersArray);

        // 保存到文件
        QFile file(getWorkOrdersFilePath());
        if (!file.open(QIODevice::WriteOnly)) {
            LOG_ERROR("无法打开工单保存文件");
            return;
        }

        file.write(doc.toJson());
        LOG_INFO(QString("已保存 %1 个工单信息").arg(workOrders.size()));

    } catch (const std::exception& e) {
        LOG_ERROR(QString("保存工单信息时发生错误: %1").arg(e.what()));
    }
}
void MainWindow::closeEvent(QCloseEvent *event)
{
    if (isExiting) {
        event->accept();
        return;
    }

    LOG_INFO("开始处理程序关闭事件...");

    static bool alreadySaving = false;
    if (!alreadySaving) {
        alreadySaving = true;

        if (m_workOrderCoordinator) {
            LOG_INFO("停止归档目录轮询...");
            m_workOrderCoordinator->stop();
        }

        if (autoUploadManager) {
            LOG_INFO("停止自动上传任务...");
            autoUploadManager->stopAllTasks();
        }
    }

    LOG_INFO("程序关闭事件处理完成");
    event->accept();
}

// 加载上次的工单信息
void MainWindow::loadPreviousWorkOrders()
{
    if (m_cliSkipWorkOrderLoad) {
        return;
    }

    QFile file(getWorkOrdersFilePath());
    if (!file.exists()) {
        return;
    }

    if (!file.open(QIODevice::ReadOnly)) {
        LOG_ERROR("无法打开工单保存文件");
        file.remove();
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();

    if (doc.isNull() || !doc.isArray() || doc.array().isEmpty()) {
        LOG_WARNING("工单保存文件无效或为空");
        file.remove();
        return;
    }

    QStringList selectedOrders;
    bool shouldLoad = false;

    if (m_cliAutoLoadWorkOrders) {
        shouldLoad = true;
        for (const QJsonValue& value : doc.array()) {
            const QString orderNumber = value.toObject().value(QStringLiteral("orderNumber")).toString();
            if (!orderNumber.isEmpty()) {
                selectedOrders.append(orderNumber);
            }
        }
        LOG_INFO(QString("命令行自动加载：共 %1 笔工单").arg(selectedOrders.size()));
    } else {
        QMessageBox::StandardButton reply = QMessageBox::question(
            this,
            "加载工单",
            QString("检测到上次保存的 %1 个工单信息，是否加载？").arg(doc.array().size()),
            QMessageBox::Yes | QMessageBox::No
            );

        if (reply == QMessageBox::Yes) {
            WorkOrderSelectionDialog dlg(doc.array(), this);
            if (dlg.exec() == QDialog::Accepted) {
                selectedOrders = dlg.getSelectedOrders();
                shouldLoad = true;
            }
        }
    }

    if (shouldLoad && !selectedOrders.isEmpty()) {
        // 使用QTimer延迟处理工单加载（与手动「全选并接受」相同）
        QTimer::singleShot(0, this, [this, selectedOrders, doc]() {
            try {
                int processedCount = 0;
                for (const QString& orderNumber : selectedOrders) {
                    QTimer::singleShot(processedCount * 500, this, [this, orderNumber, doc]() {
                        try {
                            loadSingleWorkOrder(orderNumber, doc);
                        } catch (const std::exception& e) {
                            LOG_ERROR(QString("加载工单 %1 时发生错误: %2")
                                          .arg(orderNumber).arg(e.what()));
                            addMessage(QString("工单 %1 加载失败: %2")
                                           .arg(orderNumber).arg(e.what()), Qt::red);
                        }
                    });
                    processedCount++;
                }

                QTimer::singleShot(processedCount * 500 + 100, this, [this]() {
                    checkArchivePollerStatus();
                    updateTable();
                    addMessage("所有工单加载完成", Qt::darkGreen);
                });

            } catch (const std::exception& e) {
                LOG_ERROR(QString("加载工单时发生错误: %1").arg(e.what()));
                addMessage(QString("加载工单失败: %1").arg(e.what()), Qt::red);
            }
        });
    }

    // 无论是否加载，都删除保存文件
    file.remove();
    LOG_INFO("已删除工单保存文件");
}
// 新增loadPreviousWorkOrders辅助函数，处理单个工单的加载
void MainWindow::loadSingleWorkOrder(const QString& orderNumber, const QJsonDocument& doc)
{
    for (const QJsonValue& value : doc.array()) {
        QJsonObject obj = value.toObject();
        if (obj["orderNumber"].toString() == orderNumber) {
            int totalCount = obj["totalCount"].toInt();
            workOrders[orderNumber] = new WorkOrder(orderNumber, totalCount);
            workOrders[orderNumber]->completedCount = obj["completedCount"].toInt();
            workOrders[orderNumber]->duplicateCount = obj["duplicateCount"].toInt();
            workOrders[orderNumber]->isCountingStopped = obj["isCountingStopped"].toBool();

            // 检查并创建工单文件夹
            checkAndCreateOrderFolder(orderNumber);
            checkAndCreateUploadStatusFile(orderNumber);

            QString orderPath = archivePath + "/" + orderNumber;
            QTimer::singleShot(0, this, [this, orderNumber, orderPath]() {
                try {
                    processExistingFiles(orderNumber, orderPath);
                } catch (const std::exception &e) {
                    LOG_ERROR(QString("处理工单 %1 现有文件时发生错误: %2")
                                  .arg(orderNumber)
                                  .arg(e.what()));
                }
            });
            addMessage(QString("已加载工单（归档轮询）: %1").arg(orderNumber), Qt::darkGreen);

            LOG_INFO(QString("已加载工单：%1，总数量：%2").arg(orderNumber).arg(totalCount));
            break;
        }
    }
}

// 新增loadPreviousWorkOrders辅助函数，处理现有文件
void MainWindow::processExistingFiles(const QString& orderNumber, const QString& orderPath)
{
    QDir orderDir(orderPath);
    QStringList logFiles = orderDir.entryList(QStringList() << "*.log", QDir::Files);
    int mainCount = logFiles.count();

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

    if (workOrders.contains(orderNumber)) {
        workOrders[orderNumber]->completedCount = mainCount + overlogCount + completedCount;

        // 更新上传状态
        QJsonObject status = readUploadStatus(orderNumber);
        QJsonObject logs = status["logs"].toObject();

        // 记录现有文件到上传状态（用于手动上传功能）
        for (const QString& logFile : logFiles) {
            QString ssdCode = QFileInfo(logFile).baseName();
            if (!logs.contains(ssdCode)) {
                logs[ssdCode] = false;
            }
        }
        status["logs"] = logs;
        saveUploadStatus(orderNumber, status);

        // 计算已上传数量（从completed文件夹统计）
        updateUploadedCountFromCompleted(orderNumber);

        // 保存更新后的状态
        status["logs"] = logs;
        saveUploadStatus(orderNumber, status);

        LOG_INFO(QString("工单 %1 初始完成数量: %2, 已上传数量: %3")
                     .arg(orderNumber)
                     .arg(workOrders[orderNumber]->completedCount)
                     .arg(workOrders[orderNumber]->uploadedCount));
        
        // 初始化自动上传管理器中的工单状态
        if (autoUploadManager) {
            autoUploadManager->setWorkOrderTotalCount(orderNumber, workOrders[orderNumber]->totalCount);
            autoUploadManager->setWorkOrderUploadedCount(orderNumber, workOrders[orderNumber]->uploadedCount);
            autoUploadManager->updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
        }
        
        // 检查是否应该触发自动上传
        if (autoUploadManager && autoUploadEnabled) {
            LOG_INFO(QString("检查工单 %1 是否需要自动上传").arg(orderNumber));
            autoUploadManager->checkAndUploadOrder(orderNumber);
        }
    }
}

void MainWindow::checkAndCreateOrderFolder(const QString& orderNumber)
{
    // 检查并创建工单文件夹
    QString orderPath = archivePath + "/" + orderNumber;
    QDir dir(orderPath);
    if (!dir.exists()) {
        if (!dir.mkpath(".")) {
            LOG_ERROR(QString("无法创建工单文件夹：%1").arg(orderPath));
            throw std::runtime_error(QString("无法创建工单文件夹：%1").arg(orderPath).toStdString());
        }
    }
}

void MainWindow::initLogger()
{
    QString logPath = QDir::currentPath() + "/logs";
    QDir().mkpath(logPath);

    QString logFile = logPath + "/control_" +
                      QDateTime::currentDateTime().toString("yyyy-MM-dd") + ".log";

    Logger::getInstance().setLogFile(logFile);
}

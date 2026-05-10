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

void MainWindow::checkAndCreateUploadStatusFile(const QString& orderNumber)
{
    QString statusFilePath = archivePath + "/" + orderNumber + "/upload_status.json";
    QFile file(statusFilePath);

    if (!file.exists()) {
        QJsonObject status;
        status["orderNumber"] = orderNumber;
        status["logs"] = QJsonObject();

        saveUploadStatus(orderNumber, status);
        LOG_INFO(QString("已创建工单 %1 的上传状态文件").arg(orderNumber));
    }
}

QJsonObject MainWindow::readUploadStatus(const QString& orderNumber)
{
    QString statusFilePath = archivePath + "/" + orderNumber + "/upload_status.json";
    QFile file(statusFilePath);

    if (file.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        file.close();
        return doc.object();
    }

    return QJsonObject();
}

void MainWindow::saveUploadStatus(const QString& orderNumber, const QJsonObject& status)
{
    QString statusFilePath = archivePath + "/" + orderNumber + "/upload_status.json";
    QFile file(statusFilePath);

    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(status).toJson());
        file.close();
    }
}

void MainWindow::handleNewLogFile(const QString& orderNumber, const QString& logFile)
{
    // 检查是否是overlog文件夹中的文件
    if (logFile.contains("/overlog/")) {
        return;
    }

    QJsonObject status = readUploadStatus(orderNumber);
    QJsonObject logs = status["logs"].toObject();

    QString ssdCode = QFileInfo(logFile).baseName();

    if (!logs.contains(ssdCode) || !logs[ssdCode].toBool()) {
        // 文件未上传，记录到状态文件中（用于手动上传功能）
        logs[ssdCode] = false;
        status["logs"] = logs;
        saveUploadStatus(orderNumber, status);
    }
}


void MainWindow::updateUploadedCount(const QString& orderNumber)
{
    QJsonObject status = readUploadStatus(orderNumber);
    QJsonObject logs = status["logs"].toObject();
    int uploadedCount = 0;

    for (auto it = logs.begin(); it != logs.end(); ++it) {
        if (it.value().toBool()) {
            uploadedCount++;
        }
    }

    if (workOrders.contains(orderNumber)) {
        workOrders[orderNumber]->uploadedCount = uploadedCount;
        updateTable();
    }
}

void MainWindow::updateUploadedCountFromCompleted(const QString& orderNumber)
{
    try {
        QString orderPath = archivePath + "/" + orderNumber;
        QString completedPath = orderPath + "/completed";
        QDir completedDir(completedPath);
        
        int uploadedCount = 0;
        if (completedDir.exists()) {
            QStringList completedFiles = completedDir.entryList(QStringList() << "*.log", QDir::Files);
            uploadedCount = completedFiles.count();
        }
        
        if (workOrders.contains(orderNumber)) {
            workOrders[orderNumber]->uploadedCount = uploadedCount;
            LOG_INFO(QString("工单 %1 已上传数量更新为: %2").arg(orderNumber).arg(uploadedCount));
        }
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新已上传数量时发生错误: %1").arg(e.what()));
    }
}
void MainWindow::setupAutoUploadManager()
{
    autoUploadManager = new AutoUploadManager(this);
    
    // 设置配置参数
    autoUploadManager->setBatchSize(autoUploadBatchSize);
    autoUploadManager->setMaxRetryCount(autoUploadMaxRetryCount);
    autoUploadManager->setRetryDelay(autoUploadRetryDelay);
    autoUploadManager->setUploadTimeout(autoUploadTimeout);
    autoUploadManager->setEnableAutoUpload(autoUploadEnabled);
    autoUploadManager->setCompletedFolderName(autoUploadCompletedFolderName);
    autoUploadManager->setBatchInterval(autoUploadBatchInterval);
    autoUploadManager->setTimerInterval(autoUploadTimerInterval);
    autoUploadManager->setArchivePath(archivePath);
    
    // 连接信号
    connect(autoUploadManager, &AutoUploadManager::uploadBatchSuccess,
            this, &MainWindow::handleAutoUploadBatchSuccess);
    connect(autoUploadManager, &AutoUploadManager::uploadBatchFailed,
            this, &MainWindow::handleAutoUploadBatchFailed);
    connect(autoUploadManager, &AutoUploadManager::uploadAlert,
            this, &MainWindow::handleAutoUploadAlert);
    
    // 启动定时遍历上传
    if (autoUploadEnabled) {
        autoUploadManager->startTimerUpload();
    }
    
    LOG_INFO("自动上传管理器设置完成");
}

void MainWindow::handleAutoUploadBatchSuccess(const QString& orderNumber, int uploadedCount)
{
    try {
        LOG_INFO(QString("工单 %1 自动批量上传成功，上传文件数量: %2").arg(orderNumber).arg(uploadedCount));
        
        // 更新工单的已上传数量（从completed文件夹统计）
        if (workOrders.contains(orderNumber)) {
            updateUploadedCountFromCompleted(orderNumber);
            
            // 更新自动上传管理器中的工单状态
            autoUploadManager->setWorkOrderUploadedCount(orderNumber, workOrders[orderNumber]->uploadedCount);
            
            // 检查工单是否已完成
            if (autoUploadManager->isWorkOrderCompleted(orderNumber)) {
                autoUploadManager->updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Completed);
                addMessage(QString("工单 %1 已全部上传完成！").arg(orderNumber), Qt::darkGreen);
            }
            
            updateTable();
            
            // 只在消息窗口显示提示，不弹窗
            addMessage(QString("工单 %1 自动上传成功，本次上传 %2 个文件")
                           .arg(orderNumber).arg(uploadedCount), Qt::darkGreen);
        }
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理自动上传成功事件时发生错误: %1").arg(e.what()));
    }
}

void MainWindow::handleAutoUploadBatchFailed(const QString& orderNumber, const QString& error)
{
    try {
        LOG_ERROR(QString("工单 %1 自动批量上传失败: %2").arg(orderNumber).arg(error));
        
        addMessage(QString("工单 %1 自动上传失败: %2")
                       .arg(orderNumber).arg(error), Qt::red);
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理自动上传失败事件时发生错误: %1").arg(e.what()));
    }
}

void MainWindow::handleAutoUploadAlert(const QString& message)
{
    try {
        if (message == "定时遍历上传触发") {
            // 定时遍历上传触发，遍历所有工单
            LOG_INFO("开始定时遍历所有工单进行上传");
            
            int processedCount = 0;
            int skippedCount = 0;
            for (auto it = workOrders.begin(); it != workOrders.end(); ++it) {
                QString orderNumber = it.key();
                WorkOrder* order = it.value();
                
                // 跳过已停止计数的工单
                if (order->isCountingStopped) {
                    skippedCount++;
                    continue;
                }
                
                // 跳过已完成的工单
                if (autoUploadManager->isWorkOrderCompleted(orderNumber)) {
                    skippedCount++;
                    continue;
                }
                
                // 处理工单
                autoUploadManager->checkAndUploadOrderForTimer(orderNumber);
                processedCount++;
            }
            
            LOG_INFO(QString("定时遍历完成，处理了 %1 个工单，跳过了 %2 个工单").arg(processedCount).arg(skippedCount));
            addMessage(QString("定时遍历上传完成，处理了 %1 个工单，跳过了 %2 个工单").arg(processedCount).arg(skippedCount), Qt::darkGreen);
            
            // 定时遍历结束后，检查是否需要自动清理
            if (autoCleanupMode > 0 && workOrders.size() > autoCleanupThreshold) {
                LOG_INFO("定时遍历完成，开始检查自动清理条件");
                performAutoCleanup();
            }

            saveWorkOrders();

        } else {
            // 其他报警消息
            LOG_WARNING(QString("自动上传报警: %1").arg(message));
            
            // 显示报警消息
            addMessage(QString("自动上传报警: %1").arg(message), Qt::red);
            
            // 可以在这里添加更明显的报警机制，比如弹窗或声音提示
            QMessageBox::warning(this, "自动上传报警", message);
        }
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理自动上传报警时发生错误: %1").arg(e.what()));
    }
}

void MainWindow::updateUploadStatus(const QString& orderNumber, const QString& ssdCode, bool success)
{
    try {
        // 更新上传状态文件
        QJsonObject status = readUploadStatus(orderNumber);
        QJsonObject logs = status["logs"].toObject();

        if (logs.contains(ssdCode)) {
            logs[ssdCode] = success;
            status["logs"] = logs;
            saveUploadStatus(orderNumber, status);

            // 更新工单的已上传计数
            if (workOrders.contains(orderNumber)) {
                int uploadedCount = 0;
                for (auto it = logs.begin(); it != logs.end(); ++it) {
                    if (it.value().toBool()) {
                        uploadedCount++;
                    }
                }
                workOrders[orderNumber]->uploadedCount = uploadedCount;
                updateTable();

                LOG_INFO(QString("工单 %1 的文件 %2 上传状态更新为: %3")
                             .arg(orderNumber)
                             .arg(ssdCode)
                             .arg(success ? "成功" : "失败"));
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新上传状态时发生错误: %1").arg(e.what()));
    }
}

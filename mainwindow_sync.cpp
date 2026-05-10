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

// 定时同步功能实现
void MainWindow::syncAllWorkOrderCounts()
{
    try {
        LOG_INFO("开始定期同步所有工单计数");

        bool hasChanges = false;
        for (auto it = workOrders.begin(); it != workOrders.end(); ++it) {
            QString orderNumber = it.key();
            WorkOrder* order = it.value();

            // 获取实际文件数量
            int actualCompletedCount = countAllLogFilesInOrderFolder(orderNumber, true);
            
            // 获取实际已上传数量（从completed文件夹统计）
            int actualUploadedCount = countCompletedLogFiles(orderNumber);

            bool orderHasChanges = false;

            // 检查完成数量是否有变化
            if (actualCompletedCount != order->completedCount) {
                LOG_INFO(QString("检测到工单完成数量变化 - 工单: %1, 旧计数: %2, 新计数: %3")
                             .arg(orderNumber)
                             .arg(order->completedCount)
                             .arg(actualCompletedCount));

                order->completedCount = actualCompletedCount;
                orderHasChanges = true;

                // 检查是否溢出（新计数超过总数）
                if (actualCompletedCount > order->totalCount) {
                    LOG_WARNING(QString("检测到工单溢出 - 工单: %1, 当前: %2, 总数: %3")
                                    .arg(orderNumber)
                                    .arg(actualCompletedCount)
                                    .arg(order->totalCount));

                    // 触发溢出报警
                    showOverflowAlert(orderNumber);
                }
            }

            // 检查已上传数量是否有变化
            if (actualUploadedCount != order->uploadedCount) {
                LOG_INFO(QString("检测到工单已上传数量变化 - 工单: %1, 旧计数: %2, 新计数: %3")
                             .arg(orderNumber)
                             .arg(order->uploadedCount)
                             .arg(actualUploadedCount));

                order->uploadedCount = actualUploadedCount;
                orderHasChanges = true;
                
                // 更新自动上传管理器中的已上传数量
                if (autoUploadManager) {
                    autoUploadManager->setWorkOrderUploadedCount(orderNumber, actualUploadedCount);
                }
            }

            if (orderHasChanges) {
                hasChanges = true;
            }
        }

        // 如果有变化，更新表格显示
        if (hasChanges) {
            updateTable();
            LOG_INFO("定期同步完成，已更新表格显示");
        } else {
            LOG_INFO("定期同步完成，无变化");
        }

        saveWorkOrders();

    } catch (const std::exception& e) {
        LOG_ERROR(QString("定期同步工单计数时发生异常: %1").arg(e.what()));
    }
}

int MainWindow::countAllLogFilesInOrderFolder(const QString& orderNumber, bool includeOverlog) const
{
    try {
        // 手动构造网络路径，避免QDir::filePath()的问题
        QString orderPath;

        // 判断是否为网络路径（以\\开头或以\\开头的UNC路径）
        if (archivePath.startsWith("\\\\") || archivePath.startsWith("\\")) {
            // 网络路径：手动构造
            if (archivePath.startsWith("\\")) {
                // 单个反斜杠开头的网络路径
                orderPath = archivePath + "\\" + orderNumber;
            } else if (archivePath.startsWith("\\\\")) {
                // 双反斜杠开头的网络路径
                orderPath = archivePath + "\\" + orderNumber;
            } else {
                // 正斜杠开头的网络路径
                orderPath = archivePath + "/" + orderNumber;
            }
        } else {
            // 本地路径：使用QDir::filePath()
            QDir archiveDir(archivePath);
            orderPath = archiveDir.filePath(orderNumber);
        }

        QDir orderDir(orderPath);
        if (!orderDir.exists()) {
            LOG_WARNING(QString("工单文件夹不存在: %1").arg(orderPath));
            return 0;
        }

        int totalCount = 0;
        QStringList filters;
        filters << "*.log";

        // 1. 统计工单文件夹根目录下的log文件
        int mainCount = orderDir.entryList(filters, QDir::Files | QDir::NoDotAndDotDot).count();
        totalCount += mainCount;
        LOG_INFO(QString("工单 %1 根目录log文件数: %2").arg(orderNumber).arg(mainCount));

        // 2. 统计completed文件夹下的log文件
        QString completedPath;
        if (archivePath.startsWith("\\\\") || archivePath.startsWith("\\")) {
            if (archivePath.startsWith("\\")) {
                completedPath = orderPath + "\\completed";
            } else if (archivePath.startsWith("\\\\")) {
                completedPath = orderPath + "\\completed";
            } else {
                completedPath = orderPath + "/completed";
            }
        } else {
            completedPath = QDir(orderPath).filePath("completed");
        }

        QDir completedDir(completedPath);
        int completedCount = 0;
        if (completedDir.exists()) {
            completedCount = completedDir.entryList(filters, QDir::Files | QDir::NoDotAndDotDot).count();
            totalCount += completedCount;
            LOG_INFO(QString("工单 %1 completed文件夹log文件数: %2").arg(orderNumber).arg(completedCount));
        }

        // 3. 统计overlog文件夹下的log文件（根据参数决定）
        int overlogCount = 0;
        if (includeOverlog) {
            QString overlogPath;
            if (archivePath.startsWith("\\\\") || archivePath.startsWith("\\")) {
                if (archivePath.startsWith("\\")) {
                    overlogPath = orderPath + "\\overlog";
                } else if (archivePath.startsWith("\\\\")) {
                    overlogPath = orderPath + "\\overlog";
                } else {
                    overlogPath = orderPath + "/overlog";
                }
            } else {
                overlogPath = QDir(orderPath).filePath("overlog");
            }

            QDir overlogDir(overlogPath);
            if (overlogDir.exists()) {
                overlogCount = overlogDir.entryList(filters, QDir::Files | QDir::NoDotAndDotDot).count();
                totalCount += overlogCount;
                LOG_INFO(QString("工单 %1 overlog文件夹log文件数: %2").arg(orderNumber).arg(overlogCount));
            }
        }

        if (includeOverlog) {
            LOG_INFO(QString("工单 %1 总log文件数: %2 (根目录:%3 + completed:%4 + overlog:%5)")
                         .arg(orderNumber)
                         .arg(totalCount)
                         .arg(mainCount)
                         .arg(completedCount)
                         .arg(overlogCount));
        } else {
            LOG_INFO(QString("工单 %1 有效log文件数: %2 (根目录:%3 + completed:%4)")
                         .arg(orderNumber)
                         .arg(totalCount)
                         .arg(mainCount)
                         .arg(completedCount));
        }

        return totalCount;

    } catch (const std::exception& e) {
        LOG_ERROR(QString("统计工单所有log文件时发生异常: %1").arg(e.what()));
        return 0;
    }
}

int MainWindow::countCompletedLogFiles(const QString& orderNumber) const
{
    try {
        // 手动构造网络路径，避免QDir::filePath()的问题
        QString orderPath;
        
        // 判断是否为网络路径（以\\开头或以\\开头的UNC路径）
        if (archivePath.startsWith("\\\\") || archivePath.startsWith("\\")) {
            // 网络路径：手动构造
            if (archivePath.startsWith("\\")) {
                // 单个反斜杠开头的网络路径
                orderPath = archivePath + "\\" + orderNumber;
            } else if (archivePath.startsWith("\\\\")) {
                // 双反斜杠开头的网络路径
                orderPath = archivePath + "\\" + orderNumber;
            } else {
                // 正斜杠开头的网络路径
                orderPath = archivePath + "/" + orderNumber;
            }
        } else {
            // 本地路径：使用QDir::filePath()
            QDir archiveDir(archivePath);
            orderPath = archiveDir.filePath(orderNumber);
        }

        // 构造completed文件夹路径
        QString completedPath;
        if (archivePath.startsWith("\\\\") || archivePath.startsWith("\\")) {
            if (archivePath.startsWith("\\")) {
                completedPath = orderPath + "\\completed";
            } else if (archivePath.startsWith("\\\\")) {
                completedPath = orderPath + "\\completed";
            } else {
                completedPath = orderPath + "/completed";
            }
        } else {
            completedPath = QDir(orderPath).filePath("completed");
        }

        QDir completedDir(completedPath);
        if (!completedDir.exists()) {
            LOG_DEBUG(QString("工单 %1 completed文件夹不存在").arg(orderNumber));
            return 0;
        }

        QStringList filters;
        filters << "*.log";
        int completedCount = completedDir.entryList(filters, QDir::Files | QDir::NoDotAndDotDot).count();
        
        LOG_DEBUG(QString("工单 %1 completed文件夹log文件数: %2").arg(orderNumber).arg(completedCount));
        return completedCount;

    } catch (const std::exception& e) {
        LOG_ERROR(QString("统计工单completed文件夹log文件时发生异常: %1").arg(e.what()));
        return 0;
    }
}

void MainWindow::updateAllCountsForOrder(const QString& orderNumber)
{
    try {
        if (!workOrders.contains(orderNumber)) {
            return;
        }

        // 获取实际文件数量
        int actualCompletedCount = countAllLogFilesInOrderFolder(orderNumber, true);
        int actualUploadedCount = countCompletedLogFiles(orderNumber);
        
        WorkOrder* order = workOrders[orderNumber];
        int oldCompletedCount = order->completedCount;
        int oldUploadedCount = order->uploadedCount;
        
        // 更新完成数量
        order->completedCount = actualCompletedCount;
        
        // 更新已上传数量
        order->uploadedCount = actualUploadedCount;
        
        // 更新自动上传管理器中的状态
        if (autoUploadManager) {
            autoUploadManager->setWorkOrderUploadedCount(orderNumber, actualUploadedCount);
        }
        
        // 记录变化日志
        if (oldCompletedCount != actualCompletedCount || oldUploadedCount != actualUploadedCount) {
            LOG_INFO(QString("工单 %1 计数已更新 - 完成数量: %2 -> %3, 已上传数量: %4 -> %5")
                         .arg(orderNumber)
                         .arg(oldCompletedCount)
                         .arg(actualCompletedCount)
                         .arg(oldUploadedCount)
                         .arg(actualUploadedCount));
        }
        
        // 检查是否溢出
        if (actualCompletedCount > order->totalCount) {
            LOG_WARNING(QString("检测到工单溢出 - 工单: %1, 当前: %2, 总数: %3")
                            .arg(orderNumber)
                            .arg(actualCompletedCount)
                            .arg(order->totalCount));
            showOverflowAlert(orderNumber);
        }
        
        // 更新表格显示
        updateTable();
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新工单所有计数时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::updateWorkOrderCount(const QString& orderNumber)
{
    try {
        if (!workOrders.contains(orderNumber)) {
            return;
        }

        // 始终基于工单文件夹的实际状态更新计数
        int actualCount = countAllLogFilesInOrderFolder(orderNumber, true);
        int oldCount = workOrders[orderNumber]->completedCount;
        workOrders[orderNumber]->completedCount = actualCount;

        LOG_INFO(QString("更新工单计数 - 工单: %1, 旧计数: %2, 新计数: %3").arg(orderNumber).arg(oldCount).arg(actualCount));

        // 检查是否溢出（新计数超过总数）
        if (actualCount > workOrders[orderNumber]->totalCount) {
            LOG_WARNING(QString("检测到工单溢出 - 工单: %1, 当前: %2, 总数: %3")
                            .arg(orderNumber)
                            .arg(actualCount)
                            .arg(workOrders[orderNumber]->totalCount));

            // 触发溢出报警
            showOverflowAlert(orderNumber);
        }

        updateTable();
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新工单计数时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::showOverflowAlert(const QString& orderNumber)
{
    try {
        if (!workOrders.contains(orderNumber)) {
            return;
        }

        WorkOrder* order = workOrders[orderNumber];
        QString message = QString("工单 %1 已完成数量 (%2) 超过总数 (%3)，请检查工单状态！")
                              .arg(orderNumber)
                              .arg(order->completedCount)
                              .arg(order->totalCount);

        LOG_WARNING(message);
        
        // 显示警告消息
        addMessage(message, QColor(255, 0, 0)); // 红色警告消息
        
        // 可选：显示弹窗警告
        QMessageBox::warning(this, "工单溢出警告", message);
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("显示溢出警告时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::performAutoCleanup()
{
    try {
        LOG_INFO(QString("开始自动清理检查 - 当前工单数: %1, 阈值: %2")
                     .arg(workOrders.size())
                     .arg(autoCleanupThreshold));

        // 清理前主动检查一次每日工单表，避免使用过期缓存做优先级判断。
        reloadWorkOrderTableIfChanged(false);
        
        if (autoCleanupMode == 0) {
            LOG_DEBUG("自动清理功能未启用");
            return;
        }
        
        if (workOrders.size() <= autoCleanupThreshold) {
            LOG_DEBUG(QString("工单数量未超过阈值，无需清理 - 当前: %1, 阈值: %2")
                         .arg(workOrders.size())
                         .arg(autoCleanupThreshold));
            return;
        }
        
        LOG_INFO(QString("工单数量超过阈值，开始清理已完成的工单 - 当前: %1, 阈值: %2")
                     .arg(workOrders.size())
                     .arg(autoCleanupThreshold));
        
        cleanupCompletedWorkOrders();
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("执行自动清理时发生异常: %1").arg(e.what()));
    }
}

void MainWindow::cleanupCompletedWorkOrders()
{
    try {
        QStringList completedOrders;
        
        // 查找可清理工单：必须 已完成==已上传；模式1 另需 已上传==总数；模式>1 另需 已完成>总数-模式
        for (auto it = workOrders.begin(); it != workOrders.end(); ++it) {
            QString orderNumber = it.key();
            WorkOrder* order = it.value();

            if (dailyTablePriority == 1 && m_dailyTableOrders.contains(orderNumber)) {
                LOG_DEBUG(QString("工单 %1 在每日表中且 DailyTablePriority=1，跳过自动清理")
                             .arg(orderNumber));
                continue;
            }

            if (order->completedCount != order->uploadedCount) {
                LOG_DEBUG(QString("工单 %1 已完成与已上传不一致，跳过清理 (已完成: %2, 已上传: %3, 总数: %4)")
                             .arg(orderNumber)
                             .arg(order->completedCount)
                             .arg(order->uploadedCount)
                             .arg(order->totalCount));
                continue;
            }

            if (order->totalCount <= 0) {
                continue;
            }

            const bool strictFull = (autoCleanupMode == 1 && order->uploadedCount == order->totalCount);
            const bool relaxedNear = (autoCleanupMode > 1
                                      && order->completedCount > order->totalCount - autoCleanupMode);

            if (strictFull || relaxedNear) {
                completedOrders.append(orderNumber);
                LOG_DEBUG(QString("发现可自动清理工单: %1 (已完成: %2, 已上传: %3, 总数: %4, 模式: %5)")
                             .arg(orderNumber)
                             .arg(order->completedCount)
                             .arg(order->uploadedCount)
                             .arg(order->totalCount)
                             .arg(autoCleanupMode));
            } else {
                LOG_DEBUG(QString("工单 %1 不满足当前自动清理条件 (已完成: %2, 已上传: %3, 总数: %4, 模式: %5)")
                             .arg(orderNumber)
                             .arg(order->completedCount)
                             .arg(order->uploadedCount)
                             .arg(order->totalCount)
                             .arg(autoCleanupMode));
            }
        }
        
        if (completedOrders.isEmpty()) {
            LOG_INFO("没有符合当前策略的工单需要清理");
            addMessage("自动清理检查：没有符合当前策略的工单需要清理", Qt::blue);
            return;
        }
        
        LOG_INFO(QString("发现 %1 个符合清理条件的工单").arg(completedOrders.size()));
        
        // 执行清理
        int cleanedCount = 0;
        for (const QString& orderNumber : completedOrders) {
            if (workOrders.contains(orderNumber)) {
                try {
                    // 从自动上传管理器中移除状态（如果存在）
                    if (autoUploadManager) {
                        // 注意：这里不清除上传管理器中的状态，因为可能影响其他功能
                        // 只是确保该工单不会被自动上传管理器处理
                        LOG_DEBUG(QString("工单 %1 已完成，自动上传管理器将跳过处理").arg(orderNumber));
                    }
                    
                    // 从内存中删除工单对象
                    delete workOrders[orderNumber];
                    workOrders.remove(orderNumber);
                    cleanedCount++;

                    // 与手动删除一致：加入忽略名单，防止 WebSocket 再次自动添加
                    deletedWorkOrders.insert(orderNumber);
                    m_pendingWorkOrders.remove(orderNumber);
                    LOG_INFO(QString("已清理完成工单并加入忽略名单: %1").arg(orderNumber));
                    
                } catch (const std::exception& e) {
                    LOG_ERROR(QString("清理工单 %1 时发生异常: %2").arg(orderNumber).arg(e.what()));
                }
            }
        }
        
        // 更新界面
        updateTable();
        
        // 显示清理结果
        QString message = QString("自动清理完成：清理了 %1 个工单，当前工单数: %2")
                             .arg(cleanedCount)
                             .arg(workOrders.size());
        addMessage(message, Qt::green);
        LOG_INFO(message);
        
        // 记录清理统计
        LOG_INFO(QString("自动清理统计 - 清理前工单数: %1, 清理后工单数: %2, 清理数量: %3")
                     .arg(workOrders.size() + cleanedCount)
                     .arg(workOrders.size())
                     .arg(cleanedCount));
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("清理已完成工单时发生异常: %1").arg(e.what()));
        addMessage(QString("自动清理时发生错误: %1").arg(e.what()), Qt::red);
    }
}


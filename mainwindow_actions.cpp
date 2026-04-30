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

void MainWindow::onAddWorkOrder()
{
    try {
        // 获取工单号
        bool ok;
        QString orderNumber = QInputDialog::getText(this, "添加工单",
                                                    "请输入工单号:", QLineEdit::Normal,
                                                    "", &ok);
        if (!ok || orderNumber.isEmpty()) {
            return;
        }

        // 检查工单号是否已存在
        if (workOrders.contains(orderNumber)) {
            QMessageBox::warning(this, "错误", "该工单号已存在！");
            return;
        }
        if (deletedWorkOrders.contains(orderNumber)) {
            deletedWorkOrders.remove(orderNumber);
            LOG_INFO(QString("工单 %1 已从删除列表中移除").arg(orderNumber));
        }

        // 尝试从配置文件获取总量
        int totalCount = getWorkorderTotalCount(orderNumber);

        // 如果配置文件中没有找到或配置有误
        if (totalCount < 0) {
            QMessageBox::StandardButton reply = QMessageBox::warning(
                this,
                "配置文件提示",
                QString("工单 %1 在配置文件中未找到或配置信息有误。\n\n"
                        "是否手动输入工单总数？").arg(orderNumber),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No
                );

            if (reply == QMessageBox::No) {
                LOG_WARNING(QString("用户取消添加未配置的工单: %1").arg(orderNumber));
                return;
            }

            totalCount = QInputDialog::getInt(this, "添加工单",
                                              "请输入总数量:", 0, 0, 1000000, 1, &ok);
            if (!ok) {
                LOG_INFO(QString("用户取消输入工单总数: %1").arg(orderNumber));
                return;
            }

            // 将新输入的总量写入配置文件
            if (!updateWorkorderConfig(orderNumber, totalCount)) {
                QMessageBox::StandardButton writeReply = QMessageBox::warning(
                    this,
                    "警告",
                    "无法写入工单配置文件（可能是文件被锁定或无写入权限）。\n"
                    "是否仍要继续添加工单？",
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No
                    );

                if (writeReply == QMessageBox::No) {
                    LOG_WARNING(QString("用户取消添加工单 %1 (配置文件写入失败)").arg(orderNumber));
                    return;
                }
            }
        }

        try {
            checkAndCreateOrderFolder(orderNumber);
            checkAndCreateUploadStatusFile(orderNumber);

            LOG_INFO(QString("手动添加工单，与 WebSocket 路径统一走 processWorkOrderFiles: %1").arg(orderNumber));
            addMessage(QString("正在初始化工单 %1…").arg(orderNumber), Qt::darkBlue);

            QTimer::singleShot(0, this, [this, orderNumber, totalCount]() {
                try {
                    const QString orderPath = archivePath + "/" + orderNumber;
                    processWorkOrderFiles(orderNumber, orderPath, totalCount);
                } catch (const std::exception& e) {
                    if (workOrders.contains(orderNumber)) {
                        delete workOrders[orderNumber];
                        workOrders.remove(orderNumber);
                    }
                    LOG_ERROR(QString("初始化工单时发生错误: %1").arg(e.what()));
                    addMessage(QString("工单 %1 初始化失败: %2")
                                   .arg(orderNumber)
                                   .arg(e.what()), Qt::red);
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

    } catch (const std::exception& e) {
        LOG_ERROR(QString("添加工单时发生异常：%1").arg(e.what()));
        QMessageBox::critical(this, "错误",
                              QString("添加工单时发生异常：%1").arg(e.what()));
    }
}

void MainWindow::onUpdateTotal()
{
    try {
        QPushButton* button = qobject_cast<QPushButton*>(sender());
        if (!button) return;

        int row = button->property("row").toInt();
        QString orderNumber = tableWidget->item(row, 0)->text();

        if (workOrders.contains(orderNumber)) {
            // 读取NUM.txt文件
            int newTotal = readNumTxtFile(orderNumber);
            
            if (newTotal > 0) {
                int oldTotal = workOrders[orderNumber]->totalCount;
                workOrders[orderNumber]->totalCount = newTotal;
                
                // 更新界面显示
                updateTable();
                
                // 在消息栏显示更新结果
                addMessage(QString("工单 %1 总数已更新：%2 -> %3").arg(orderNumber).arg(oldTotal).arg(newTotal), Qt::blue);
                LOG_INFO(QString("工单 %1 总数已更新：%2 -> %3").arg(orderNumber).arg(oldTotal).arg(newTotal));
                
                // 检查是否需要移动overlog文件
                checkAndMoveOverlogFiles(orderNumber, newTotal);
                
                // 移动文件后，重新统计并更新所有计数
                updateAllCountsForOrder(orderNumber);

                // 同步自动上传管理器中的状态，避免仍使用旧总数或旧完成状态。
                if (autoUploadManager) {
                    autoUploadManager->setWorkOrderTotalCount(orderNumber, newTotal);
                    autoUploadManager->setWorkOrderUploadedCount(orderNumber, workOrders[orderNumber]->uploadedCount);
                    if (autoUploadEnabled) {
                        autoUploadManager->checkAndUploadOrder(orderNumber);
                        autoUploadManager->checkAndUploadOrderForTimer(orderNumber);
                    }
                }
            } else {
                addMessage(QString("工单 %1 无法读取NUM.txt文件或文件内容无效").arg(orderNumber), Qt::red);
                LOG_WARNING(QString("工单 %1 无法读取NUM.txt文件或文件内容无效").arg(orderNumber));
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新总量时发生异常：%1").arg(e.what()));
        addMessage(QString("更新总量时发生异常：%1").arg(e.what()), Qt::red);
    }
}

int MainWindow::readNumTxtFile(const QString& orderNumber)
{
    try {
        // 优先使用新的工单配置方式（读取NUM.txt文件）
        if (!workordersRootPath.isEmpty()) {
            QString orderDirPath = workordersRootPath + "/" + orderNumber;
            QString numFilePath = orderDirPath + "/NUM.txt";
            
            QFile numFile(numFilePath);
            if (numFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
                QTextStream in(&numFile);
                QString content = in.readLine().trimmed();
                numFile.close();
                
                bool ok;
                int totalCount = content.toInt(&ok);
                if (ok && totalCount > 0) {
                    LOG_INFO(QString("从NUM.txt文件读取工单 %1 总数: %2").arg(orderNumber).arg(totalCount));
                    return totalCount;
                }
            }
        }
        
        // 如果新方式失败，尝试从archivePath读取
        QString orderDirPath = archivePath + "/" + orderNumber;
        QString numFilePath = orderDirPath + "/NUM.txt";
        
        QFile numFile(numFilePath);
        if (numFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&numFile);
            QString content = in.readLine().trimmed();
            numFile.close();
            
            bool ok;
            int totalCount = content.toInt(&ok);
            if (ok && totalCount > 0) {
                LOG_INFO(QString("从archive路径NUM.txt文件读取工单 %1 总数: %2").arg(orderNumber).arg(totalCount));
                return totalCount;
            }
        }
        
        LOG_WARNING(QString("无法读取工单 %1 的NUM.txt文件").arg(orderNumber));
        return -1;
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("读取NUM.txt文件时发生异常: %1").arg(e.what()));
        return -1;
    }
}

void MainWindow::checkAndMoveOverlogFiles(const QString& orderNumber, int totalCount)
{
    try {
        QString orderPath = archivePath + "/" + orderNumber;
        QDir orderDir(orderPath);
        
        // 检查overlog文件夹是否存在
        QString overlogPath = orderPath + "/overlog";
        QDir overlogDir(overlogPath);
        
        if (!overlogDir.exists()) {
            LOG_DEBUG(QString("工单 %1 没有overlog文件夹").arg(orderNumber));
            return;
        }
        
        // 获取overlog文件夹中的log文件数量
        QStringList overlogFiles = overlogDir.entryList(QStringList() << "*.log", QDir::Files);
        if (overlogFiles.isEmpty()) {
            LOG_DEBUG(QString("工单 %1 overlog文件夹中没有log文件").arg(orderNumber));
            return;
        }
        
        // 计算根目录+completed+overlog的log文件总数
        QStringList rootLogFiles = orderDir.entryList(QStringList() << "*.log", QDir::Files);
        
        QString completedPath = orderPath + "/completed";
        QDir completedDir(completedPath);
        QStringList completedLogFiles;
        if (completedDir.exists()) {
            completedLogFiles = completedDir.entryList(QStringList() << "*.log", QDir::Files);
        }
        
        int totalLogCount = rootLogFiles.size() + completedLogFiles.size() + overlogFiles.size();
        
        LOG_INFO(QString("工单 %1 文件统计 - 根目录: %2, completed: %3, overlog: %4, 总计: %5, NUM.txt总数: %6")
                    .arg(orderNumber)
                    .arg(rootLogFiles.size())
                    .arg(completedLogFiles.size())
                    .arg(overlogFiles.size())
                    .arg(totalLogCount)
                    .arg(totalCount));
        
        // 检查条件：总log数 <= NUM.txt总数 且 overlog文件夹有log文件
        if (totalLogCount <= totalCount && !overlogFiles.isEmpty()) {
            LOG_INFO(QString("工单 %1 满足移动条件，开始移动overlog文件").arg(orderNumber));
            
            int movedCount = 0;
            int failedCount = 0;
            
            for (const QString& logFile : overlogFiles) {
                QString sourcePath = overlogPath + "/" + logFile;
                QString targetPath = orderPath + "/" + logFile;
                
                if (QFile::exists(sourcePath)) {
                    if (QFile::rename(sourcePath, targetPath)) {
                        movedCount++;
                        LOG_DEBUG(QString("移动文件成功: %1 -> %2").arg(sourcePath).arg(targetPath));
                    } else {
                        failedCount++;
                        LOG_WARNING(QString("移动文件失败: %1").arg(sourcePath));
                    }
                }
            }
            
            // 在消息栏显示移动结果
            if (movedCount > 0) {
                QString message = QString("工单 %1 已移动 %2 个overlog文件到根目录").arg(orderNumber).arg(movedCount);
                if (failedCount > 0) {
                    message += QString("，%1 个文件移动失败").arg(failedCount);
                }
                addMessage(message, Qt::green);
                LOG_INFO(message);
            } else if (failedCount > 0) {
                QString message = QString("工单 %1 overlog文件移动失败").arg(orderNumber);
                addMessage(message, Qt::red);
                LOG_WARNING(message);
            }
        } else {
            LOG_DEBUG(QString("工单 %1 不满足移动条件 - 总log数: %2, NUM.txt总数: %3, overlog文件数: %4")
                         .arg(orderNumber)
                         .arg(totalLogCount)
                         .arg(totalCount)
                         .arg(overlogFiles.size()));
        }
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("检查并移动overlog文件时发生异常: %1").arg(e.what()));
        addMessage(QString("检查overlog文件时发生异常: %1").arg(e.what()), Qt::red);
    }
}

void MainWindow::onStopCounting()
{
    try {
        QPushButton* button = qobject_cast<QPushButton*>(sender());
        if (!button) return;

        int row = button->property("row").toInt();
        QString orderNumber = tableWidget->item(row, 0)->text();

        if (!workOrders.contains(orderNumber)) return;

        QString orderPath = archivePath + "/" + orderNumber;
        bool newState = !workOrders[orderNumber]->isCountingStopped;

        if (newState) {
            LOG_INFO(QString("工单 %1 已停止计数（归档轮询将跳过该工单）").arg(orderNumber));
            addMessage(QString("已停止计数: %1").arg(orderNumber), Qt::darkBlue);
        } else {
            addMessage(QString("已继续计数: %1").arg(orderNumber), Qt::darkGreen);
            QTimer::singleShot(100, this, [this, orderPath, orderNumber]() {
                try {
                    QDir orderDir(orderPath);
                    QStringList logFiles = orderDir.entryList(QStringList() << "*.log", QDir::Files);

                    QJsonObject status = readUploadStatus(orderNumber);
                    QJsonObject logs = status["logs"].toObject();

                    int pendingUploads = 0;
                    for (const QString &logFile : logFiles) {
                        QString ssdCode = QFileInfo(logFile).baseName();
                        if (!logs.contains(ssdCode) || !logs[ssdCode].toBool()) {
                            logs[ssdCode] = false;
                            pendingUploads++;
                        }
                    }

                    if (pendingUploads > 0) {
                        status["logs"] = logs;
                        saveUploadStatus(orderNumber, status);

                        addMessage(QString("工单 %1 有 %2 个文件等待手动上传")
                                       .arg(orderNumber)
                                       .arg(pendingUploads),
                                   Qt::darkGreen);
                    }
                } catch (const std::exception &e) {
                    LOG_ERROR(QString("处理未上传文件时发生错误: %1").arg(e.what()));
                }
            });
        }

        // 更新工单状态
        workOrders[orderNumber]->isCountingStopped = newState;
        updateTable();

        LOG_INFO(QString("工单 %1 计数状态: %2")
                     .arg(orderNumber)
                     .arg(newState ? "已停止" : "已继续"));

    } catch (const std::exception& e) {
        LOG_ERROR(QString("切换计数状态时发生异常：%1").arg(e.what()));
        QMessageBox::critical(this, "错误",
                              QString("切换计数状态时发生异常：%1").arg(e.what()));
    }
}

void MainWindow::onDeleteWorkOrder()
{
    try {
        QPushButton* button = qobject_cast<QPushButton*>(sender());
        if (!button) return;

        int row = button->property("row").toInt();
        QString orderNumber = tableWidget->item(row, 0)->text();


        // 构建确认消息
        QString orderPath = archivePath + "/" + orderNumber;
        QDir dir(orderPath);
        int fileCount = 0;
        if (dir.exists()) {
            fileCount = dir.entryList(QStringList() << "*.log", QDir::Files).count();
        }

        QString confirmMessage = QString("确定要删除工单 %1 吗？\n").arg(orderNumber);
        if (fileCount > 0) {
            confirmMessage += QString("该工单文件夹中包含 %1 个文件。\n").arg(fileCount);
            confirmMessage += "请选择删除方式：";

            QMessageBox msgBox(this);
            msgBox.setWindowTitle("确认删除");
            msgBox.setText(confirmMessage);
            msgBox.setIcon(QMessageBox::Question);

            QPushButton* deleteAllButton = msgBox.addButton("删除工单及文件", QMessageBox::DestructiveRole);
            QPushButton* keepFilesButton = msgBox.addButton("仅删除工单", QMessageBox::ActionRole);
            QPushButton* cancelButton = msgBox.addButton("取消", QMessageBox::RejectRole);

            msgBox.exec();

            if (msgBox.clickedButton() == cancelButton) {
                LOG_INFO(QString("取消删除工单: %1").arg(orderNumber));
                return;
            }

            // 如果选择删除所有
            if (msgBox.clickedButton() == deleteAllButton) {
                // 二次确认删除文件
                QMessageBox confirmBox(this);
                confirmBox.setWindowTitle("确认删除文件");
                confirmBox.setText(QString("即将删除工单 %1 下的所有日志文件，是否继续？\n"
                                           "注意：文件夹将被保留，但其中的所有.log文件将被删除。")
                                       .arg(orderNumber));
                confirmBox.setIcon(QMessageBox::Warning);
                confirmBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);

                if (confirmBox.exec() == QMessageBox::Yes) {
                    // 创建进度对话框
                    QProgressDialog progress("正在删除文件...", QString(), 0, fileCount, this);
                    progress.setWindowModality(Qt::WindowModal);
                    progress.setMinimumDuration(0);
                    progress.setCancelButton(nullptr);
                    progress.show();

                    // 获取所有.log文件
                    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
                    int deletedCount = 0;

                    // 删除每个.log文件
                    for (const QString& logFile : logFiles) {
                        QString fullPath = dir.filePath(logFile);
                        if (QFile::remove(fullPath)) {
                            LOG_INFO(QString("已删除文件: %1").arg(fullPath));
                            deletedCount++;
                        } else {
                            LOG_ERROR(QString("删除文件失败: %1").arg(fullPath));
                        }
                        progress.setValue(deletedCount);
                        QApplication::processEvents();
                    }

                    progress.close();

                    if (deletedCount < fileCount) {
                        QMessageBox::warning(this, "警告",
                                             QString("部分文件删除失败，共删除 %1/%2 个文件")
                                                 .arg(deletedCount).arg(fileCount));
                        LOG_WARNING(QString("工单 %1 部分文件删除失败: %2/%3")
                                        .arg(orderNumber).arg(deletedCount).arg(fileCount));
                    }
                } else {
                    LOG_INFO(QString("取消删除工单 %1 的文件").arg(orderNumber));
                    return;
                }
            }
        } else {
            // 如果文件夹为空或不存在，直接询问是否删除工单
            if (QMessageBox::question(this, "确认删除", confirmMessage)
                != QMessageBox::Yes) {
                LOG_INFO(QString("取消删除空工单: %1").arg(orderNumber));
                return;
            }
        }

        // 删除工单对象
        if (workOrders.contains(orderNumber)) {
            WorkOrder* order = workOrders.take(orderNumber);
            delete order;
            LOG_INFO(QString("已删除工单对象: %1").arg(orderNumber));
            // 添加到删除列表
            deletedWorkOrders.insert(orderNumber);
            LOG_INFO(QString("工单 %1 已添加到删除列表").arg(orderNumber));
        }

        // 更新表格显示
        updateTable();

        // 显示删除成功提示
        QMessageBox::information(this, "删除成功",
                                 QString("工单 %1 已成功删除").arg(orderNumber));
        LOG_INFO(QString("工单删除完成: %1").arg(orderNumber));

    } catch (const std::exception& e) {
        LOG_ERROR(QString("删除工单时发生异常: %1").arg(e.what()));
        QMessageBox::critical(this, "错误",
                              QString("删除工单时发生异常：%1").arg(e.what()));
    }
}

void MainWindow::onWorkOrderDirectoryChanged(const QString &orderNumber)
{
    if (!workOrders.contains(orderNumber)) {
        return;
    }

    const QString path = archivePath + "/" + orderNumber;
    QDir dir(path);
    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
    int mainCount = logFiles.count();

    QDir overlogDir(path + "/overlog");
    int overlogCount = 0;
    if (overlogDir.exists()) {
        QStringList overlogFiles = overlogDir.entryList(QStringList() << "*.log", QDir::Files);
        overlogCount = overlogFiles.count();
    }

    QDir completedDir(path + "/completed");
    int completedCount = 0;
    if (completedDir.exists()) {
        QStringList completedFiles = completedDir.entryList(QStringList() << "*.log", QDir::Files);
        completedCount = completedFiles.count();
    }

    int totalCompleted = mainCount + overlogCount + completedCount;

    if (workOrders[orderNumber]->completedCount != totalCompleted) {
        workOrders[orderNumber]->completedCount = totalCompleted;
        LOG_INFO(QString("工单 %1 完成数量更新为: %2").arg(orderNumber).arg(totalCompleted));

        QJsonObject status = readUploadStatus(orderNumber);
        QJsonObject logs = status["logs"].toObject();
        bool hasNewFiles = false;

        for (const QString &logFile : logFiles) {
            QString ssdCode = QFileInfo(logFile).baseName();

            if (!logs.contains(ssdCode)) {
                logs[ssdCode] = false;
                hasNewFiles = true;
                LOG_INFO(QString("发现新log文件: %1").arg(ssdCode));
            }
        }

        if (hasNewFiles) {
            status["logs"] = logs;
            saveUploadStatus(orderNumber, status);
        }

        updateTable();

        if (autoUploadManager && autoUploadEnabled) {
            autoUploadManager->checkAndUploadOrder(orderNumber);
        }
    }
}

int MainWindow::countLogFiles(const QString& orderNumber)
{
    try {
        QString orderPath = archivePath + "/" + orderNumber;
        QDir dir(orderPath);
        return dir.entryList(QStringList() << "*.log", QDir::Files).count();
    } catch (const std::exception& e) {
        LOG_ERROR(QString("统计日志文件时发生异常：%1").arg(e.what()));
        return 0;
    }
}

void MainWindow::onDeleteSpecificLog()
{
    QPushButton* button = qobject_cast<QPushButton*>(sender());
    if (!button) return;

    int row = button->property("row").toInt();
    QString orderNumber = tableWidget->item(row, 0)->text();

    LogDeletionDialog dlg(orderNumber, archivePath, this);
    dlg.exec();

    // 更新表格显示（因为可能有文件被删除）
    updateTable();
}

void MainWindow::onUpload()
{
    try {
        QPushButton* button = qobject_cast<QPushButton*>(sender());
        if (!button) return;

        int row = button->property("row").toInt();
        QString orderNumber = tableWidget->item(row, 0)->text();

        // 初始化网络管理器(如果未初始化)
        if (!networkManager) {
            networkManager = new QNetworkAccessManager(this);
        }

        uploadLogFiles(orderNumber);

    } catch (const std::exception& e) {
        LOG_ERROR(QString("上传过程中发生错误: %1").arg(e.what()));
        QMessageBox::critical(this, "错误", QString("上传过程中发生错误: %1").arg(e.what()));
    }
}

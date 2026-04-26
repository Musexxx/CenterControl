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

bool MainWindow::updateWorkorderConfig(const QString& orderNumber, int totalCount)
{
    try {
        // 优先使用新的工单配置方式（写入NUM.txt文件）
        if (!workordersRootPath.isEmpty()) {
            QString orderDirPath = workordersRootPath + "/" + orderNumber;
            QString numFilePath = orderDirPath + "/NUM.txt";
            
            // 确保工单目录存在
            QDir orderDir(orderDirPath);
            if (!orderDir.exists()) {
                if (!orderDir.mkpath(".")) {
                    LOG_ERROR(QString("无法创建工单目录: %1").arg(orderDirPath));
                    return false;
                }
            }
            
            // 写入NUM.txt文件
            QFile numFile(numFilePath);
            if (numFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream out(&numFile);
                out << totalCount;
                numFile.close();
                
                // 验证写入是否成功
                if (numFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
                    QTextStream in(&numFile);
                    QString content = in.readAll().trimmed();
                    numFile.close();
                    
                    bool ok;
                    int savedValue = content.toInt(&ok);
                    
                    if (ok && savedValue == totalCount) {
                        LOG_INFO(QString("已更新NUM.txt文件 - 工单: %1, 总数: %2").arg(orderNumber).arg(totalCount));
                        return true;
                    } else {
                        LOG_ERROR(QString("NUM.txt文件写入验证失败 - 工单: %1").arg(orderNumber));
                        return false;
                    }
                } else {
                    LOG_ERROR(QString("无法验证NUM.txt文件写入 - 工单: %1").arg(orderNumber));
                    return false;
                }
            } else {
                LOG_ERROR(QString("无法写入NUM.txt文件: %1").arg(numFilePath));
                return false;
            }
        }
        
        // 如果新方式失败或未配置，回退到旧的配置方式
        if (workorderSettings) {
            // 创建锁文件
            QString lockFilePath = QFileInfo(workorderSettings->fileName()).path() + "/workorder.lock";
            QFile lockFile(lockFilePath);

            // 尝试获取文件锁
            if (!tryLockConfigFile(lockFile)) {
                LOG_ERROR(QString("无法获取配置文件锁，更新失败 - 工单: %1").arg(orderNumber));
                return false;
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

            // 在 WorkOrders 组下更新值
            workorderSettings->beginGroup("WorkOrders");
            workorderSettings->setValue(orderNumber, totalCount);
            workorderSettings->endGroup();
            workorderSettings->sync();

            // 验证配置是否成功写入
            workorderSettings->beginGroup("WorkOrders");
            bool ok;
            int savedValue = workorderSettings->value(orderNumber, -1).toInt(&ok);
            workorderSettings->endGroup();

            if (ok && savedValue == totalCount) {
                LOG_INFO(QString("已更新旧配置文件 - 工单: %1, 总数: %2").arg(orderNumber).arg(totalCount));
                return true;
            } else {
                LOG_ERROR(QString("旧配置文件同步失败 - 工单: %1").arg(orderNumber));
                return false;
            }
        }

        LOG_ERROR(QString("无法更新工单配置 - 工单: %1").arg(orderNumber));
        return false;

    } catch (const std::exception& e) {
        LOG_ERROR(QString("更新工单配置时发生异常: %1").arg(e.what()));
        return false;
    }
}

bool MainWindow::tryLockConfigFile(QFile& lockFile, int maxRetries)
{
    int retryCount = 0;
    while (retryCount < maxRetries) {
        if (lockFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
            LOG_INFO(QString("成功获取配置文件锁 (尝试次数: %1)").arg(retryCount + 1));
            return true;
        }

        // 如果锁文件存在但超过10秒，认为是之前的程序异常退出，强制删除锁
        QFileInfo lockFileInfo(lockFile);
        if (lockFileInfo.exists()) {
            LOG_DEBUG(QString("配置文件正被占用，等待解锁 (尝试次数: %1)").arg(retryCount + 1));

            if (lockFileInfo.lastModified().secsTo(QDateTime::currentDateTime()) > 10) {
                lockFile.remove();
                LOG_WARNING(QString("检测到过期的锁文件(已存在%1秒)，已强制删除")
                                .arg(lockFileInfo.lastModified().secsTo(QDateTime::currentDateTime())));
                continue;
            }
        }

        QThread::msleep(100);  // 等待100ms后重试
        retryCount++;
    }

    LOG_ERROR(QString("获取配置文件锁失败，已重试 %1 次").arg(maxRetries));
    return false;
}

void MainWindow::unlockConfigFile(QFile& lockFile)
{
    if (lockFile.isOpen()) {
        lockFile.close();
    }
    lockFile.remove();
    LOG_DEBUG("已释放配置文件锁");
}

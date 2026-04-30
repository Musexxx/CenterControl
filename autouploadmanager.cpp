#include "autouploadmanager.h"
#include "logger.h"
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QFile>
#include <QTextStream>
#include <QMessageBox>
#include <QApplication>
#include <QThread>
AutoUploadManager::AutoUploadManager(QObject *parent)
    : QObject(parent)
    , networkManager(new QNetworkAccessManager(this))
    , retryTimer(new QTimer(this))
    , timerUpload(new QTimer(this))
    , batchSize(50)
    , maxRetryCount(3)
    , retryDelay(5000)
    , uploadTimeout(60000)
    , enableAutoUpload(true)
    , completedFolderName("completed")
    , batchInterval(2000)
    , timerInterval(600000)
    , isCurrentlyUploading(false)
    , isShuttingDown(false)
{
    retryTimer->setSingleShot(true);
    connect(retryTimer, &QTimer::timeout, this, &AutoUploadManager::processNextTask);
    
    // 设置定时遍历上传定时器
    timerUpload->setSingleShot(false);
    connect(timerUpload, &QTimer::timeout, this, &AutoUploadManager::onTimerUpload);
    
    LOG_INFO("自动上传管理器初始化完成");
}

AutoUploadManager::~AutoUploadManager()
{
    LOG_INFO("开始清理自动上传管理器...");
    
    isShuttingDown = true;
    
    // 停止定时器
    if (retryTimer) {
        retryTimer->stop();
        retryTimer->deleteLater();
    }
    
    if (timerUpload) {
        timerUpload->stop();
        timerUpload->deleteLater();
    }
    
    // 清理队列
    {
        QMutexLocker locker(&mutex);
        uploadQueue.clear();
        activeUploads.clear();
    }
    
    // 取消所有正在进行的网络请求
    if (networkManager) {
        QList<QNetworkReply*> replies = networkManager->findChildren<QNetworkReply*>();
        for (QNetworkReply* reply : replies) {
            reply->abort();
            reply->deleteLater();
        }
        
        delete networkManager;
        networkManager = nullptr;
    }
    
    LOG_INFO("自动上传管理器清理完成");
}

void AutoUploadManager::checkAndUploadOrder(const QString& orderNumber)
{
    if (!enableAutoUpload || isShuttingDown) {
        return;
    }
    
    try {
        // 检查是否可以处理该工单（阈值触发）
        if (!canProcessWorkOrder(orderNumber, true)) {
            LOG_DEBUG(QString("工单 %1 无法处理（阈值触发）").arg(orderNumber));
            return;
        }
        
        // 检查是否应该上传
        if (!shouldUploadOrder(orderNumber)) {
            return;
        }
        
        // 更新状态为阈值处理中
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::ThresholdProcessing);
        
        // 获取需要上传的文件列表
        QStringList logFiles = getLogFilesForUpload(orderNumber);
        
        if (logFiles.isEmpty()) {
            LOG_DEBUG(QString("工单 %1 没有可上传的文件").arg(orderNumber));
            updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
            return;
        }
        
        LOG_INFO(QString("工单 %1 满足批量上传条件，准备上传 %2 个文件").arg(orderNumber).arg(logFiles.size()));
        
        // 使用新的批次处理方法
        processBatchUpload(orderNumber, logFiles);
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("检查工单 %1 上传条件时发生错误: %1").arg(orderNumber).arg(e.what()));
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
    }
}

void AutoUploadManager::stopAllTasks()
{
    LOG_INFO("开始停止所有自动上传任务...");
    
    {
        QMutexLocker locker(&mutex);
        isShuttingDown = true;
        uploadQueue.clear();
        
        // 取消所有正在进行的网络请求
        if (networkManager) {
            QList<QNetworkReply*> replies = networkManager->findChildren<QNetworkReply*>();
            for (QNetworkReply* reply : replies) {
                reply->abort();
            }
        }
    }
    
    isCurrentlyUploading = false;
    LOG_INFO("所有自动上传任务已停止");
}

void AutoUploadManager::addUploadTask(const QString& orderNumber, const QStringList& logFiles)
{
    {
        QMutexLocker locker(&mutex);
        
        // 创建上传任务
        AutoUploadTask task(orderNumber, logFiles);
        uploadQueue.enqueue(task);
        
        // 只有在工单不在活跃上传中时才添加到活跃列表
        if (!activeUploads.contains(orderNumber)) {
            activeUploads.insert(orderNumber);
        }
        
        LOG_INFO(QString("添加工单 %1 到自动上传队列，文件数量: %2").arg(orderNumber).arg(logFiles.size()));
        
        // 如果当前没有在上传，开始处理队列
        if (!isCurrentlyUploading) {
            QTimer::singleShot(0, this, &AutoUploadManager::processNextTask);
        }
    }
    
    // 更新状态为上传中（在锁外面）
    updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Uploading);
}

void AutoUploadManager::processNextTask()
{
    if (isShuttingDown) {
        return;
    }
    
    QMutexLocker locker(&mutex);
    if (uploadQueue.isEmpty()) {
        isCurrentlyUploading = false;
        return;
    }
    
    isCurrentlyUploading = true;
    AutoUploadTask task = uploadQueue.dequeue();
    
    // 使用 QTimer 延迟开始上传
    QTimer::singleShot(0, this, [this, task]() {
        if (!isShuttingDown) {
            startUpload(task);
        }
    });
}

void AutoUploadManager::startUpload(const AutoUploadTask& task)
{
    try {
        LOG_INFO(QString("开始自动上传工单 %1，文件数量: %2，重试次数: %3")
                     .arg(task.orderNumber)
                     .arg(task.logFiles.size())
                     .arg(task.retryCount));
        
        // 创建上传用的JSON数据
        QJsonObject uploadData = createBatchUploadJson(task.orderNumber, task.logFiles);
        
        // 创建网络请求
        QNetworkRequest request(QUrl("https://www.msik.com.cn/MES.WebApi/api/CommonDataExchangeIOW/ExcangePostData"));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        request.setRawHeader("ClientId", "mes_FromSSDCopy_TtyBOBI_ELrHu0HU");
        request.setRawHeader("Accept-Language", "zh-cn");
        
        QJsonDocument doc(uploadData);
        QByteArray jsonData = doc.toJson();
        
        QNetworkReply* reply = networkManager->post(request, jsonData);
        
        // 设置超时
        reply->setProperty("orderNumber", task.orderNumber);
        reply->setProperty("logFiles", QVariant::fromValue(task.logFiles));
        reply->setProperty("retryCount", task.retryCount);
        
        // 连接响应处理
        connect(reply, &QNetworkReply::finished, this, &AutoUploadManager::handleUploadFinished);
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("创建自动上传请求时发生错误: %1").arg(e.what()));
        
        QMutexLocker locker(&mutex);
        activeUploads.remove(task.orderNumber);
        
        emit uploadBatchFailed(task.orderNumber, QString("创建上传请求失败: %1").arg(e.what()));
        QTimer::singleShot(100, this, &AutoUploadManager::processNextTask);
    }
}

void AutoUploadManager::handleUploadFinished()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    
    if (isShuttingDown) {
        reply->deleteLater();
        return;
    }
    
    QString orderNumber = reply->property("orderNumber").toString();
    QStringList logFiles = reply->property("logFiles").value<QStringList>();
    int retryCount = reply->property("retryCount").toInt();
    
    bool needRetry = false;
    QString errorMessage;
    
    if (reply->error() == QNetworkReply::NoError) {
        QByteArray responseData = reply->readAll();
        const QVariant statusAttr = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const int httpStatus = statusAttr.isValid() ? statusAttr.toInt() : -1;
        const QString bodyForLog = QString::fromUtf8(responseData);

        LOG_INFO(QString("[MES][自动上传] 工单=%1 HTTP状态=%2 原始响应=%3")
                     .arg(orderNumber)
                     .arg(httpStatus)
                     .arg(bodyForLog));

        QJsonDocument doc = QJsonDocument::fromJson(responseData);
        
        if (!doc.isNull() && doc.isObject()) {
            LOG_INFO(QString("工单 %1 批量上传判定成功（HTTP 无错误且响应为 JSON 对象），文件数量: %2")
                         .arg(orderNumber)
                         .arg(logFiles.size()));
            
            // 移动文件到已完成文件夹
            moveFilesToCompleted(orderNumber, logFiles);
            
            // 发送成功信号
            emit uploadBatchSuccess(orderNumber, logFiles.size());
            
            // 检查是否还有更多文件需要上传
            scheduleNextBatch(orderNumber);
            
        } else {
            errorMessage = QString("服务器响应格式无效（非 JSON 对象），原始响应: %1").arg(bodyForLog);
            LOG_WARNING(QString("[MES][自动上传] 工单=%1 判定失败: %2").arg(orderNumber).arg(errorMessage));
            needRetry = true;
        }
    } else if (reply->error() == QNetworkReply::OperationCanceledError) {
        LOG_INFO(QString("工单 %1 上传任务已取消").arg(orderNumber));
        needRetry = false;
    } else {
        const QByteArray errBody = reply->readAll();
        errorMessage = reply->errorString();
        LOG_ERROR(QString("[MES][自动上传] 工单=%1 网络错误=%2 (%3) 响应体=%4")
                      .arg(orderNumber)
                      .arg(static_cast<int>(reply->error()))
                      .arg(errorMessage)
                      .arg(QString::fromUtf8(errBody)));
        needRetry = true;
    }
    
    reply->deleteLater();
    
    QMutexLocker locker(&mutex);
    activeUploads.remove(orderNumber);
    
    if (needRetry && retryCount < maxRetryCount) {
        LOG_WARNING(QString("工单 %1 上传失败，准备重试: %2").arg(orderNumber).arg(errorMessage));
        
        AutoUploadTask retryTask(orderNumber, logFiles);
        retryTask.retryCount = retryCount + 1;
        
        if (!isShuttingDown) {
            uploadQueue.prepend(retryTask);
            QTimer::singleShot(retryDelay, this, &AutoUploadManager::processNextTask);
        }
    } else {
        if (needRetry) {
            LOG_ERROR(QString("工单 %1 上传失败，已达到最大重试次数: %2").arg(orderNumber).arg(errorMessage));
            emit uploadAlert(QString("工单 %1 自动上传失败，已达到最大重试次数: %2").arg(orderNumber).arg(errorMessage));
        }
        
        if (!isShuttingDown) {
            // 使用批次间隔时间，而不是立即处理下一个任务
            QTimer::singleShot(batchInterval, this, &AutoUploadManager::processNextTask);
        }
    }
}

void AutoUploadManager::moveFilesToCompleted(const QString& orderNumber, const QStringList& logFiles)
{
    try {
        QString orderPath = archivePath + "/" + orderNumber;
        QString completedPath = getCompletedFolderPath(orderNumber);
        
        // 确保已完成文件夹存在
        QDir completedDir(completedPath);
        if (!completedDir.exists()) {
            if (!completedDir.mkpath(".")) {
                LOG_ERROR(QString("无法创建已完成文件夹: %1").arg(completedPath));
                return;
            }
        }
        
        // 移动文件
        int movedCount = 0;
        for (const QString& logFile : logFiles) {
            QString sourcePath = orderPath + "/" + logFile;
            QString targetPath = completedPath + "/" + logFile;
            
            if (QFile::exists(sourcePath)) {
                if (QFile::rename(sourcePath, targetPath)) {
                    movedCount++;
    //            LOG_DEBUG(QString("已移动文件: %1 -> %2").arg(sourcePath).arg(targetPath));
                } else {
                    LOG_WARNING(QString("移动文件失败: %1").arg(sourcePath));
                }
            }
        }
        
        LOG_INFO(QString("工单 %1 已移动 %2/%3 个文件到已完成文件夹").arg(orderNumber).arg(movedCount).arg(logFiles.size()));
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("移动文件到已完成文件夹时发生错误: %1").arg(e.what()));
    }
}

QJsonObject AutoUploadManager::createBatchUploadJson(const QString& orderNumber, const QStringList& logFiles)
{
    QJsonObject uploadData;
    uploadData["SystemFunction"] = "MES|WIP|Component|ComponentLevelRecord|FromAutomationEquipmentToMes";
    
    QJsonArray paramList;
    
    for (const QString& logFile : logFiles) {
        QString filePath = archivePath + "/" + orderNumber + "/" + logFile;
        QFile file(filePath);
        
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&file);
            QString content = in.readLine();  // 只读取第一行
            file.close();
            
            QStringList parts = content.split("|");
            if (parts.size() >= 2) {
                QString ssdCode = logFile.left(logFile.length() - 4);  // 移除.log后缀
                QString ssdMaterialCode = "";  // 新增SSD料号字段
                
                // 支持新格式：工单号|SSD条码|SSD料号
                if (parts.size() >= 3) {
                    ssdMaterialCode = parts[2].trimmed();
                }
                
                QJsonObject param;
                param["ComponentSn"] = ssdCode;
                param["ComponentLevel"] = orderNumber;
                param["Remarks"] = "CopySSD OK";
                param["ColorRecords"] = "";
                param["UserNo"] = "60024946";
                
                // 如果有SSD料号，可以在这里添加相关字段（暂时不修改上传内容）
                if (!ssdMaterialCode.isEmpty()) {
                    // 后续可以添加SSD料号相关功能
                    // param["MaterialCode"] = ssdMaterialCode;
                }
                
                paramList.append(param);
            } else {
                LOG_WARNING(QString("文件格式错误: %1").arg(logFile));
            }
        }
    }
    
    uploadData["SystemParamList"] = paramList;
    return uploadData;
}

QStringList AutoUploadManager::getLogFilesForUpload(const QString& orderNumber)
{
    QStringList result;
    QString orderPath = archivePath + "/" + orderNumber;
    QDir dir(orderPath);
    
    // 获取所有.log文件
    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
    
    int remainingSlots = batchSize;
    {
        QMutexLocker locker(&statusMutex);
        const int totalCount = workOrderTotalCounts.value(orderNumber, 0);
        const int uploadedCount = workOrderUploadedCounts.value(orderNumber, 0);
        remainingSlots = qMax(0, totalCount - uploadedCount);
    }

    // 仅在“剩余额度不足以覆盖当前待上传文件”时，按时间升序（旧文件优先）裁剪。
    // 这样被舍弃的是最新文件；正常路径不比较时间戳。
    if (remainingSlots > 0 && remainingSlots < logFiles.size()) {
        std::sort(logFiles.begin(), logFiles.end(), [&orderPath](const QString& lhs, const QString& rhs) {
            const QFileInfo leftInfo(orderPath + "/" + lhs);
            const QFileInfo rightInfo(orderPath + "/" + rhs);
            if (leftInfo.lastModified() == rightInfo.lastModified()) {
                return lhs < rhs;
            }
            return leftInfo.lastModified() < rightInfo.lastModified();
        });
    }

    // 限制批量大小，并确保不会超过工单总数
    int count = qMin(logFiles.size(), qMin(batchSize, remainingSlots));
    for (int i = 0; i < count; ++i) {
        result.append(logFiles[i]);
    }
    
    return result;
}

bool AutoUploadManager::shouldUploadOrder(const QString& orderNumber)
{
    QString orderPath = archivePath + "/" + orderNumber;
    QDir dir(orderPath);
    
    // 获取主文件夹中的.log文件数量（这些是待上传的文件）
    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
    
    LOG_DEBUG(QString("工单 %1 主文件夹中有 %2 个待上传文件，批量阈值: %3")
                  .arg(orderNumber)
                  .arg(logFiles.size())
                  .arg(batchSize));

    int totalCount = 0;
    int uploadedCount = 0;
    {
        QMutexLocker locker(&statusMutex);
        totalCount = workOrderTotalCounts.value(orderNumber, 0);
        uploadedCount = workOrderUploadedCounts.value(orderNumber, 0);
    }
    const int remainingSlots = qMax(0, totalCount - uploadedCount);
    if (remainingSlots <= 0) {
        LOG_INFO(QString("工单 %1 剩余可上传数量为0，跳过阈值上传 (已上传: %2, 总数: %3)")
                     .arg(orderNumber)
                     .arg(uploadedCount)
                     .arg(totalCount));
        return false;
    }
    
    // 检查是否达到批量上传阈值
    bool shouldUpload = logFiles.size() >= batchSize;
    
    if (shouldUpload) {
        LOG_INFO(QString("工单 %1 满足批量上传条件：%2 >= %3")
                     .arg(orderNumber)
                     .arg(logFiles.size())
                     .arg(batchSize));
    } else {
        LOG_DEBUG(QString("工单 %1 不满足批量上传条件：%2 < %3")
                      .arg(orderNumber)
                      .arg(logFiles.size())
                      .arg(batchSize));
    }
    
    return shouldUpload;
}

QString AutoUploadManager::getCompletedFolderPath(const QString& orderNumber)
{
    return archivePath + "/" + orderNumber + "/" + completedFolderName;
}

void AutoUploadManager::checkAndUploadOrderForTimer(const QString& orderNumber)
{
    if (!enableAutoUpload || isShuttingDown) {
        return;
    }
    
    try {
        // 检查是否可以处理该工单（定时遍历）
        if (!canProcessWorkOrder(orderNumber, false)) {
            LOG_DEBUG(QString("工单 %1 无法处理（定时遍历）").arg(orderNumber));
            return;
        }
        
        QString orderPath = archivePath + "/" + orderNumber;
        QDir dir(orderPath);
        
        // 获取主文件夹中的.log文件数量（这些是待上传的文件）
        QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
        
        if (logFiles.isEmpty()) {
            LOG_DEBUG(QString("工单 %1 没有待上传的文件").arg(orderNumber));
            return;
        }
        
        // 更新状态为定时处理中
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::TimerProcessing);
        
        LOG_INFO(QString("定时遍历：工单 %1 有 %2 个待上传文件，准备上传").arg(orderNumber).arg(logFiles.size()));
        
        // 使用新的批次处理方法
        processBatchUpload(orderNumber, logFiles);
        
    } catch (const std::exception& e) {
        LOG_ERROR(QString("定时遍历检查工单 %1 时发生错误: %1").arg(orderNumber).arg(e.what()));
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
    }
}

void AutoUploadManager::startTimerUpload()
{
    if (!enableAutoUpload || isShuttingDown) {
        return;
    }
    
    if (timerUpload && !timerUpload->isActive()) {
        timerUpload->start(timerInterval);
        LOG_INFO(QString("启动定时遍历上传，间隔时间: %1 秒").arg(timerInterval / 1000));
    }
}

void AutoUploadManager::onTimerUpload()
{
    if (!enableAutoUpload || isShuttingDown) {
        return;
    }
    
    LOG_INFO("开始定时遍历所有工单进行上传");
    
    // 这里需要从外部获取所有监控的工单列表
    // 由于AutoUploadManager不直接管理工单列表，我们需要通过信号通知MainWindow
    emit uploadAlert("定时遍历上传触发");
}

// 状态管理方法实现
void AutoUploadManager::setWorkOrderTotalCount(const QString& orderNumber, int totalCount)
{
    QMutexLocker locker(&statusMutex);
    workOrderTotalCounts[orderNumber] = totalCount;
    const int uploadedCount = workOrderUploadedCounts.value(orderNumber, 0);
    if (uploadedCount < totalCount
        && workOrderStatus.value(orderNumber, WorkOrderUploadStatus::Idle) == WorkOrderUploadStatus::Completed) {
        workOrderStatus[orderNumber] = WorkOrderUploadStatus::Idle;
        workOrderLastProcessTime[orderNumber] = QDateTime::currentDateTime();
        LOG_INFO(QString("工单 %1 总数更新后恢复为可处理状态: 已上传=%2, 总数=%3")
                     .arg(orderNumber)
                     .arg(uploadedCount)
                     .arg(totalCount));
    }
    LOG_DEBUG(QString("设置工单 %1 总数为: %2").arg(orderNumber).arg(totalCount));
}

void AutoUploadManager::setWorkOrderUploadedCount(const QString& orderNumber, int uploadedCount)
{
    QMutexLocker locker(&statusMutex);
    workOrderUploadedCounts[orderNumber] = uploadedCount;
    LOG_DEBUG(QString("设置工单 %1 已上传数为: %2").arg(orderNumber).arg(uploadedCount));
}

bool AutoUploadManager::isWorkOrderCompleted(const QString& orderNumber)
{
    QMutexLocker locker(&statusMutex);
    
    if (!workOrderTotalCounts.contains(orderNumber) || !workOrderUploadedCounts.contains(orderNumber)) {
        return false;
    }
    
    int totalCount = workOrderTotalCounts[orderNumber];
    int uploadedCount = workOrderUploadedCounts[orderNumber];
    
    bool completed = (uploadedCount >= totalCount);
    
    if (completed) {
        LOG_INFO(QString("工单 %1 已上传完成: %2/%3").arg(orderNumber).arg(uploadedCount).arg(totalCount));
    }
    
    return completed;
}

void AutoUploadManager::updateWorkOrderStatus(const QString& orderNumber, WorkOrderUploadStatus status)
{
    QMutexLocker locker(&statusMutex);
    workOrderStatus[orderNumber] = status;
    workOrderLastProcessTime[orderNumber] = QDateTime::currentDateTime();
    
    QString statusStr;
    switch (status) {
        case WorkOrderUploadStatus::Idle: statusStr = "空闲"; break;
        case WorkOrderUploadStatus::ThresholdProcessing: statusStr = "阈值处理中"; break;
        case WorkOrderUploadStatus::TimerProcessing: statusStr = "定时处理中"; break;
        case WorkOrderUploadStatus::Uploading: statusStr = "上传中"; break;
        case WorkOrderUploadStatus::Completed: statusStr = "已完成"; break;
    }
    
    LOG_DEBUG(QString("工单 %1 状态更新为: %2").arg(orderNumber).arg(statusStr));
}

WorkOrderUploadStatus AutoUploadManager::getWorkOrderStatus(const QString& orderNumber)
{
    QMutexLocker locker(&statusMutex);
    return workOrderStatus.value(orderNumber, WorkOrderUploadStatus::Idle);
}

bool AutoUploadManager::canProcessWorkOrder(const QString& orderNumber, bool isThresholdTrigger)
{
    QMutexLocker locker(&statusMutex);
    
    // 检查工单是否已完成（避免重复加锁）
    if (!workOrderTotalCounts.contains(orderNumber) || !workOrderUploadedCounts.contains(orderNumber)) {
        LOG_DEBUG(QString("工单 %1 缺少状态信息，无法处理").arg(orderNumber));
        return false;
    }
    
    int totalCount = workOrderTotalCounts[orderNumber];
    int uploadedCount = workOrderUploadedCounts[orderNumber];
    
    // 检查工单是否已完成（已上传数量 >= 总数）
    if (uploadedCount >= totalCount) {
        LOG_DEBUG(QString("工单 %1 已完成，跳过处理 (已上传: %2, 总数: %3)").arg(orderNumber).arg(uploadedCount).arg(totalCount));
        return false;
    }
    
    WorkOrderUploadStatus currentStatus = workOrderStatus.value(orderNumber, WorkOrderUploadStatus::Idle);
    if (currentStatus == WorkOrderUploadStatus::Completed && uploadedCount < totalCount) {
        currentStatus = WorkOrderUploadStatus::Idle;
        workOrderStatus[orderNumber] = WorkOrderUploadStatus::Idle;
        workOrderLastProcessTime[orderNumber] = QDateTime::currentDateTime();
        LOG_INFO(QString("工单 %1 状态从已完成自动恢复为空闲（已上传: %2, 总数: %3）")
                     .arg(orderNumber)
                     .arg(uploadedCount)
                     .arg(totalCount));
    }
    QString statusStr;
    switch (currentStatus) {
        case WorkOrderUploadStatus::Idle: statusStr = "空闲"; break;
        case WorkOrderUploadStatus::ThresholdProcessing: statusStr = "阈值处理中"; break;
        case WorkOrderUploadStatus::TimerProcessing: statusStr = "定时处理中"; break;
        case WorkOrderUploadStatus::Uploading: statusStr = "上传中"; break;
        case WorkOrderUploadStatus::Completed: statusStr = "已完成"; break;
    }
    
    LOG_DEBUG(QString("工单 %1 当前状态: %2, 触发类型: %3")
                  .arg(orderNumber)
                  .arg(statusStr)
                  .arg(isThresholdTrigger ? "阈值触发" : "定时遍历"));
    
    // 阈值触发优先级最高，可以抢占其他状态
    if (isThresholdTrigger) {
        if (currentStatus == WorkOrderUploadStatus::TimerProcessing) {
            LOG_INFO(QString("工单 %1 阈值触发抢占定时处理").arg(orderNumber));
            return true;
        }
        bool canProcess = (currentStatus == WorkOrderUploadStatus::Idle);
        LOG_DEBUG(QString("工单 %1 阈值触发检查结果: %2").arg(orderNumber).arg(canProcess ? "可以处理" : "无法处理"));
        return canProcess;
    }
    
    // 定时遍历只能处理空闲状态的工单
    bool canProcess = (currentStatus == WorkOrderUploadStatus::Idle);
    LOG_DEBUG(QString("工单 %1 定时遍历检查结果: %2").arg(orderNumber).arg(canProcess ? "可以处理" : "无法处理"));
    return canProcess;
}

void AutoUploadManager::processBatchUpload(const QString& orderNumber, const QStringList& logFiles)
{
    if (logFiles.isEmpty()) {
        return;
    }

    int remainingSlots = 0;
    {
        QMutexLocker locker(&statusMutex);
        const int totalCount = workOrderTotalCounts.value(orderNumber, 0);
        const int uploadedCount = workOrderUploadedCounts.value(orderNumber, 0);
        remainingSlots = qMax(0, totalCount - uploadedCount);
    }
    if (remainingSlots <= 0) {
        LOG_INFO(QString("工单 %1 无剩余可上传额度，取消本次上传任务").arg(orderNumber));
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Completed);
        return;
    }

    QStringList candidateFiles = logFiles;
    if (remainingSlots < candidateFiles.size()) {
        const QString orderPath = archivePath + "/" + orderNumber;
        std::sort(candidateFiles.begin(), candidateFiles.end(), [&orderPath](const QString& lhs, const QString& rhs) {
            const QFileInfo leftInfo(orderPath + "/" + lhs);
            const QFileInfo rightInfo(orderPath + "/" + rhs);
            if (leftInfo.lastModified() == rightInfo.lastModified()) {
                return lhs < rhs;
            }
            return leftInfo.lastModified() < rightInfo.lastModified();
        });
    }

    QStringList cappedFiles = candidateFiles.mid(0, remainingSlots);
    if (cappedFiles.isEmpty()) {
        return;
    }
    
    // 检查是否需要分批次处理
    if (cappedFiles.size() > batchSize) {
        LOG_INFO(QString("工单 %1 文件数量 %2 超过阈值 %3，将分批次处理")
                     .arg(orderNumber)
                     .arg(cappedFiles.size())
                     .arg(batchSize));
        
        // 分批处理 - 只添加第一批，后续批次由scheduleNextBatch处理
        QStringList firstBatch = cappedFiles.mid(0, batchSize);
        addUploadTask(orderNumber, firstBatch);
        
        // 记录剩余文件数量，用于后续批次处理
        LOG_INFO(QString("工单 %1 第一批 %2 个文件已添加，剩余 %3 个文件等待后续批次")
                     .arg(orderNumber)
                     .arg(firstBatch.size())
                     .arg(cappedFiles.size() - firstBatch.size()));
    } else {
        // 直接添加整个批次
        addUploadTask(orderNumber, cappedFiles);
    }
}

void AutoUploadManager::scheduleNextBatch(const QString& orderNumber)
{
    // 检查是否还有更多文件需要上传
    QString orderPath = archivePath + "/" + orderNumber;
    QDir dir(orderPath);
    QStringList remainingFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
    
    if (!remainingFiles.isEmpty()) {
        LOG_INFO(QString("工单 %1 还有 %2 个文件待上传，批量阈值: %3").arg(orderNumber).arg(remainingFiles.size()).arg(batchSize));
        
        // 检查剩余文件数量是否满足阈值
        if (remainingFiles.size() >= batchSize) {
            LOG_INFO(QString("工单 %1 剩余文件数量满足阈值，准备下一批次").arg(orderNumber));
            
            // 延迟一段时间后处理下一批次，确保稳定性
            QTimer::singleShot(batchInterval, this, [this, orderNumber, remainingFiles]() {
                try {
                    LOG_INFO(QString("工单 %1 定时器触发，准备处理下一批次").arg(orderNumber));
                    
                    // 先重置状态为空闲，然后检查是否可以处理
                    updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
                    
                    // 检查是否还有文件需要上传
                    QString orderPath = archivePath + "/" + orderNumber;
                    QDir dir(orderPath);
                    QStringList currentRemainingFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
                    
                    LOG_INFO(QString("工单 %1 当前剩余文件数量: %2").arg(orderNumber).arg(currentRemainingFiles.size()));
                    
                    if (!currentRemainingFiles.isEmpty()) {
                        bool canProcess = canProcessWorkOrder(orderNumber, false);
                        LOG_INFO(QString("工单 %1 是否可以处理: %2").arg(orderNumber).arg(canProcess ? "是" : "否"));
                        
                        if (canProcess) {
                            LOG_INFO(QString("工单 %1 开始处理下一批次，文件数量: %2").arg(orderNumber).arg(currentRemainingFiles.size()));
                            processBatchUpload(orderNumber, currentRemainingFiles);
                        } else {
                            LOG_WARNING(QString("工单 %1 无法处理下一批次，剩余文件: %2").arg(orderNumber).arg(currentRemainingFiles.size()));
                        }
                    } else {
                        LOG_INFO(QString("工单 %1 没有剩余文件需要处理").arg(orderNumber));
                    }
                } catch (const std::exception& e) {
                    LOG_ERROR(QString("工单 %1 处理下一批次时发生异常: %2").arg(orderNumber).arg(e.what()));
                }
            });
        } else {
            LOG_INFO(QString("工单 %1 剩余文件数量 %2 不满足阈值 %3，等待定时遍历处理").arg(orderNumber).arg(remainingFiles.size()).arg(batchSize));
            // 剩余文件不满足阈值，重置状态为空闲，等待定时遍历处理
            updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
        }
    } else {
        // 没有更多文件，更新状态为空闲
        updateWorkOrderStatus(orderNumber, WorkOrderUploadStatus::Idle);
        LOG_INFO(QString("工单 %1 所有文件已上传完成").arg(orderNumber));
    }
}

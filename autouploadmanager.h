#ifndef AUTOUPLOADMANAGER_H
#define AUTOUPLOADMANAGER_H

#include <QObject>
#include <QQueue>
#include <QTimer>
#include <QMutex>
#include <QSet>
#include <QJsonObject>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QFileInfo>
#include <QDir>
#include <QMap>
#include <QDateTime>

// 工单上传状态枚举
enum class WorkOrderUploadStatus {
    Idle,                    // 空闲
    ThresholdProcessing,     // 阈值触发处理中
    TimerProcessing,         // 定时遍历处理中
    Uploading,              // 正在上传
    Completed               // 已完成（已上传数量=总数）
};

// 自动上传任务结构体
struct AutoUploadTask {
    QString orderNumber;
    QStringList logFiles;
    int retryCount;
    QDateTime createTime;
    
    AutoUploadTask(const QString& order, const QStringList& files)
        : orderNumber(order)
        , logFiles(files)
        , retryCount(0)
        , createTime(QDateTime::currentDateTime())
    {}
};

class AutoUploadManager : public QObject
{
    Q_OBJECT

public:
    explicit AutoUploadManager(QObject *parent = nullptr);
    ~AutoUploadManager();

    // 配置相关
    void setBatchSize(int size) { batchSize = size; }
    void setMaxRetryCount(int count) { maxRetryCount = count; }
    void setRetryDelay(int delay) { retryDelay = delay; }
    void setUploadTimeout(int timeout) { uploadTimeout = timeout; }
    void setEnableAutoUpload(bool enable) { enableAutoUpload = enable; }
    void setCompletedFolderName(const QString& name) { completedFolderName = name; }
    void setBatchInterval(int interval) { batchInterval = interval; }
    void setTimerInterval(int interval) { timerInterval = interval; }
    void setArchivePath(const QString& path) { archivePath = path; }

    // 公共方法
    void checkAndUploadOrder(const QString& orderNumber);
    void checkAndUploadOrderForTimer(const QString& orderNumber);  // 定时遍历专用方法
    void startTimerUpload();  // 启动定时遍历上传
    void stopAllTasks();
    bool isUploading() const { return isCurrentlyUploading; }
    
    // 状态管理方法
    void setWorkOrderTotalCount(const QString& orderNumber, int totalCount);
    void setWorkOrderUploadedCount(const QString& orderNumber, int uploadedCount);
    bool isWorkOrderCompleted(const QString& orderNumber);
    void updateWorkOrderStatus(const QString& orderNumber, WorkOrderUploadStatus status);

signals:
    void uploadBatchSuccess(const QString& orderNumber, int uploadedCount);
    void uploadBatchFailed(const QString& orderNumber, const QString& error);
    void uploadProgress(const QString& orderNumber, int completed, int total);
    void uploadAlert(const QString& message);

private slots:
    void processNextTask();
    void handleUploadFinished();
    void onTimerUpload();  // 定时遍历上传槽函数

private:
    // 核心方法
    void addUploadTask(const QString& orderNumber, const QStringList& logFiles);
    void startUpload(const AutoUploadTask& task);
    void moveFilesToCompleted(const QString& orderNumber, const QStringList& logFiles);
    QJsonObject createBatchUploadJson(const QString& orderNumber, const QStringList& logFiles);
    
    // 工具方法
    QStringList getLogFilesForUpload(const QString& orderNumber);
    bool shouldUploadOrder(const QString& orderNumber);
    QString getCompletedFolderPath(const QString& orderNumber);
    
    // 状态管理工具方法
    WorkOrderUploadStatus getWorkOrderStatus(const QString& orderNumber);
    bool canProcessWorkOrder(const QString& orderNumber, bool isThresholdTrigger);
    void processBatchUpload(const QString& orderNumber, const QStringList& logFiles);
    void scheduleNextBatch(const QString& orderNumber);

    // 成员变量
    QQueue<AutoUploadTask> uploadQueue;      // 上传任务队列
    QSet<QString> activeUploads;             // 活动上传任务集合
    QNetworkAccessManager* networkManager;   // 网络管理器
    QTimer* retryTimer;                      // 重试定时器
    QTimer* timerUpload;                     // 定时遍历上传定时器
    QMutex mutex;                           // 互斥锁
    
    // 状态管理
    QMap<QString, WorkOrderUploadStatus> workOrderStatus;  // 工单状态映射
    QMap<QString, int> workOrderTotalCounts;               // 工单总数映射
    QMap<QString, int> workOrderUploadedCounts;            // 工单已上传数映射
    QMap<QString, QDateTime> workOrderLastProcessTime;     // 工单最后处理时间
    QMutex statusMutex;                                    // 状态管理互斥锁
    
    // 配置参数
    int batchSize;                          // 批量上传大小
    int maxRetryCount;                      // 最大重试次数
    int retryDelay;                         // 重试延迟
    int uploadTimeout;                      // 上传超时
    bool enableAutoUpload;                  // 是否启用自动上传
    QString completedFolderName;            // 已完成文件夹名称
    int batchInterval;                      // 批次间隔时间
    int timerInterval;                      // 定时遍历间隔时间
    QString archivePath;                    // 归档路径
    
    // 状态标志
    bool isCurrentlyUploading;              // 当前是否正在上传
    bool isShuttingDown;                    // 是否正在关闭
};

#endif // AUTOUPLOADMANAGER_H

#ifndef MAINWINDOW_H
#define MAINWINDOW_H
#include <QListWidget>
#include <QSettings>
#include <QMainWindow>
#include <QTableWidget>
#include <QCloseEvent>
#include <QFile>
#include "autoclosemessagebox.h"
#include <QMap>
#include <QTimer>
#include "workorder.h"
#include "logger.h"
#include <QDir>
#include <QDesktopServices>
#include <QUrl>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include "websocketserver.h"
#include <QDockWidget>
#include <QFileSystemWatcher>
#include <QStatusBar>
#include "autouploadmanager.h"
#include "workordercoordinator.h"

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void onAddWorkOrder();
    void onUpdateTotal();
    void onStopCounting();
    void onDeleteWorkOrder();
    void onDeleteSpecificLog();
    void onUpload();
    void onWorkOrderDirectoryChanged(const QString &orderNumber);
    void checkOverlogFolder(const QString &orderNumber);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void setupUI();
    void loadConfig();
    void initLogger();
    void updateTable();
    void updateRow(int row, WorkOrder *order);
    void createActionButtons(int row);
    void updateRowColors();
    QTableWidget *tableWidget;
    QMap<QString, WorkOrder *> workOrders;
    QString archivePath;
    QString workordersRootPath;
    int archivePollIntervalMs = 3000;

    WorkOrderCoordinator *m_workOrderCoordinator = nullptr;

    // 自动上传配置
    int autoUploadBatchSize;
    int autoUploadMaxRetryCount;
    int autoUploadRetryDelay;
    int autoUploadTimeout;
    bool autoUploadEnabled;
    QString autoUploadCompletedFolderName;
    int autoUploadBatchInterval;
    int autoUploadTimerInterval;

    // 自动清理配置：EnableAutoCleanup 为 0 关闭；1 仅清理「完成=已上传=总数」；>1 时在启用清理的同时放宽为「完成=已上传」且 完成 > 总数-该值
    int autoCleanupMode = 0;
    int autoCleanupThreshold;
    int dailyTablePriority = 1;
    int workOrderTablePollIntervalMs = 10000;
    QString workOrderTableFilePath;

    void checkAndCreateOrderFolder(const QString &orderNumber);
    int countLogFiles(const QString &orderNumber);
    void saveWorkOrders();
    void loadPreviousWorkOrders();
    bool validateNetworkPath(const QString &path);

    QString getWorkOrdersFilePath() const
    {
        return QDir::currentPath() + "/workorders.json";
    }

    QSettings *workorderSettings = nullptr;
    QString workorderConfigPath;

    bool tryLockConfigFile(QFile &lockFile, int maxRetries = 100);
    void unlockConfigFile(QFile &lockFile);
    bool updateWorkorderConfig(const QString &orderNumber, int totalCount);
    int readNumTxtFile(const QString &orderNumber);
    void checkAndMoveOverlogFiles(const QString &orderNumber, int totalCount);

    void checkArchivePollerStatus();
    int getWorkorderTotalCount(const QString &orderNumber);

    QNetworkAccessManager *networkManager = nullptr;
    void uploadLogFiles(const QString &orderNumber);
    QJsonObject createUploadJson(const QString &orderNumber, const QStringList &logFiles);
    void handleUploadResponse(QNetworkReply *reply);

    WebSocketServer *m_webSocketServer = nullptr;
    QDockWidget *m_connectionsDock = nullptr;
    QListWidget *m_connectionsListWidget = nullptr;
    QSet<QString> m_uniqueWorkOrders;
    QSet<QString> m_pendingWorkOrders;
    QSet<QString> m_dailyTableOrders;

    void setupWebSocketServer();
    void setupConnectionsDock();
    void addWorkOrder(const QString &orderNumber);
    bool isWorkOrderExists(const QString &orderNumber) const;
    void updateConnectionsList();
    QDockWidget *connectedMachinesDock = nullptr;
    QListWidget *connectedMachinesList = nullptr;
    QSet<QString> deletedWorkOrders;

    void onClientConnected(const QString &machineId);
    void onClientDisconnected(const QString &machineId);
    void onNewWorkOrderReceived(const QString &machineId, const QString &orderNumber);
    void initializeNewWorkOrder(const QString &machineId,
                                const QString &orderNumber,
                                int totalCount);
    void processWorkOrderFiles(const QString &orderNumber,
                               const QString &orderPath,
                               int totalCount);
    void onWebSocketStatusChanged(const QString &status);

    void checkAndCreateUploadStatusFile(const QString &orderNumber);
    void handleNewLogFile(const QString &orderNumber, const QString &logFile);
    void updateUploadedCount(const QString &orderNumber);
    void updateUploadedCountFromCompleted(const QString &orderNumber);
    QJsonObject readUploadStatus(const QString &orderNumber);
    void saveUploadStatus(const QString &orderNumber, const QJsonObject &status);

    AutoUploadManager *autoUploadManager = nullptr;

    QTimer *syncTimer = nullptr;
    QTimer *m_workOrderTablePollTimer = nullptr;
    QFileSystemWatcher *m_workOrderTableWatcher = nullptr;
    QDateTime m_workOrderTableLastModifiedUtc;
    qint64 m_workOrderTableLastSize = -1;

    void setupAutoUploadManager();
    void updateUploadStatus(const QString &orderNumber, const QString &ssdCode, bool success);
    void loadSingleWorkOrder(const QString &orderNumber, const QJsonDocument &doc);
    void processExistingFiles(const QString &orderNumber, const QString &orderPath);

    void setupSyncTimer();
    void setupWorkOrderTableMonitor();
    void reloadWorkOrderTableIfChanged(bool forceReload = false);
    QSet<QString> parseWorkOrderTableFile(bool *ok = nullptr) const;
    int countAllLogFilesInOrderFolder(const QString &orderNumber, bool includeOverlog = true) const;
    int countCompletedLogFiles(const QString &orderNumber) const;
    void updateWorkOrderCount(const QString &orderNumber);
    void updateAllCountsForOrder(const QString &orderNumber);
    void showOverflowAlert(const QString &orderNumber);
    void performAutoCleanup();
    void cleanupCompletedWorkOrders();

    void handleAutoUploadBatchSuccess(const QString &orderNumber, int uploadedCount);
    void handleAutoUploadBatchFailed(const QString &orderNumber, const QString &error);
    void handleAutoUploadAlert(const QString &message);

    void syncAllWorkOrderCounts();

    QDockWidget *messagesDock = nullptr;
    QListWidget *messagesList = nullptr;
    void setupMessagesDock();
    void addMessage(const QString &message, const QColor &color = Qt::black);
    bool isExiting = false;
    /** 命令行 --autoload：跳过加载确认与勾选，自动载入 workorders.json 中全部工单 */
    bool m_cliAutoLoadWorkOrders = false;
    /** 命令行 --noload：不加载、不提示 workorders.json，保留该文件 */
    bool m_cliSkipWorkOrderLoad = false;
};

#endif

#include "mainwindow.h"
#include "workorderselectiondialog.h"
#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QTimer>
#include <exception>
#include "logger.h"

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , networkManager(nullptr)
    , connectedMachinesDock(nullptr)
    , connectedMachinesList(nullptr)
    , autoUploadManager(nullptr)
    , messagesDock(nullptr)
    , messagesList(nullptr)
    , syncTimer(nullptr)
    , autoCleanupMode(0)
    , autoCleanupThreshold(1000)
{
    try {
        const QStringList cliArgs = QCoreApplication::arguments();
        m_cliSkipWorkOrderLoad = cliArgs.contains(QStringLiteral("--noload"));
        m_cliAutoLoadWorkOrders = cliArgs.contains(QStringLiteral("--autoload"));
        if (m_cliSkipWorkOrderLoad && m_cliAutoLoadWorkOrders) {
            m_cliAutoLoadWorkOrders = false;
        }

        initLogger();
        LOG_INFO("中控程序启动");
        if (m_cliSkipWorkOrderLoad) {
            LOG_INFO("命令行参数 --noload：本次启动不加载 workorders.json（文件保留）");
            if (cliArgs.contains(QStringLiteral("--autoload"))) {
                LOG_WARNING("同时指定 --autoload 与 --noload，已按不加载处理");
            }
        } else if (m_cliAutoLoadWorkOrders) {
            LOG_INFO("命令行参数 --autoload：将自动加载上次保存的全部工单（等同手动选择全部并确认）");
        }

        loadConfig();

        m_workOrderCoordinator = new WorkOrderCoordinator(this);
        m_workOrderCoordinator->configure(archivePath, archivePollIntervalMs);
        connect(m_workOrderCoordinator, &WorkOrderCoordinator::workOrderDirectoryChanged,
                this, &MainWindow::onWorkOrderDirectoryChanged);

        setupUI();

        setupWebSocketServer();
        setupAutoUploadManager();
        setupMessagesDock();
        setupConnectionsDock();
        setupSyncTimer();
        LOG_INFO("程序初始化完成");

        loadPreviousWorkOrders();

        m_workOrderCoordinator->start();
        LOG_INFO(QString("归档目录轮询已启动，间隔 %1 ms").arg(archivePollIntervalMs));

    } catch (const std::exception &e) {
        LOG_ERROR(QString("程序初始化失败：%1").arg(e.what()));
        QMessageBox::critical(this, "错误",
                              QString("程序初始化失败：%1").arg(e.what()));
        QTimer::singleShot(0, qApp, &QApplication::quit);
    }
}

MainWindow::~MainWindow()
{
    LOG_INFO("开始程序退出清理...");

    saveWorkOrders();

    if (m_workOrderCoordinator) {
        m_workOrderCoordinator->stop();
    }
    if (m_webSocketServer) {
        LOG_INFO("停止网络监听...");
        m_webSocketServer->stop();
        delete m_webSocketServer;
        m_webSocketServer = nullptr;
    }
    if (autoUploadManager) {
        LOG_INFO("停止自动上传管理器...");
        autoUploadManager->stopAllTasks();
        delete autoUploadManager;
        autoUploadManager = nullptr;
    }

    qDeleteAll(workOrders);
    workOrders.clear();

    if (workorderSettings) {
        delete workorderSettings;
        workorderSettings = nullptr;
    }

    LOG_INFO("程序退出清理完成");
}

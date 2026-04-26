#ifndef WORKORDERCOORDINATOR_H
#define WORKORDERCOORDINATOR_H

#include <QObject>
#include <QStringList>

class ArchivePoller;

/**
 * 工单目录协调层：封装归档轮询，向上层仅暴露「某工单目录快照已变化」。
 * 接入层（WebSocket）仍由 MainWindow 处理；本类仅负责磁盘侧观察。
 */
class WorkOrderCoordinator : public QObject
{
    Q_OBJECT

public:
    explicit WorkOrderCoordinator(QObject *parent = nullptr);
    ~WorkOrderCoordinator() override;

    void configure(const QString &archivePath, int pollIntervalMs);
    void syncTrackedOrders(const QList<QString> &orderNumbers);

    void start();
    void stop();
    bool isPolling() const;

signals:
    void workOrderDirectoryChanged(const QString &orderNumber);

private:
    ArchivePoller *m_poller = nullptr;
};

#endif // WORKORDERCOORDINATOR_H

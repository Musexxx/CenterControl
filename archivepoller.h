#ifndef ARCHIVEPOLLER_H
#define ARCHIVEPOLLER_H

#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>

class QTimer;

/**
 * 归档目录轮询：替代网络盘上不稳定的 QFileSystemWatcher。
 * 在已登记工单子目录上周期性比对 *.log 数量快照，变化时发出 orderFolderChanged。
 */
class ArchivePoller : public QObject
{
    Q_OBJECT

public:
    explicit ArchivePoller(QObject *parent = nullptr);

    void setArchivePath(const QString &path);
    void setIntervalMs(int ms);
    void setOrderNumbers(const QSet<QString> &orders);

    void start();
    void stop();
    bool isActive() const;

signals:
    void orderFolderChanged(const QString &orderNumber);

private slots:
    void onTimeout();

private:
    struct Snapshot {
        int mainCount = 0;
        int overlogCount = 0;
        int completedCount = 0;
        bool operator==(const Snapshot &o) const
        {
            return mainCount == o.mainCount && overlogCount == o.overlogCount
                && completedCount == o.completedCount;
        }
        bool operator!=(const Snapshot &o) const { return !(*this == o); }
    };

    static Snapshot readSnapshot(const QString &orderPath);

    QString m_archivePath;
    QTimer *m_timer = nullptr;
    QSet<QString> m_orders;
    QMap<QString, Snapshot> m_last;
};

#endif // ARCHIVEPOLLER_H

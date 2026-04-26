#include "archivepoller.h"
#include <QDir>
#include <QTimer>

ArchivePoller::ArchivePoller(QObject *parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(false);
    connect(m_timer, &QTimer::timeout, this, &ArchivePoller::onTimeout);
}

void ArchivePoller::setArchivePath(const QString &path)
{
    m_archivePath = path;
    m_last.clear();
}

void ArchivePoller::setIntervalMs(int ms)
{
    m_timer->setInterval(qMax(200, ms));
}

void ArchivePoller::setOrderNumbers(const QSet<QString> &orders)
{
    m_orders = orders;
    for (auto it = m_last.begin(); it != m_last.end();) {
        if (!m_orders.contains(it.key())) {
            it = m_last.erase(it);
        } else {
            ++it;
        }
    }
}

void ArchivePoller::start()
{
    if (m_archivePath.isEmpty()) {
        return;
    }
    if (!m_timer->isActive()) {
        m_timer->start();
    }
}

void ArchivePoller::stop()
{
    m_timer->stop();
}

bool ArchivePoller::isActive() const
{
    return m_timer->isActive();
}

ArchivePoller::Snapshot ArchivePoller::readSnapshot(const QString &orderPath)
{
    Snapshot s;
    QDir dir(orderPath);
    if (!dir.exists()) {
        return s;
    }

    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);
    s.mainCount = logFiles.count();

    QDir overlogDir(orderPath + "/overlog");
    if (overlogDir.exists()) {
        QStringList overlogFiles = overlogDir.entryList(QStringList() << "*.log", QDir::Files);
        s.overlogCount = overlogFiles.count();
    }

    QDir completedDir(orderPath + "/completed");
    if (completedDir.exists()) {
        QStringList completedFiles = completedDir.entryList(QStringList() << "*.log", QDir::Files);
        s.completedCount = completedFiles.count();
    }

    return s;
}

void ArchivePoller::onTimeout()
{
    if (m_archivePath.isEmpty() || m_orders.isEmpty()) {
        return;
    }

    // 避免在信号处理链中修改 m_orders/m_last 导致当前遍历引用失效。
    const QSet<QString> trackedOrders = m_orders;
    QStringList changedOrders;
    changedOrders.reserve(trackedOrders.size());

    for (const QString &orderNumber : trackedOrders) {
        const QString orderPath = m_archivePath + "/" + orderNumber;
        const Snapshot snap = readSnapshot(orderPath);
        const Snapshot prev = m_last.value(orderNumber, Snapshot{});

        if (!m_last.contains(orderNumber) || snap != prev) {
            m_last.insert(orderNumber, snap);
            changedOrders.push_back(orderNumber);
        }
    }

    for (const QString &orderNumber : changedOrders) {
        emit orderFolderChanged(orderNumber);
    }
}

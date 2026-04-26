#include "workordercoordinator.h"
#include "archivepoller.h"

WorkOrderCoordinator::WorkOrderCoordinator(QObject *parent)
    : QObject(parent)
    , m_poller(new ArchivePoller(this))
{
    connect(m_poller, &ArchivePoller::orderFolderChanged,
            this, &WorkOrderCoordinator::workOrderDirectoryChanged);
}

WorkOrderCoordinator::~WorkOrderCoordinator() = default;

void WorkOrderCoordinator::configure(const QString &archivePath, int pollIntervalMs)
{
    m_poller->setArchivePath(archivePath);
    m_poller->setIntervalMs(pollIntervalMs);
}

void WorkOrderCoordinator::syncTrackedOrders(const QList<QString> &orderNumbers)
{
    m_poller->setOrderNumbers(QSet<QString>(orderNumbers.begin(), orderNumbers.end()));
}

void WorkOrderCoordinator::start()
{
    m_poller->start();
}

void WorkOrderCoordinator::stop()
{
    m_poller->stop();
}

bool WorkOrderCoordinator::isPolling() const
{
    return m_poller && m_poller->isActive();
}

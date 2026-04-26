#ifndef WORKORDER_H
#define WORKORDER_H

#include <QString>
#include <QDateTime>

class WorkOrder {
public:
    QString orderNumber;
    int totalCount;
    int completedCount;
    int failedCount;
    int duplicateCount;
    bool isCountingStopped;
    QDateTime lastUpdateTime;
    int uploadedCount;
    WorkOrder(const QString& order, int total)
        : orderNumber(order)
        , totalCount(total)
        , completedCount(0)
        , failedCount(0)
        , duplicateCount(0)
        , isCountingStopped(false)
        , lastUpdateTime(QDateTime::currentDateTime())
        ,uploadedCount(0){}

    int getRemainingCount() const {
        return totalCount - completedCount - failedCount;
    }
};

#endif

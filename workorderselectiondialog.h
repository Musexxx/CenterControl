#ifndef WORKORDERSELECTIONDIALOG_H
#define WORKORDERSELECTIONDIALOG_H

#include <QDialog>
#include <QList>
#include <QPair>
#include <QCheckBox>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
class QVBoxLayout;

class WorkOrderSelectionDialog : public QDialog
{
    Q_OBJECT

public:
    // 修改构造函数参数,使用 QJsonArray 传递工单信息
    WorkOrderSelectionDialog(const QJsonArray& orders, QWidget *parent = nullptr);

    // 返回选中的工单号列表
    QStringList getSelectedOrders() const;

private:
    QList<QCheckBox*> checkBoxes;
    QJsonArray orderList;  // 存储完整的工单信息
};

#endif // WORKORDERSELECTIONDIALOG_H

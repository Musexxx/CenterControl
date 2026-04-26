#ifndef LOGDELETIONDIALOG_H
#define LOGDELETIONDIALOG_H

#include <QDialog>
#include <QTableWidget>
#include <QLineEdit>
#include <QMap>
#include <QFileInfo>
#include <QDateTime>

class LogDeletionDialog : public QDialog
{
    Q_OBJECT

public:
    explicit LogDeletionDialog(const QString& orderNumber,
                               const QString& archivePath,
                               QWidget *parent = nullptr);

private slots:
    void onSearch();
    void onDelete();
    void onSelectAll();

private:
    struct LogInfo {
        QString ssdCode;      // SSD条码
        QString copyTime;     // 拷贝时间（从log文件获取）
        QString machineNo;    // 最后处理的机器编号
        QString copyCount;    // 在所有TimeCount文件中出现的次数
        QString filePath;     // log文件完整路径
        bool isOverlog;      // 是否是overlog文件夹中的文件
    };

    void setupUI();
    void loadLogFiles();
    void updateTable(const QString& searchText = QString());
    QList<LogInfo> parseTimeCountFiles();

    QString orderNumber;
    QString archivePath;
    QTableWidget* tableWidget;
    QLineEdit* searchEdit;
    QList<LogInfo> logInfoList;
};

#endif // LOGDELETIONDIALOG_H

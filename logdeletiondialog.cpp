#include "logdeletiondialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QHeaderView>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QMessageBox>
#include <QCheckBox>

LogDeletionDialog::LogDeletionDialog(const QString& orderNumber,
                                     const QString& archivePath,
                                     QWidget *parent)
    : QDialog(parent)
    , orderNumber(orderNumber)
    , archivePath(archivePath)
{
    setupUI();
    loadLogFiles();
}

void LogDeletionDialog::setupUI()
{
    setWindowTitle(QString("删除指定Log - 工单号: %1").arg(orderNumber));
    resize(800, 600);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // 搜索区域
    QHBoxLayout* searchLayout = new QHBoxLayout;
    QLabel* searchLabel = new QLabel("搜索:", this);
    searchEdit = new QLineEdit(this);
    searchEdit->setPlaceholderText("输入条码搜索...");
    searchLayout->addWidget(searchLabel);
    searchLayout->addWidget(searchEdit);
    mainLayout->addLayout(searchLayout);

    // 表格
    tableWidget = new QTableWidget(this);
    tableWidget->setColumnCount(5);
    tableWidget->setHorizontalHeaderLabels({
        "选择", "SSD条码", "拷贝时间", "机器编号", "拷贝次数"
    });
    tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    mainLayout->addWidget(tableWidget);

    // 按钮区域
    QHBoxLayout* buttonLayout = new QHBoxLayout;

    QPushButton* selectAllBtn = new QPushButton("全选", this);
    QPushButton* deleteBtn = new QPushButton("删除选中", this);
    QPushButton* cancelBtn = new QPushButton("取消", this);

    buttonLayout->addWidget(selectAllBtn);
    buttonLayout->addStretch();
    buttonLayout->addWidget(deleteBtn);
    buttonLayout->addWidget(cancelBtn);

    mainLayout->addLayout(buttonLayout);

    // 连接信号
    connect(searchEdit, &QLineEdit::textChanged, this, &LogDeletionDialog::onSearch);
    connect(selectAllBtn, &QPushButton::clicked, this, &LogDeletionDialog::onSelectAll);
    connect(deleteBtn, &QPushButton::clicked, this, &LogDeletionDialog::onDelete);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

void LogDeletionDialog::loadLogFiles()
{
    // 解析TimeCount文件获取信息
    logInfoList = parseTimeCountFiles();
    updateTable();
}

QList<LogDeletionDialog::LogInfo> LogDeletionDialog::parseTimeCountFiles()
{
    QList<LogInfo> infoList;
    QMap<QString, LogInfo> infoMap;
    QDir dir(archivePath + "/" + orderNumber);

    // 查找所有TimeCount*.txt文件
    QStringList filters;
    filters << "TimeCount*.txt";
    QStringList files = dir.entryList(filters, QDir::Files);

    // 首先遍历所有TimeCount文件，统计每个条码出现的次数
    QMap<QString, int> copyCountMap;
    QMap<QString, QString> machineMap;
    for (const QString& file : files) {
        QString machineNo = file.mid(9, 2);  // 仍然从文件名获取机器编号
        QFile timeCountFile(dir.filePath(file));

        if (timeCountFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&timeCountFile);
            while (!in.atEnd()) {
                QString line = in.readLine();
                // 新的格式解析
                QStringList parts = line.split("|");
                for (QString& part : parts) {
                    part = part.trimmed();
                }

                QString ssdCode;
                int appearCount = 0;

                // 解析新格式
                for (const QString& part : parts) {
                    if (part.startsWith("条码：")) {
                        ssdCode = part.mid(3);
                    } else if (part.startsWith("出现次数：")) {
                        appearCount = part.mid(5).toInt();
                    }
                }

                if (!ssdCode.isEmpty()) {
                    // 更新最大出现次数
                    if (copyCountMap.contains(ssdCode)) {
                        copyCountMap[ssdCode] = qMax(copyCountMap[ssdCode], appearCount);
                    } else {
                        copyCountMap[ssdCode] = appearCount;
                    }
                    machineMap[ssdCode] = machineNo;
                }
            }
            timeCountFile.close();
        }
    }

    // 检查主文件夹中的log文件
    QStringList logFilters;
    logFilters << "*.log";
    QStringList logFiles = dir.entryList(logFilters, QDir::Files);

    for (const QString& logFile : logFiles) {
        QString ssdCode = logFile.left(logFile.length() - 4); // 移除.log后缀
        QString logPath = dir.filePath(logFile);
        QFileInfo logFileInfo(logPath);

        LogInfo info;
        info.ssdCode = ssdCode;
        info.copyTime = logFileInfo.lastModified().toString("yyyy-MM-dd hh:mm:ss.zzz");
        info.machineNo = machineMap.value(ssdCode, "未知");
        info.copyCount = QString::number(copyCountMap.value(ssdCode, 0));
        info.filePath = logPath;
        info.isOverlog = false;

        infoList.append(info);
    }

    // 检查overlog文件夹中的log文件
    QDir overlogDir(dir.filePath("overlog"));
    if (overlogDir.exists()) {
        QStringList overlogFiles = overlogDir.entryList(logFilters, QDir::Files);

        for (const QString& logFile : overlogFiles) {
            QString ssdCode = logFile.left(logFile.length() - 4);
            QString logPath = overlogDir.filePath(logFile);
            QFileInfo logFileInfo(logPath);

            LogInfo info;
            info.ssdCode = "*" + ssdCode;  // 添加*标记
            info.copyTime = logFileInfo.lastModified().toString("yyyy-MM-dd hh:mm:ss.zzz");
            info.machineNo = machineMap.value(ssdCode, "未知");
            info.copyCount = QString::number(copyCountMap.value(ssdCode, 0));
            info.filePath = logPath;
            info.isOverlog = true;

            infoList.append(info);
        }
    }

    return infoList;
}

void LogDeletionDialog::updateTable(const QString& searchText)
{
    tableWidget->setRowCount(0);

    for (const LogInfo& info : logInfoList) {
        if (!searchText.isEmpty() &&
            !info.ssdCode.contains(searchText, Qt::CaseInsensitive)) {
            continue;
        }

        int row = tableWidget->rowCount();
        tableWidget->insertRow(row);

        // 添加复选框
        QWidget* checkBoxWidget = new QWidget();
        QCheckBox* checkBox = new QCheckBox();
        QHBoxLayout* layout = new QHBoxLayout(checkBoxWidget);
        layout->addWidget(checkBox);
        layout->setAlignment(Qt::AlignCenter);
        layout->setContentsMargins(0, 0, 0, 0);
        tableWidget->setCellWidget(row, 0, checkBoxWidget);

        // 添加其他信息
        tableWidget->setItem(row, 1, new QTableWidgetItem(info.ssdCode));
        tableWidget->setItem(row, 2, new QTableWidgetItem(info.copyTime));
        tableWidget->setItem(row, 3, new QTableWidgetItem(info.machineNo));
        tableWidget->setItem(row, 4, new QTableWidgetItem(info.copyCount));
    }
}

void LogDeletionDialog::onSearch()
{
    updateTable(searchEdit->text());
}

void LogDeletionDialog::onSelectAll()
{
    for (int row = 0; row < tableWidget->rowCount(); ++row) {
        QWidget* widget = tableWidget->cellWidget(row, 0);
        if (QCheckBox* checkBox = widget->findChild<QCheckBox*>()) {
            checkBox->setChecked(true);
        }
    }
}

void LogDeletionDialog::onDelete()
{
    QList<QString> filesToDelete;
    QStringList overlogFiles;

    for (int row = 0; row < tableWidget->rowCount(); ++row) {
        QWidget* widget = tableWidget->cellWidget(row, 0);
        if (QCheckBox* checkBox = widget->findChild<QCheckBox*>()) {
            if (checkBox->isChecked()) {
                QString ssdCode = tableWidget->item(row, 1)->text();
                for (const LogInfo& info : logInfoList) {
                    if (info.ssdCode == ssdCode) {
                        filesToDelete.append(info.filePath);
                        if (info.isOverlog) {
                            overlogFiles.append(info.filePath);
                        }
                        break;
                    }
                }
            }
        }
    }

    if (filesToDelete.isEmpty()) {
        QMessageBox::warning(this, "警告", "请选择要删除的文件");
        return;
    }

    QString message = QString("确定要删除选中的 %1 个文件吗？").arg(filesToDelete.size());
    if (!overlogFiles.isEmpty()) {
        message += QString("\n其中包含 %1 个overlog文件。").arg(overlogFiles.size());
    }

    if (QMessageBox::question(this, "确认删除", message,
                              QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {

        int deletedCount = 0;
        for (const QString& file : filesToDelete) {
            if (QFile::remove(file)) {
                deletedCount++;
            }
        }

        QMessageBox::information(this, "删除完成",
                                 QString("成功删除 %1 个文件").arg(deletedCount));

        loadLogFiles(); // 重新加载并更新显示
    }
}

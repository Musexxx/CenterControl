#include "mainwindow.h"
#include "workorderselectiondialog.h"
#include "logdeletiondialog.h"
#include "autoclosemessagebox.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QDebug>
#include <QApplication>
#include <exception>
#include <QProgressDialog>
#include <QCloseEvent>
#include <QColor>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QThread>
#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>
#include <QFileInfo>
#include <QAbstractItemModel>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <algorithm>

void MainWindow::uploadLogFiles(const QString& orderNumber)
{
    QString orderPath = archivePath + "/" + orderNumber;
    QDir dir(orderPath);

    // 只获取主文件夹中的log文件，不包含overlog文件夹
    QStringList logFiles = dir.entryList(QStringList() << "*.log", QDir::Files);

    if (logFiles.isEmpty()) {
        LOG_WARNING(QString("工单 %1 没有可上传的log文件").arg(orderNumber));
        QMessageBox::warning(this, "警告", "没有找到可上传的log文件");
        return;
    }

    // 创建上传用的JSON数据
    QJsonObject uploadData = createUploadJson(orderNumber, logFiles);

    // 创建网络请求
    QNetworkRequest request(QUrl("https://www.msik.com.cn/MES.WebApi/api/CommonDataExchangeIOW/ExcangePostData"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("ClientId", "mes_FromSSDCopy_TtyBOBI_ELrHu0HU");
    request.setRawHeader("Accept-Language", "zh-cn");  // 使用简体中文

    // 发送请求
    QJsonDocument doc(uploadData);
    QByteArray jsonData = doc.toJson();

    LOG_INFO(QString("开始上传工单 %1 的数据，共 %2 条记录").arg(orderNumber).arg(logFiles.size()));

    // 创建进度对话框
    QProgressDialog* progress = new QProgressDialog("正在上传数据...", QString(), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setCancelButton(nullptr);
    progress->show();

    // 发送请求并连接响应处理
    QNetworkReply* reply = networkManager->post(request, jsonData);

    connect(reply, &QNetworkReply::finished, this, [this, reply, progress]() {
        progress->close();
        progress->deleteLater();
        handleUploadResponse(reply);
        reply->deleteLater();
    });
}
QJsonObject MainWindow::createUploadJson(const QString& orderNumber, const QStringList& logFiles)
{
    QJsonObject uploadData;
    uploadData["SystemFunction"] = "MES|WIP|Component|ComponentLevelRecord|FromAutomationEquipmentToMes";

    QJsonArray paramList;

    for (const QString& logFile : logFiles) {
        QString filePath = archivePath + "/" + orderNumber + "/" + logFile;
        QFile file(filePath);

        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream in(&file);
            QString content = in.readLine();  // 只读取第一行
            file.close();

            QStringList parts = content.split("|");
            if (parts.size() >= 2) {
                QString ssdCode = logFile.left(logFile.length() - 4);  // 移除.log后缀
                QString ssdMaterialCode = "";  // 新增SSD料号字段
                
                // 支持新格式：工单号|SSD条码|SSD料号
                if (parts.size() >= 3) {
                    ssdMaterialCode = parts[2].trimmed();
                }

                QJsonObject param;
                param["ComponentSn"] = ssdCode;
                param["ComponentLevel"] = orderNumber;
                param["Remarks"] = "te-test";
                param["ColorRecords"] = "";
                param["UserNo"] = "60054618";
                
                // 如果有SSD料号，可以在这里添加相关字段（暂时不修改上传内容）
                if (!ssdMaterialCode.isEmpty()) {
                    // 后续可以添加SSD料号相关功能
                    // param["MaterialCode"] = ssdMaterialCode;
                }

                paramList.append(param);
            } else {
                LOG_WARNING(QString("文件格式错误: %1").arg(logFile));
            }
        }
    }

    uploadData["SystemParamList"] = paramList;
    return uploadData;
}
void MainWindow::handleUploadResponse(QNetworkReply* reply)
{
    if (reply->error() == QNetworkReply::NoError) {
        QByteArray responseData = reply->readAll();
        const QVariant statusAttr = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const int httpStatus = statusAttr.isValid() ? statusAttr.toInt() : -1;
        const QString bodyForLog = QString::fromUtf8(responseData);

        LOG_INFO(QString("[MES][手动上传] HTTP状态=%1 原始响应=%2").arg(httpStatus).arg(bodyForLog));

        QJsonDocument doc = QJsonDocument::fromJson(responseData);

        if (!doc.isNull()) {
            addMessage("手动批量上传成功！", Qt::darkGreen);
            LOG_INFO(QString("手动上传判定成功（HTTP 无错误且响应体可解析为 JSON），类型: %1")
                         .arg(doc.isObject() ? QStringLiteral("object") : QStringLiteral("array/other")));
        } else {
            QString error = "服务器响应格式错误: " + QString(responseData);
            addMessage(error, Qt::red);
            LOG_WARNING(QString("[MES][手动上传] 判定失败: %1").arg(error));
        }
    } else {
        const QByteArray errBody = reply->readAll();
        QString error = "上传失败: " + reply->errorString();
        addMessage(error, Qt::red);
        LOG_ERROR(QString("[MES][手动上传] 网络错误=%1 (%2) 响应体=%3")
                      .arg(static_cast<int>(reply->error()))
                      .arg(reply->errorString())
                      .arg(QString::fromUtf8(errBody)));
    }
}

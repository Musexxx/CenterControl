#include "logger.h"
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QDebug>

Logger::Logger() : maxFileSize(10 * 1024 * 1024), maxBackupCount(5)  // 10MB, 5个备份
{
    logStream.setDevice(&logFile);
}

Logger::~Logger()
{
    if (logFile.isOpen()) {
        logStream.flush();
        logFile.close();
    }
}

Logger& Logger::getInstance()
{
    static Logger instance;
    return instance;
}

void Logger::setLogFile(const QString& filePath)
{
    QMutexLocker locker(&mutex);

    // 如果已经打开了文件，先关闭它
    if (logFile.isOpen()) {
        logStream.flush();
        logFile.close();
    }

    // 确保日志目录存在
    ensureLogDirectory(filePath);

    currentLogFile = filePath;
    logFile.setFileName(filePath);

    // 以追加模式打开文件
    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        qDebug() << "无法打开日志文件:" << filePath;
        return;
    }

    logStream.setDevice(&logFile);
}

void Logger::ensureLogDirectory(const QString& filePath)
{
    QFileInfo fileInfo(filePath);
    QDir dir(fileInfo.absolutePath());

    if (!dir.exists()) {
        dir.mkpath(".");
    }
}

QString Logger::getLevelString(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug:   return "DEBUG";
    case LogLevel::Info:    return "INFO";
    case LogLevel::Warning: return "WARNING";
    case LogLevel::Error:   return "ERROR";
    default:               return "UNKNOWN";
    }
}

void Logger::checkRotateLog()
{
    QFileInfo fileInfo(currentLogFile);

    // 检查文件大小
    if (fileInfo.size() >= maxFileSize) {
        logFile.close();

        // 移动现有的备份文件
        for (int i = maxBackupCount - 1; i >= 1; --i) {
            QString oldName = QString("%1.%2").arg(currentLogFile).arg(i);
            QString newName = QString("%1.%2").arg(currentLogFile).arg(i + 1);

            if (QFile::exists(oldName)) {
                if (QFile::exists(newName)) {
                    QFile::remove(newName);
                }
                QFile::rename(oldName, newName);
            }
        }

        // 重命名当前日志文件
        QString backupName = currentLogFile + ".1";
        if (QFile::exists(backupName)) {
            QFile::remove(backupName);
        }
        QFile::rename(currentLogFile, backupName);

        // 重新打开日志文件
        logFile.setFileName(currentLogFile);
        logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
        logStream.setDevice(&logFile);
    }
}

void Logger::log(LogLevel level, const QString& message,
                 const char* file, int line)
{
    QMutexLocker locker(&mutex);

    if (!logFile.isOpen()) {
        return;
    }

    // 检查是否需要轮换日志
    checkRotateLog();

    // 获取当前时间
    QString timestamp = QDateTime::currentDateTime()
                            .toString("yyyy-MM-dd hh:mm:ss.zzz");

    // 构建日志消息
    QString logMessage;
    if (file && line > 0) {
        QString fileName = QString(file).split('/').last();  // 只使用文件名
        logMessage = QString("[%1] [%2] [%3:%4] %5\n")
                         .arg(timestamp)
                         .arg(getLevelString(level))
                         .arg(fileName)
                         .arg(line)
                         .arg(message);
    } else {
        logMessage = QString("[%1] [%2] %3\n")
        .arg(timestamp)
            .arg(getLevelString(level))
            .arg(message);
    }

    // 写入日志
    logStream << logMessage;
    logStream.flush();

    // 同时输出到控制台
    if (level >= LogLevel::Warning) {
        qDebug().noquote() << logMessage.trimmed();
    }
}

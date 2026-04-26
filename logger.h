#ifndef LOGGER_H
#define LOGGER_H

#include <QString>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QMutex>

// 日志级别宏定义
#define LOG_DEBUG(msg)    Logger::getInstance().log(Logger::LogLevel::Debug, msg, __FILE__, __LINE__)
#define LOG_INFO(msg)     Logger::getInstance().log(Logger::LogLevel::Info, msg, __FILE__, __LINE__)
#define LOG_WARNING(msg)  Logger::getInstance().log(Logger::LogLevel::Warning, msg, __FILE__, __LINE__)
#define LOG_ERROR(msg)    Logger::getInstance().log(Logger::LogLevel::Error, msg, __FILE__, __LINE__)

class Logger
{
public:
    // 日志级别枚举
    enum class LogLevel {
        Debug,
        Info,
        Warning,
        Error
    };

    // 获取单例实例
    static Logger& getInstance();

    // 设置日志文件
    void setLogFile(const QString& filePath);

    // 写入日志
    void log(LogLevel level, const QString& message,
             const char* file = nullptr, int line = -1);

    // 获取日志级别对应的字符串
    static QString getLevelString(LogLevel level);

    // 获取当前日志文件路径
    QString getCurrentLogFile() const { return currentLogFile; }

private:
    Logger();  // 私有构造函数
    ~Logger();
    Logger(const Logger&) = delete;  // 禁用拷贝构造
    Logger& operator=(const Logger&) = delete;  // 禁用赋值操作符

    // 检查并轮换日志文件
    void checkRotateLog();

    // 确保日志目录存在
    void ensureLogDirectory(const QString& filePath);

    QFile logFile;
    QTextStream logStream;
    QString currentLogFile;
    QMutex mutex;
    qint64 maxFileSize;  // 最大文件大小（字节）
    int maxBackupCount;  // 最大备份文件数
};

#endif // LOGGER_H

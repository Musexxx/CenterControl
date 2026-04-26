#include "websocketserver.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include "logger.h"

WebSocketServer::WebSocketServer(QObject *parent)
    : QObject(parent)
    , m_server(new QWebSocketServer("Control Center", QWebSocketServer::NonSecureMode, this))
{
}

WebSocketServer::~WebSocketServer()
{
    stop();
}

bool WebSocketServer::start(quint16 port)
{
    if (m_server->listen(QHostAddress::Any, port)) {
        connect(m_server, &QWebSocketServer::newConnection,
                this, &WebSocketServer::onNewConnection);

        QString status = QString("WebSocket服务器已启动，监听端口: %1").arg(port);
        emit connectionStatusChanged(status);
        LOG_INFO(status);
        return true;
    }

    QString error = QString("WebSocket服务器启动失败: %1").arg(m_server->errorString());
    emit connectionStatusChanged(error);
    LOG_ERROR(error);
    return false;
}

void WebSocketServer::stop()
{
    LOG_INFO("正在关闭 WebSocket 服务器...");  // 添加开始日志

    if (m_server->isListening()) {
        m_server->close();
        qDeleteAll(m_clients.keys());
        m_clients.clear();
        emit connectionStatusChanged("WebSocket服务器已停止");
        LOG_INFO("WebSocket服务器已停止");
    }
}

QStringList WebSocketServer::getConnectedMachines() const
{
    return m_clients.values();
}

void WebSocketServer::onNewConnection()
{
    QWebSocket* socket = m_server->nextPendingConnection();
    if (!socket) return;

    connect(socket, &QWebSocket::textMessageReceived,
            this, &WebSocketServer::processMessage);
    connect(socket, &QWebSocket::disconnected,  // 确保连接断开信号
            this, &WebSocketServer::onSocketDisconnected);

    LOG_INFO("新的WebSocket连接已建立");
}

void WebSocketServer::onSocketDisconnected()
{
    QWebSocket* socket = qobject_cast<QWebSocket*>(sender());
    if (socket) {
        QString machineId = m_clients.value(socket);
        if (!machineId.isEmpty()) {
            emit clientDisconnected(machineId);
            LOG_INFO(QString("机器 %1 已断开连接").arg(machineId));
        }

        m_clients.remove(socket);
        socket->deleteLater();
    }
}

void WebSocketServer::processMessage(const QString& message)
{
    QWebSocket* socket = qobject_cast<QWebSocket*>(sender());
    if (!socket) return;

    try {
        LOG_INFO(QString("收到WebSocket消息: %1").arg(message));

        QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8());
        if (!doc.isObject()) {
            LOG_WARNING("收到无效的JSON消息");
            return;
        }

        QJsonObject json = doc.object();

        // 处理首次连接的机器ID
        if (json.contains("machineId") && !m_clients.contains(socket)) {
            QString machineId = json["machineId"].toString();
            m_clients[socket] = machineId;
            emit clientConnected(machineId);
            LOG_INFO(QString("机器 %1 已连接").arg(machineId));
            // 删除这里的 return，继续处理工单信息
        }

        // 处理工单信息
        if (json.contains("orders") && json["orders"].isArray()) {
            QString machineId = m_clients.value(socket);
            QJsonArray orders = json["orders"].toArray();

            LOG_INFO(QString("收到来自机器 %1 的工单数组，包含 %2 个工单")
                         .arg(machineId)
                         .arg(orders.size()));

            for (const QJsonValue& order : orders) {
                if (order.isObject()) {
                    QJsonObject orderObj = order.toObject();
                    QString orderNumber = orderObj["orderNumber"].toString();
                    if (!orderNumber.isEmpty()) {
                        emit newWorkOrderReceived(machineId, orderNumber);
                        LOG_INFO(QString("处理来自机器 %1 的工单: %2")
                                     .arg(machineId)
                                     .arg(orderNumber));
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(QString("处理WebSocket消息时发生错误: %1").arg(e.what()));
    }
}

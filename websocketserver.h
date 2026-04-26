#ifndef WEBSOCKETSERVER_H
#define WEBSOCKETSERVER_H

#include <QObject>
#include <QWebSocketServer>
#include <QWebSocket>
#include <QMap>

class WebSocketServer : public QObject
{
    Q_OBJECT
public:
    explicit WebSocketServer(QObject *parent = nullptr);
    ~WebSocketServer();

    bool start(quint16 port = 8080);
    void stop();
    QStringList getConnectedMachines() const;

signals:
    void clientConnected(const QString& machineId);
    void clientDisconnected(const QString& machineId);
    void newWorkOrderReceived(const QString& machineId, const QString& orderNumber);
    void connectionStatusChanged(const QString& status);

private slots:
    void onNewConnection();
    void onSocketDisconnected();
    void processMessage(const QString& message);

private:
    QWebSocketServer* m_server;
    QMap<QWebSocket*, QString> m_clients;  // socket -> machineId
};

#endif // WEBSOCKETSERVER_H

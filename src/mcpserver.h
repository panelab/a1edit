#pragma once
#include "commandregistry.h"
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <functional>
class QLocalServer;
class QLocalSocket;
class QTcpServer;
class QTcpSocket;
class McpServer : public QObject {
    Q_OBJECT
public:
    using Send = std::function<void(const QJsonObject &)>;
    explicit McpServer(agent::Context *context, QObject *parent = nullptr); void handle(const QJsonObject &message, const Send &send);
    void handleText(const QByteArray &text, const Send &send);
    std::function<void()> afterEdit;
    QString instructions;
    static QStringList supportedVersions();
    static QJsonObject error(const QJsonValue &id, int code, const QString &message);
signals:
    void toolCalled(const QString &name, bool ok, const QString &undoText);
private:
    void dispatch(const QJsonObject &message, const Send &send, const std::function<void()> &done);
    void callTool(const QJsonObject &params, const QJsonValue &id, const Send &send, const std::function<void(const QJsonObject &result)> &done);
    void pump(); agent::Context *m_context;
    bool m_busy = false;
    bool m_pumping = false;
    QList<QPair<QJsonObject, Send>> m_waiting;
    QHash<QString, bool> m_cancelled;
};
namespace mcp {
int serveStdio(McpServer *server);
class HttpTransport : public QObject {
    Q_OBJECT
public:
    using Deliver = std::function<void(const QByteArray &body, const McpServer::Send &send)>;
    HttpTransport(const Deliver &deliver, const QString &token, QObject *parent = nullptr);
    bool listen(quint16 port);
    quint16 port() const;
private:
    void read(QTcpSocket *socket);
    void respond(QTcpSocket *socket, int status, const QByteArray &body, const QByteArray &type = "application/json",
                 const QList<QPair<QByteArray, QByteArray>> &headers = {});
    Deliver m_deliver;
    QString m_token;
    QString m_session;
    QTcpServer *m_tcp;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};
class LocalTransport : public QObject {
    Q_OBJECT
public:
    LocalTransport(McpServer *server, QObject *parent = nullptr);
    bool listen(const QString &name);
    static QString defaultName();
    int connections() const { return int(m_sockets.size()); }
signals:
    void connectionsChanged();
private:
    McpServer *m_server;
    QLocalServer *m_local;
    QList<QPointer<QLocalSocket>> m_sockets;
};
int relayStdio(const QString &name);
HttpTransport::Deliver relayTo(QLocalSocket *socket);
}

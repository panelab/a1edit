#pragma once
#include "commandregistry.h"
#include <QObject>
#include <functional>
#include <QPointer>
class McpServer;
class QTimer;
namespace mcp {
class LocalTransport;
}

class AgentBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(int connections READ connections NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly WRITE setReadOnly NOTIFY changed)
    Q_PROPERTY(QString lastAction READ lastAction NOTIFY changed)
    Q_PROPERTY(QString socketName READ socketName CONSTANT)
public:
    explicit AgentBridge(const agent::Context &context, QObject *parent = nullptr); ~AgentBridge() override;
    bool listening() const { return m_listening; }
    int connections() const;
    bool readOnly() const { return m_context.readOnly; }
    void setReadOnly(bool on);
    QString lastAction() const { return m_lastAction; }
    QString socketName() const { return m_name; }
    Q_INVOKABLE void setUiRegistry(QObject *registry);
    Q_INVOKABLE void answer(bool yes);
    Q_INVOKABLE QVariantMap run(const QString &id, const QVariantMap &args = {});
    Q_INVOKABLE int startJob(const QString &kind, const QVariantMap &args = {});
    Q_INVOKABLE QVariantMap jobStatus(int id) const;
    Q_INVOKABLE bool cancelJob(int id);
    agent::Context &context() { return m_context; }
signals:
    void changed(); void confirmRequested(const QString &question); void confirmExpired(); void answered(); void acted(const QString &text);
private:
    void ask(const QString &question, const std::function<void(bool)> &answered); agent::Context m_context;
    McpServer *m_server = nullptr; mcp::LocalTransport *m_transport = nullptr;
    QPointer<QObject> m_registry;
    QString m_name;
    QString m_lastAction;
    bool m_listening = false;
    std::function<void(bool)> m_pending;
    QTimer *m_expiry = nullptr;
};

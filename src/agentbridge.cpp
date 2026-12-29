#include "agentbridge.h"
#include "agentjobs.h"

#include "mcpserver.h"

#include <QJSValue>
#include <QJsonArray>
#include <QTimer>
#include <QVariant>

AgentBridge::AgentBridge(const agent::Context &context, QObject *parent) : QObject(parent), m_context(context)
{
    m_context.headless = false;
    m_context.revealPlayhead = [this] { emit revealPlayheadRequested(); };
    // Destructive tools ask in the dialog without waiting: the request
    // finishes (and its response goes out) when I answer.
    m_context.ask = [this](const QString &question, const std::function<void(bool)> &answered) { ask(question, answered); };
    m_expiry = new QTimer(this);
    m_expiry->setSingleShot(true);
    connect(m_expiry, &QTimer::timeout, this, [this] {
        // Unanswered in time counts as no: the dialog is told, so it closes
        // instead of taking an Allow that no longer reaches anything.
        const auto pending = std::exchange(m_pending, nullptr);
        if (!pending)
            return;
        emit confirmExpired();
        pending(false);
    });
    m_context.runUiCommand = [this](const QString &id) {
        if (!m_registry)
            return false;
        QVariant enabled;
        QMetaObject::invokeMethod(m_registry, "enabled", Q_RETURN_ARG(QVariant, enabled), Q_ARG(QVariant, id));
        QVariant label;
        QMetaObject::invokeMethod(m_registry, "label", Q_RETURN_ARG(QVariant, label), Q_ARG(QVariant, id));
        if (!enabled.toBool() || label.toString() == id)
            return false;
        QMetaObject::invokeMethod(m_registry, "run", Q_ARG(QVariant, id));
        return true;
    };
    m_context.uiCommands = [this] {
        QJsonArray out;
        if (!m_registry)
            return out;
        const QVariantList list = m_registry->property("list").value<QJSValue>().toVariant().toList();
        for (const QVariant &v : list) {
            const QVariantMap c = v.toMap();
            out.append(QJsonObject{{"id", c.value("id").toString()}, {"label", c.value("label").toString()},
                                   {"category", c.value("category").toString()}});
        }
        return out;
    };
    m_server = new McpServer(&m_context, this);
    // Coalesce bursty agent toast updates so rapid CLI/MCP calls never flood
    // QML with toast animations or starve the UI thread.
    auto *toastTimer = new QTimer(this);
    toastTimer->setSingleShot(true);
    toastTimer->setInterval(120);
    auto pendingToast = std::make_shared<QString>();
    connect(toastTimer, &QTimer::timeout, this, [this, pendingToast] {
        if (!pendingToast->isEmpty()) {
            const QString msg = std::exchange(*pendingToast, QString());
            emit acted(msg);
        }
    });
    connect(m_server, &McpServer::toolCalled, this, [this, toastTimer, pendingToast](const QString &name, bool ok, const QString &undoText) {
        m_lastAction = ok ? undoText : QString();
        emit changed();
        if (ok && !undoText.isEmpty() && name != "edit_undo" && name != "edit_redo") {
            *pendingToast = undoText;
            toastTimer->start();
        }
    });
    m_transport = new mcp::LocalTransport(m_server, this);
    connect(m_transport, &mcp::LocalTransport::connectionsChanged, this, &AgentBridge::changed);
    m_name = qEnvironmentVariable("A1EDIT_AGENT_SOCKET", mcp::LocalTransport::defaultName());
    // A second window leaves the socket to the first.
    m_listening = qEnvironmentVariable("A1EDIT_AGENT") != "off" && m_transport->listen(m_name);
}

AgentBridge::~AgentBridge() = default;

int AgentBridge::connections() const
{
    return m_transport ? m_transport->connections() : 0;
}

void AgentBridge::setReadOnly(bool on)
{
    if (m_context.readOnly == on)
        return;
    m_context.readOnly = on;
    emit changed();
}

void AgentBridge::setUiRegistry(QObject *registry)
{
    m_registry = registry;
}

void AgentBridge::setRevealPlayhead(std::function<void()> fn)
{
    m_context.revealPlayhead = std::move(fn);
}

void AgentBridge::answer(bool yes)
{
    m_expiry->stop();
    const auto pending = std::exchange(m_pending, nullptr);
    emit answered();
    if (pending)
        pending(yes);
}

void AgentBridge::ask(const QString &question, const std::function<void(bool)> &answered)
{
    // One question at a time (the server runs one tool at a time); a new
    // one replaces an open one, which counts as no.
    if (const auto previous = std::exchange(m_pending, nullptr))
        previous(false);
    m_pending = answered;
    // Two minutes unanswered counts as no.
    m_expiry->start(120000);
    emit confirmRequested(question);
}

int AgentBridge::startJob(const QString &kind, const QVariantMap &args)
{
    agent::Context context = m_context;
    context.readOnly = false; // my own click, as run()
    QString error;
    const int id = jobs::start(context, kind, QJsonObject::fromVariantMap(args), &error);
    if (id == 0)
        emit acted(error);
    return id;
}

QVariantMap AgentBridge::jobStatus(int id) const
{
    return jobs::status(id).toVariantMap();
}

bool AgentBridge::cancelJob(int id)
{
    return jobs::cancel(id);
}

QVariantMap AgentBridge::run(const QString &id, const QVariantMap &args)
{
    // My own click, not an agent's: no confirm dialog, no read-only gate.
    agent::Context context = m_context;
    context.readOnly = false;
    context.confirm = [](const QString &) { return true; };
    context.ask = nullptr;
    const agent::Command *command = agent::Registry::instance().find(id);
    agent::Options options;
    if (command)
        options.undoLabel = command->title;
    const agent::Outcome o = agent::Registry::instance().call(context, id, QJsonObject::fromVariantMap(args), options);
    return {{"ok", o.ok}, {"result", o.value.toVariant()}, {"error", o.error}, {"changed", o.changed}};
}

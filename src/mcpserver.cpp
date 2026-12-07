#include "mcpserver.h"
#include <QUrl>

#include "timeline.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUndoStack>
#include <QUuid>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace {

QByteArray compact(const QJsonObject &o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QString idKey(const QJsonValue &id)
{
    return id.isString() ? "s:" + id.toString() : "n:" + QString::number(id.toDouble(), 'g', 17);
}

} // namespace

McpServer::McpServer(agent::Context *context, QObject *parent) : QObject(parent), m_context(context)
{
    instructions = QStringLiteral(
        "A1Edit is a video editor. Start with project_info and sequence_get (frames are sequence frames; fps is in the "
        "result). Edit with the clip_*, effect_*, keyframe_add, caption_add, marker_add and range_delete tools; each call "
        "is one undo step named \"Agent: ...\", and edit_undo takes it back. Pass \"dryRun\": true to any editing tool to "
        "see the diff without applying it. Look at the result with frame_render or frame_contact_sheet, hear it with "
        "audio_summary. Speech: transcript_get gives indexed words, transcript_cut removes words by index, "
        "transcript_fillers / transcript_takes / audio_silences find what to cut. commands_list shows every other "
        "command (the app's own methods) and command_run runs one.");
}

QStringList McpServer::supportedVersions()
{
    return {"2025-06-18", "2025-03-26", "2024-11-05"};
}

QJsonObject McpServer::error(const QJsonValue &id, int code, const QString &message)
{
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", message}}}};
}

void McpServer::handleText(const QByteArray &text, const Send &send)
{
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(text, &parse);
    if (parse.error != QJsonParseError::NoError) {
        send(error(QJsonValue::Null, -32700, "parse error: " + parse.errorString()));
        return;
    }
    if (doc.isArray()) {
        // JSON-RPC: an empty batch, or a member that isn't an object, is an
        // Invalid Request each (they were dropped without a reply).
        if (doc.array().isEmpty()) {
            send(error(QJsonValue::Null, -32600, "invalid request: empty batch"));
            return;
        }
        for (const QJsonValue v : doc.array()) {
            if (!v.isObject())
                send(error(QJsonValue::Null, -32600, "invalid request: a batch member is not an object"));
            else
                handle(v.toObject(), send);
        }
        return;
    }
    if (!doc.isObject()) {
        send(error(QJsonValue::Null, -32600, "invalid request"));
        return;
    }
    handle(doc.object(), send);
}

void McpServer::handle(const QJsonObject &message, const Send &send)
{
    const QString method = message.value("method").toString();
    // A cancel or a ping is answered even while a tool runs.
    if (method == "notifications/cancelled") {
        m_cancelled.insert(idKey(message.value("params").toObject().value("requestId")), true);
        return;
    }
    if (method == "ping" && message.contains("id")) {
        send({{"jsonrpc", "2.0"}, {"id", message.value("id")}, {"result", QJsonObject()}});
        return;
    }
    m_waiting.append({message, send});
    pump();
}

void McpServer::pump()
{
    // A loop, not recursion: requests that finish at once are answered in
    // turn here; one that waits picks the queue up again when it's done.
    if (m_pumping)
        return;
    m_pumping = true;
    while (!m_busy && !m_waiting.isEmpty()) {
        const auto next = m_waiting.takeFirst();
        m_busy = true;
        QPointer<McpServer> self(this);
        dispatch(next.first, next.second, [self] {
            if (!self)
                return;
            self->m_busy = false;
            self->pump();
        });
        if (!self)
            return;
    }
    m_pumping = false;
}

void McpServer::dispatch(const QJsonObject &message, const Send &send, const std::function<void()> &done)
{
    bool later = false; // a tool call answers (and calls done) itself
    const auto finish = qScopeGuard([&] {
        if (!later)
            done();
    });
    const QJsonValue id = message.value("id");
    const bool request = message.contains("id") && message.contains("method");
    const QString method = message.value("method").toString();
    const QJsonObject params = message.value("params").toObject();
    if (!message.contains("method"))
        return; // a response to something this server never asks
    if (message.value("jsonrpc").toString() != "2.0") {
        if (request)
            send(error(id, -32600, "jsonrpc must be \"2.0\""));
        return;
    }
    auto reply = [&](const QJsonObject &result) {
        if (request)
            send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
    };

    if (method == "initialize") {
        const QString asked = params.value("protocolVersion").toString();
        const QString version = supportedVersions().contains(asked) ? asked : supportedVersions().first();
        reply({{"protocolVersion", version},
               {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
               {"serverInfo", QJsonObject{{"name", "a1edit"}, {"title", "A1Edit"},
                                          {"version", QCoreApplication::applicationVersion()}}},
               {"instructions", instructions}});
        return;
    }
    if (method.startsWith("notifications/"))
        return;
    if (method == "tools/list") {
        QJsonArray tools;
        for (const agent::Command &c : agent::Registry::instance().commandsFor(*m_context))
            if (!(c.flags & agent::Hidden) && !(m_context->readOnly && (c.flags & (agent::Edits | agent::Destructive))))
                tools.append(agent::Registry::toolEntry(c));
        reply({{"tools", tools}});
        return;
    }
    if (method == "tools/call") {
        later = true;
        callTool(params, id, send, [request, id, send, done](const QJsonObject &result) {
            if (request) {
                if (result.contains("error") && result.value("error").isObject())
                    send({{"jsonrpc", "2.0"}, {"id", id}, {"error", result.value("error")}});
                else
                    send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
            }
            done();
        });
        return;
    }
    if (method == "logging/setLevel") {
        reply({});
        return;
    }
    if (method == "resources/list" || method == "prompts/list" || method == "resources/templates/list") {
        const QString key = method.startsWith("prompts") ? "prompts" : method.contains("templates") ? "resourceTemplates" : "resources";
        reply({{key, QJsonArray()}});
        return;
    }
    if (request)
        send(error(id, -32601, "method not found: " + method));
}

void McpServer::callTool(const QJsonObject &params, const QJsonValue &id, const Send &send,
                         const std::function<void(const QJsonObject &result)> &done)
{
    const QString name = params.value("name").toString();
    agent::Command storage;
    const agent::Command *command = agent::Registry::instance().findFor(*m_context, name, &storage);
    if (!command)
        return done({{"error", QJsonObject{{"code", -32602}, {"message", "unknown tool: " + name}}}});
    const QJsonObject meta = params.value("_meta").toObject();
    const QJsonValue token = meta.value("progressToken");
    const QString key = idKey(id);
    // Cancelled while it waited its turn: not run at all (the cancel was
    // erased here before, and the call went ahead).
    if (m_cancelled.take(key))
        return done({{"error", QJsonObject{{"code", -32800}, {"message", "request cancelled"}}}});
    QPointer<McpServer> self(this);
    // Called from the command's progress ticks while it runs; a cancel
    // arrives through handle() meanwhile (the event loop is never blocked).
    auto lastSent = std::make_shared<double>(-1);
    auto progress = [self, token, key, send, lastSent](double value, const QString &text) {
        if (!token.isUndefined() && !token.isNull() && std::abs(value - *lastSent) >= 0.01) {
            *lastSent = value;
            QJsonObject p{{"progressToken", token}, {"progress", std::round(value * 1000) / 10}, {"total", 100}};
            if (!text.isEmpty())
                p.insert("message", text);
            send({{"jsonrpc", "2.0"}, {"method", "notifications/progress"}, {"params", p}});
        }
        return self && !self->m_cancelled.value(key);
    };
    agent::Options options;
    options.undoLabel = meta.value("a1edit/undoLabel").toString();
    const bool edits = command->flags & (agent::Edits | agent::Destructive);
    const bool dry = params.value("arguments").toObject().value("dryRun").toBool();
    agent::Registry::instance().callAsync(*m_context, name, params.value("arguments").toObject(), options, progress,
                                          [self, key, name, edits, dry, done](const agent::Outcome &o) {
        if (!self)
            return;
        McpServer *server = self.data();
        server->m_cancelled.remove(key);
        QJsonObject payload;
        QJsonArray content;
        if (o.ok) {
            payload.insert("result", o.value);
            if (edits) {
                payload.insert("changed", o.changed);
                if (dry)
                    payload.insert("dryRun", true);
                QJsonArray diff = o.diff;
                if (diff.size() > 200) {
                    payload.insert("diffTruncated", int(diff.size()));
                    while (diff.size() > 200)
                        diff.removeLast();
                }
                payload.insert("diff", diff);
                if (o.changed && !dry && server->m_context->timeline)
                    payload.insert("undo", server->m_context->timeline->undoStack()->undoText());
            }
            content.append(QJsonObject{{"type", "text"}, {"text", QString::fromUtf8(compact(payload))}});
            for (const QJsonValue v : o.content)
                content.append(v);
            if (o.changed && server->afterEdit)
                server->afterEdit();
        } else {
            content.append(QJsonObject{{"type", "text"}, {"text", o.error}});
        }
        emit server->toolCalled(name, o.ok, server->m_context->timeline ? server->m_context->timeline->undoStack()->undoText() : QString());
        QJsonObject result{{"content", content}, {"isError", !o.ok}};
        if (o.ok)
            result.insert("structuredContent", payload);
        done(result);
    });
}

namespace mcp {

// ---- stdio --------------------------------------------------------------------------

namespace {

void writeLine(const QByteArray &bytes)
{
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

// Lines from stdin on a thread of their own, handed to the main thread,
// so the event loop (and long tools' progress) keeps running.
void readStdin(QObject *receiver, const std::function<void(const QByteArray &)> &onLine)
{
    std::thread([receiver, onLine] {
        std::string line;
        while (std::getline(std::cin, line)) {
            const QByteArray bytes = QByteArray::fromStdString(line).trimmed();
            if (!bytes.isEmpty())
                QMetaObject::invokeMethod(receiver, [onLine, bytes] { onLine(bytes); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(receiver, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
    }).detach();
}

} // namespace

int serveStdio(McpServer *server)
{
    readStdin(server, [server](const QByteArray &line) {
        server->handleText(line, [](const QJsonObject &o) { writeLine(compact(o)); });
    });
    return QCoreApplication::exec();
}

// ---- HTTP ---------------------------------------------------------------------------

HttpTransport::HttpTransport(const Deliver &deliver, const QString &token, QObject *parent)
    : QObject(parent), m_deliver(deliver), m_token(token), m_tcp(new QTcpServer(this))
{
    connect(m_tcp, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_tcp->nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                m_buffers.remove(socket);
                socket->deleteLater();
            });
        }
    });
}

bool HttpTransport::listen(quint16 port)
{
    // Localhost only: the token keeps out other users of this machine, the
    // address keeps out every other machine.
    return m_tcp->listen(QHostAddress::LocalHost, port);
}

quint16 HttpTransport::port() const
{
    return m_tcp->serverPort();
}

void HttpTransport::respond(QTcpSocket *socket, int status, const QByteArray &body, const QByteArray &type,
                            const QList<QPair<QByteArray, QByteArray>> &headers)
{
    static const QHash<int, QByteArray> reasons{{200, "OK"}, {202, "Accepted"}, {400, "Bad Request"}, {401, "Unauthorized"},
                                                {403, "Forbidden"}, {404, "Not Found"}, {405, "Method Not Allowed"},
                                                {413, "Payload Too Large"}};
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " " + reasons.value(status, "Error") + "\r\n";
    if (!body.isEmpty())
        out += "Content-Type: " + type + "\r\n";
    out += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    for (const auto &h : headers)
        out += h.first + ": " + h.second + "\r\n";
    out += "\r\n" + body;
    socket->write(out);
}

void HttpTransport::read(QTcpSocket *socket)
{
    m_buffers[socket] += socket->readAll();
    // Delivering a request runs the tool, which can pump events: the socket
    // can disconnect (dropping its buffer) and other clients can add theirs
    // (rehashing m_buffers). So the buffer is looked up afresh each round
    // and never held across a delivery.
    const QPointer<QTcpSocket> alive(socket);
    for (;;) {
        if (!alive)
            return;
        const auto found = m_buffers.find(socket);
        if (found == m_buffers.end())
            return;
        QByteArray &buffer = found.value();
        const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            if (buffer.size() > 65536)
                socket->abort();
            return;
        }
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
        QHash<QByteArray, QByteArray> headers;
        for (int i = 1; i < lines.size(); ++i) {
            const qsizetype colon = lines[i].indexOf(':');
            if (colon > 0)
                headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
        }
        bool lengthOk = true;
        const qint64 length = headers.value("content-length", "0").toLongLong(&lengthOk);
        if (!lengthOk || length < 0) {
            respond(socket, 400, "{\"error\":\"bad Content-Length\"}");
            socket->disconnectFromHost();
            return;
        }
        if (length > 64 * 1024 * 1024) {
            respond(socket, 413, {});
            socket->disconnectFromHost();
            return;
        }
        if (buffer.size() < headerEnd + 4 + length)
            return; // the body is still coming
        const QByteArray body = buffer.mid(headerEnd + 4, length);
        buffer.remove(0, headerEnd + 4 + length);
        const QByteArray method = requestLine.value(0), path = requestLine.value(1).split('?').value(0);

        // DNS rebinding: a page in a browser could reach localhost; only
        // local origins (or none, from a program) get in.
        // The host itself must be local: a prefix test let
        // "http://localhost.attacker.com" through.
        const QByteArray origin = headers.value("origin");
        const QString originHost = QUrl(QString::fromUtf8(origin)).host();
        const bool localOrigin = originHost == QLatin1String("localhost") || originHost == QLatin1String("127.0.0.1")
                                 || originHost == QLatin1String("::1");
        if (!origin.isEmpty() && !localOrigin) {
            respond(socket, 403, "{\"error\":\"origin not allowed\"}");
            continue;
        }
        if (path != "/mcp" && path != "/") {
            respond(socket, 404, "{\"error\":\"the endpoint is /mcp\"}");
            continue;
        }
        if (headers.value("authorization") != "Bearer " + m_token.toUtf8()) {
            respond(socket, 401, "{\"error\":\"a bearer token is required\"}", "application/json",
                    {{"WWW-Authenticate", "Bearer realm=\"a1edit\""}});
            continue;
        }
        if (method == "DELETE") {
            m_session.clear();
            respond(socket, 200, {});
            continue;
        }
        if (method != "POST") {
            respond(socket, 405, {}, "application/json", {{"Allow", "POST, DELETE"}});
            continue;
        }
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            respond(socket, 400, QJsonDocument(McpServer::error(QJsonValue::Null, -32700, "parse error: " + parseError.errorString())).toJson(QJsonDocument::Compact));
            continue;
        }
        const QJsonArray messages = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
        QSet<QString> pending;
        bool initialize = false, wantsProgress = false;
        for (const QJsonValue v : messages) {
            const QJsonObject m = v.toObject();
            if (m.contains("id") && m.contains("method")) {
                pending.insert(idKey(m.value("id")));
                initialize |= m.value("method").toString() == "initialize";
                wantsProgress |= m.value("params").toObject().value("_meta").toObject().contains("progressToken");
            }
        }
        const QByteArray session = headers.value("mcp-session-id");
        if (!initialize && !m_session.isEmpty() && !session.isEmpty() && session != m_session.toUtf8()) {
            respond(socket, 404, "{\"error\":\"unknown session\"}");
            continue;
        }
        if (initialize)
            m_session = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QList<QPair<QByteArray, QByteArray>> extra;
        if (!m_session.isEmpty())
            extra.append({"Mcp-Session-Id", m_session.toUtf8()});
        if (pending.isEmpty()) {
            // Notifications and responses only: accepted, nothing to say.
            m_deliver(body, [](const QJsonObject &) {});
            if (!alive)
                return;
            respond(socket, 202, {}, "application/json", extra);
            continue;
        }
        // Progress streams as server-sent events when the client takes
        // them; otherwise the answer comes as one JSON body.
        const bool stream = wantsProgress && headers.value("accept").contains("text/event-stream");
        struct State {
            QSet<QString> pending;
            QJsonArray responses;
            bool done = false;
        };
        auto state = std::make_shared<State>();
        state->pending = pending;
        QPointer<QTcpSocket> target(socket);
        const bool batch = doc.isArray();
        if (stream) {
            QByteArray head = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\nConnection: close\r\n";
            for (const auto &h : extra)
                head += h.first + ": " + h.second + "\r\n";
            target->write(head + "\r\n");
        }
        m_deliver(body, [this, state, target, stream, batch, extra](const QJsonObject &message) {
            if (state->done || !target)
                return;
            const bool isResponse = message.contains("id") && !message.contains("method");
            if (isResponse && !state->pending.contains(idKey(message.value("id"))))
                return; // another request's answer
            if (stream) {
                target->write("event: message\ndata: " + compact(message) + "\n\n");
                target->flush();
            }
            if (!isResponse)
                return;
            state->pending.remove(idKey(message.value("id")));
            state->responses.append(message);
            if (!state->pending.isEmpty())
                return;
            state->done = true;
            if (stream) {
                target->disconnectFromHost();
            } else {
                const QByteArray out = batch ? QJsonDocument(state->responses).toJson(QJsonDocument::Compact)
                                             : compact(state->responses.first().toObject());
                respond(target, 200, out, "application/json", extra);
            }
        });
    }
}

// ---- Local socket (attach mode) ----------------------------------------------------

LocalTransport::LocalTransport(McpServer *server, QObject *parent)
    : QObject(parent), m_server(server), m_local(new QLocalServer(this))
{
    // Only this user's processes can connect.
    m_local->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_local, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_local->nextPendingConnection()) {
            m_sockets.append(socket);
            emit connectionsChanged();
            QPointer<QLocalSocket> guarded(socket);
            connect(socket, &QLocalSocket::readyRead, this, [this, guarded] {
                while (guarded && guarded->canReadLine()) {
                    const QByteArray line = guarded->readLine().trimmed();
                    if (line.isEmpty())
                        continue;
                    m_server->handleText(line, [guarded](const QJsonObject &o) {
                        if (guarded) {
                            guarded->write(compact(o) + "\n");
                            guarded->flush();
                        }
                    });
                }
            });
            connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                m_sockets.removeAll(socket);
                socket->deleteLater();
                emit connectionsChanged();
            });
        }
    });
}

QString LocalTransport::defaultName()
{
    QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    user.remove(QRegularExpression("[^A-Za-z0-9_.-]"));
    return "a1edit-agent-" + (user.isEmpty() ? QStringLiteral("default") : user);
}

bool LocalTransport::listen(const QString &name)
{
    // A socket file left by a crashed instance would block the name.
    QLocalSocket probe;
    probe.connectToServer(name);
    if (probe.waitForConnected(200))
        return false; // another window already serves it
    QLocalServer::removeServer(name);
    return m_local->listen(name);
}

int relayStdio(const QString &name)
{
    auto *socket = new QLocalSocket(qApp);
    socket->connectToServer(name);
    if (!socket->waitForConnected(2000)) {
        std::fprintf(stderr, "a1edit: no A1Edit window is listening (%s). Open A1Edit first.\n", qPrintable(name));
        return 1;
    }
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket] {
        while (socket->canReadLine())
            if (const QByteArray line = socket->readLine().trimmed(); !line.isEmpty())
                writeLine(line);
    });
    QObject::connect(socket, &QLocalSocket::disconnected, qApp, [] { QCoreApplication::exit(0); });
    readStdin(socket, [socket](const QByteArray &line) {
        socket->write(line + "\n");
        socket->flush();
    });
    return QCoreApplication::exec();
}

HttpTransport::Deliver relayTo(QLocalSocket *socket)
{
    // Requests in flight under ids of the relay's own: two HTTP clients
    // both using id 1 overwrote each other's answer slot (one hung), and
    // progress went to everyone. Ids and progress tokens are swapped for
    // unique ones on the way in and back on the way out.
    struct Pending {
        QJsonValue id;
        QJsonValue token;
        McpServer::Send send;
    };
    struct Relay {
        quint64 next = 0;
        QHash<QString, Pending> waiting;  // by the relay id ("r12")
        QHash<QString, QString> byToken;  // relay token -> relay id
    };
    auto relay = std::make_shared<Relay>();
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, relay] {
        while (socket->canReadLine()) {
            QJsonObject message = QJsonDocument::fromJson(socket->readLine()).object();
            if (message.contains("id") && !message.contains("method")) {
                const QString key = message.value("id").toString();
                if (relay->waiting.contains(key)) {
                    const Pending p = relay->waiting.take(key);
                    if (!p.token.isUndefined())
                        relay->byToken.remove("t" + key.mid(1));
                    message.insert("id", p.id);
                    p.send(message);
                }
                continue;
            }
            QJsonObject params = message.value("params").toObject();
            const QString token = params.value("progressToken").toString();
            if (!token.isEmpty() && relay->byToken.contains(token)) {
                const QString key = relay->byToken.value(token);
                const Pending p = relay->waiting.value(key);
                params.insert("progressToken", p.token);
                message.insert("params", params);
                p.send(message);
                continue;
            }
            for (const Pending &p : std::as_const(relay->waiting))
                p.send(message);
        }
    });
    return [socket, relay](const QByteArray &body, const McpServer::Send &send) {
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        for (const QJsonValue v : doc.isArray() ? doc.array() : QJsonArray{doc.object()}) {
            QJsonObject m = v.toObject();
            if (m.contains("id") && m.contains("method")) {
                const quint64 n = ++relay->next;
                const QString key = QStringLiteral("r%1").arg(n);
                Pending pending{m.value("id"), QJsonValue(QJsonValue::Undefined), send};
                QJsonObject params = m.value("params").toObject();
                QJsonObject meta = params.value("_meta").toObject();
                if (meta.contains("progressToken")) {
                    pending.token = meta.value("progressToken");
                    const QString token = QStringLiteral("t%1").arg(n);
                    relay->byToken.insert(token, key);
                    meta.insert("progressToken", token);
                    params.insert("_meta", meta);
                    m.insert("params", params);
                }
                relay->waiting.insert(key, pending);
                m.insert("id", key);
            } else if (m.value("method").toString() == "notifications/cancelled") {
                // The client's own id, back to the relay's.
                QJsonObject params = m.value("params").toObject();
                const QJsonValue original = params.value("requestId");
                for (auto it = relay->waiting.cbegin(); it != relay->waiting.cend(); ++it)
                    if (it->id == original) {
                        params.insert("requestId", it.key());
                        m.insert("params", params);
                        break;
                    }
            }
            socket->write(compact(m) + "\n");
        }
        socket->flush();
    };
}

} // namespace mcp

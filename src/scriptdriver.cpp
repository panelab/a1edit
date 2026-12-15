#include "scriptdriver.h"
#include <QDateTime>
#include <QJSValue>
#include <QCoreApplication>
#include <QJsonObject>
#include <QGuiApplication>
#include <QJsonValue>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QTextStream>
#include <QWheelEvent>
#include <QTimer>
#include <qpa/qwindowsysteminterface.h>
ScriptDriver::ScriptDriver(QQuickWindow *window, QQmlEngine *engine, const QJsonArray &steps, QObject *parent)
    : QObject(parent), m_window(window), m_engine(engine), m_steps(steps) {
}

void ScriptDriver::start() { m_window->requestActivate(); QTimer::singleShot(1200, this, &ScriptDriver::next); }

void ScriptDriver::mouse(QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
    const QPointF global = m_window->mapToGlobal(at);
    QWindow *target = m_window;
    if (QWindow *modal = QGuiApplication::modalWindow(); modal && modal != m_window && modal->geometry().contains(global.toPoint()))
        target = modal;
    else
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (w != m_window && w->isVisible() && w->transientParent() == m_window && w->geometry().contains(global.toPoint())) target = w;
    const QPointF local = target->mapFromGlobal(global);
    QMouseEvent event(type, local, local, global, button, buttons, modifiers);
    QCoreApplication::sendEvent(target, &event);
}

QWindow *ScriptDriver::keyWindow() const {
    if (QWindow *modal = QGuiApplication::modalWindow(); modal && modal->isVisible()) return modal;
    return m_window;
}

void ScriptDriver::next() {
    if (!m_window) return;
    if (m_index >= m_steps.size()) {
        QTextStream(stdout) << (m_failures ? "script: FAILED\n" : "script: ok\n") << Qt::flush;
        QCoreApplication::exit(m_failures ? 1 : 0);
        return;
    }
    QJsonObject step = m_steps[m_index++].toObject();
    int delay = 60;
    for (const QString &name : {QStringLiteral("click"), QStringLiteral("doubleClick"), QStringLiteral("drag"), QStringLiteral("wheel"), QStringLiteral("press"), QStringLiteral("move"), QStringLiteral("release"), QStringLiteral("hover"), QStringLiteral("queue")})
        if (step.value(name).isString()) {
            QQmlContext *context = m_engine->contextForObject(m_window) ? m_engine->contextForObject(m_window) : m_engine->rootContext();
            QQmlExpression expression(context, m_window, step.value(name).toString());
            const QVariant result = expression.evaluate();
            step.insert(name, QJsonValue::fromVariant(result.value<QJSValue>().isArray() ? result.value<QJSValue>().toVariant() : result).toArray());
        }
    QTextStream out(stdout);
    if (step.contains("click")) {
        const QJsonArray a = step.value("click").toArray();
        const QPointF at(a.at(0).toDouble(), a.at(1).toDouble());
        const Qt::MouseButton button = a.at(2).toString() == "right" ? Qt::RightButton : Qt::LeftButton;
        Qt::KeyboardModifiers mods;
        for (const QString &name : a.at(3).toString().split('+', Qt::SkipEmptyParts))
            mods |= name == "ctrl" ? Qt::ControlModifier : name == "shift" ? Qt::ShiftModifier
                  : name == "alt" ? Qt::AltModifier : Qt::NoModifier;
        mouse(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton, mods); mouse(QEvent::MouseButtonPress, at, button, button, mods);
        mouse(QEvent::MouseButtonRelease, at, button, Qt::NoButton, mods);
    } else if (step.contains("hover")) {
        const QJsonArray a = step.value("hover").toArray();
        mouse(QEvent::MouseMove, QPointF(a.at(0).toDouble(), a.at(1).toDouble()), Qt::NoButton, Qt::NoButton); delay = step.value("wait").toInt(16);
    } else if (step.contains("press") || step.contains("move") || step.contains("release")) {
        const QString kind = step.contains("press") ? "press" : step.contains("move") ? "move" : "release";
        const QJsonArray a = step.value(kind).toArray();
        const QPointF at(a.at(0).toDouble(), a.at(1).toDouble());
        Qt::KeyboardModifiers mods;
        for (const QString &name : a.at(3).toString().split('+', Qt::SkipEmptyParts))
            mods |= name == "ctrl" ? Qt::ControlModifier : name == "shift" ? Qt::ShiftModifier
                  : name == "alt" ? Qt::AltModifier : Qt::NoModifier;
        if (kind == "press") {
            mouse(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton, mods); mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, mods);
        } else if (kind == "move") {
            mouse(QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton, mods);
        } else { mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, mods); }
        delay = step.value("wait").toInt(16);
    } else if (step.contains("queue")) {
        for (const QJsonValue &value : step.value("queue").toArray()) {
            const QJsonArray a = value.toArray();
            const QPointF at(a.at(0).toDouble(), a.at(1).toDouble());
            const QString kind = a.at(2).toString(QStringLiteral("move"));
            const QEvent::Type type = kind == "press" ? QEvent::MouseButtonPress
                                    : kind == "release" ? QEvent::MouseButtonRelease : QEvent::MouseMove;
            const Qt::MouseButtons held = kind == "release" || kind == "hover" ? Qt::NoButton : Qt::LeftButton;
            QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::AsynchronousDelivery>(
                m_window, at, m_window->mapToGlobal(at), held, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type);
        }
        delay = step.value("wait").toInt(16);
    } else if (step.contains("doubleClick")) {
        const QJsonArray a = step.value("doubleClick").toArray();
        const QPointF at(a.at(0).toDouble(), a.at(1).toDouble());
        mouse(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton); mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton); mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton); mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    } else if (step.contains("wheel")) {
        const QJsonArray a = step.value("wheel").toArray();
        const QPointF at(a.at(0).toDouble(), a.at(1).toDouble());
        const QPoint delta(a.at(3).toInt(), a.at(2).toInt());
        const bool pixel = a.at(4).toString() == "pixel";
        const Qt::KeyboardModifiers mods = a.at(5).toString() == "ctrl" ? Qt::ControlModifier
                                         : a.at(5).toString() == "shift" ? Qt::ShiftModifier
                                         : a.at(5).toString() == "alt" ? Qt::AltModifier : Qt::NoModifier;
        mouse(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton, mods);
        const auto send = [&](QPoint pixels, QPoint angle, Qt::ScrollPhase phase) {
            QWheelEvent event(at, m_window->mapToGlobal(at), pixels, angle, Qt::NoButton, mods, phase, false);
            QCoreApplication::sendEvent(m_window, &event);
        };
        if (pixel) {
            send({}, {}, Qt::ScrollBegin); send(delta, delta, Qt::ScrollUpdate); send({}, {}, Qt::ScrollEnd);
        } else { send({}, delta, Qt::NoScrollPhase); }
        delay = step.value("wait").toInt(250);
    } else if (step.contains("drag")) {
        const QJsonArray a = step.value("drag").toArray();
        const QPointF from(a.at(0).toDouble(), a.at(1).toDouble()), to(a.at(2).toDouble(), a.at(3).toDouble());
        Qt::KeyboardModifiers mods;
        for (const QString &name : a.at(4).toString().split('+', Qt::SkipEmptyParts))
            mods |= name == "ctrl" ? Qt::ControlModifier : name == "shift" ? Qt::ShiftModifier
                  : name == "alt" ? Qt::AltModifier : Qt::NoModifier;
        mouse(QEvent::MouseMove, from, Qt::NoButton, Qt::NoButton, mods); mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, mods);
        for (int i = 1; i <= 12; ++i) mouse(QEvent::MouseMove, from + (to - from) * (i / 12.0), Qt::NoButton, Qt::LeftButton, mods);
        if (const QString held = a.at(5).toString(); !held.isEmpty()) { QCoreApplication::processEvents(); m_window->grabWindow().save(held); }
        mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, mods);
    } else if (step.contains("key") || step.contains("keyDown") || step.contains("keyUp")) {
        const bool down = !step.contains("keyUp"), up = !step.contains("keyDown");
        const QKeySequence sequence(step.value(step.contains("key") ? "key" : down ? "keyDown" : "keyUp").toString());
        if (!sequence.isEmpty()) {
            const QKeyCombination combo = sequence[0];
            if (QWindow *target = keyWindow(); QGuiApplication::focusWindow() != target) { target->requestActivate(); QCoreApplication::processEvents(); }
            const QString name = QKeySequence(combo.key()).toString();
            QString text = (combo.keyboardModifiers() & ~Qt::ShiftModifier) || name.size() != 1 ? QString()
                         : (combo.keyboardModifiers() & Qt::ShiftModifier ? name : name.toLower());
            if (combo.key() == Qt::Key_Space && !(combo.keyboardModifiers() & ~Qt::ShiftModifier)) text = QStringLiteral(" ");
            if (down) {
                const bool taken = QWindowSystemInterface::handleShortcutEvent(keyWindow(), 0, combo.key(), combo.keyboardModifiers(), 0, 0, 0, text, false, 1);
                if (!taken)
                    QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
                        keyWindow(), QEvent::KeyPress, combo.key(), combo.keyboardModifiers(), text);
            }
            const int hold = step.value("hold").toInt();
            if (hold > 0) {
                const int key = combo.key();
                const Qt::KeyboardModifiers mods = combo.keyboardModifiers();
                QTimer::singleShot(hold, this, [this, key, mods, text] {
                    QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(keyWindow(), QEvent::KeyRelease, key, mods, text);
                });
                delay = hold + 60;
            } else if (up) {
                QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
                    keyWindow(), QEvent::KeyRelease, combo.key(), combo.keyboardModifiers(), text);
            }
        }
    } else if (step.contains("wait")) {
        delay = step.value("wait").toInt();
        if (step.contains("until")) { pollUntil(step.value("until").toString(), QDateTime::currentMSecsSinceEpoch() + delay); return; }
    } else if (step.contains("shot")) {
        m_window->grabWindow().save(step.value("shot").toString());
    } else if (step.contains("run") || step.contains("check") || step.contains("eval")) {
        const bool check = step.contains("check");
        const QString code = step.contains("run") ? QString("commands.run(\"%1\")").arg(step.value("run").toString())
                           : step.value(check ? "check" : "eval").toString();
        QQmlContext *context = m_engine->contextForObject(m_window) ? m_engine->contextForObject(m_window) : m_engine->rootContext();
        QQmlExpression expression(context, m_window, code);
        const QVariant result = expression.evaluate();
        if (expression.hasError()) {
            out << "script: error in " << code << ": " << expression.error().toString() << "\n"; ++m_failures;
        } else if (check) {
            const bool ok = result.toBool();
            out << (ok ? "  pass  " : "  FAIL  ") << code << (step.contains("note") ? "  (" + step.value("note").toString() + ")" : QString()) << "\n";
            if (!ok) ++m_failures;
        } else if (step.contains("eval")) { out << "  " << code << " = " << result.toString() << "\n"; }
    } else if (step.contains("quit")) {
        QTextStream(stdout) << (m_failures ? "script: FAILED\n" : "script: ok\n") << Qt::flush;
        QCoreApplication::exit(m_failures ? 1 : step.value("quit").toInt());
        return;
    }
    out.flush();
    QTimer::singleShot(delay, this, &ScriptDriver::next);
}

void ScriptDriver::pollUntil(const QString &code, qint64 deadline) {
    if (!m_window) return;
    QQmlContext *context = m_engine->contextForObject(m_window) ? m_engine->contextForObject(m_window) : m_engine->rootContext();
    QQmlExpression expression(context, m_window, code);
    const bool done = expression.evaluate().toBool() && !expression.hasError();
    if (done || QDateTime::currentMSecsSinceEpoch() >= deadline) { QTimer::singleShot(16, this, &ScriptDriver::next); return; }
    QTimer::singleShot(30, this, [this, code, deadline] { pollUntil(code, deadline); });
}

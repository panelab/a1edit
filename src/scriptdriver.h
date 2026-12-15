#pragma once
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QStringList>
class QQmlEngine;
class ScriptDriver : public QObject {
    Q_OBJECT
public:
    ScriptDriver(QQuickWindow *window, QQmlEngine *engine, const QJsonArray &steps, QObject *parent = nullptr); void start();
private:
    void next(); void pollUntil(const QString &code, qint64 deadline);
    QWindow *keyWindow() const;
    void mouse(QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    QPointer<QQuickWindow> m_window;
    QQmlEngine *m_engine;
    QJsonArray m_steps;
    int m_index = 0;
    int m_failures = 0;
};

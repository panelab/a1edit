#pragma once
#include <QGuiApplication>
#include <QPointer>
#include <QSet>
#include <QWindow>
class WindowFilters : public QObject {
public:
    explicit WindowFilters(QGuiApplication *app) : QObject(app) {
        connect(app, &QGuiApplication::focusWindowChanged, this, [this](QWindow *window) { install(window); });
    }
    void add(QObject *filter) {
        m_filters.append(filter);
        for (QWindow *window : std::as_const(m_windows)) window->installEventFilter(filter);
    }
    void installOnAll() {
        for (QWindow *window : QGuiApplication::topLevelWindows()) install(window);
    }
private:
    void install(QWindow *window) {
        if (!window || m_windows.contains(window)) return;
        m_windows.insert(window); connect(window, &QObject::destroyed, this, [this, window] { m_windows.remove(window); });
        for (const QPointer<QObject> &filter : std::as_const(m_filters))
            if (filter) window->installEventFilter(filter);
    }
    QList<QPointer<QObject>> m_filters;
    QSet<QWindow *> m_windows;
};

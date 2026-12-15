#pragma once
#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>
#include "timeline.h"
class GestureWatch : public QObject {
public:
    explicit GestureWatch(Timeline *timeline, QObject *parent = nullptr) : QObject(parent), m_timeline(timeline) {
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state != Qt::ApplicationActive) close();
        });
        m_idle.setSingleShot(true); m_idle.setInterval(500);
        connect(&m_idle, &QTimer::timeout, this, [this] {
            if (m_afterDrag) m_afterDrag();
        });
    }
    void setAfterDrag(std::function<void()> hook) { m_afterDrag = std::move(hook); }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (!watched->isWindowType()) return false;
        switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::TabletMove:
        case QEvent::TouchUpdate:
            if (m_open) m_dragged = true;
            break;
        case QEvent::KeyPress:
        case QEvent::Wheel:
            m_idle.stop(); break;
        default: break;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::TabletPress:
        case QEvent::TouchBegin:
            if (m_closing) close();
            m_idle.stop();
            if (!m_open && m_timeline) { m_open = true; m_dragged = false; m_timeline->beginGesture(); }
            break;
        case QEvent::MouseButtonRelease:
            if (static_cast<QMouseEvent *>(event)->buttons() == Qt::NoButton) closeSoon();
            break;
        case QEvent::TabletRelease:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
            closeSoon(); break;
        default: break;
        }
        return false;
    }
private:
    void closeSoon() {
        if (!m_open) return;
        m_closing = true;
        const int generation = ++m_generation;
        QTimer::singleShot(0, this, [this, generation] {
            if (generation == m_generation) close();
        });
    }
    void close() {
        m_closing = false; ++m_generation;
        if (m_open && m_timeline) {
            m_open = false; m_timeline->endGesture();
            if (m_dragged && m_afterDrag) m_idle.start();
        }
        m_dragged = false;
    }
    QPointer<Timeline> m_timeline;
    bool m_open = false;
    bool m_closing = false;
    bool m_dragged = false;
    QTimer m_idle;
    std::function<void()> m_afterDrag;
    int m_generation = 0;
};

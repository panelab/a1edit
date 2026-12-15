#pragma once
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>
#include <optional>
class QMouseEvent;
class QPointingDevice;
class QQuickWindow;
class MoveCoalescer : public QObject {
public:
    explicit MoveCoalescer(QQuickWindow *window);
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    struct Held {
        QPointF local, global;
        Qt::MouseButtons buttons; Qt::KeyboardModifiers modifiers; Qt::MouseEventSource source;
        const QPointingDevice *device;
        quint64 timestamp;
    };
    bool laterMoveQueued(const QMouseEvent *move) const;
    void flush();
    QPointer<QQuickWindow> m_window;
    std::optional<Held> m_held;
    QTimer m_late;
};

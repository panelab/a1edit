#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>

#include <optional>

class QMouseEvent;
class QPointingDevice;
class QQuickWindow;

// Pointer moves reach Qt Quick at most once a frame.
//
// Qt's Wayland backend hands over every motion the compositor sends, up to
// the mouse's polling rate (often 1000 a second); its X11 backend merges
// only the motions already queued (Qt::AA_CompressHighFrequencyEvents).
// Either way a drag ran the timeline's, the splitters' and the number
// fields' handlers for every motion, many times per frame, though only the
// last position of a frame is ever drawn; and whenever those runs took
// longer than the motions came in, the drag fell behind the pointer.
//
// A move with a button held is kept, and the newest one is delivered just
// before the next frame's items are polished (or before any other input,
// so a press, a release, a key or a wheel turn always sees the drag where
// the pointer last was). A move with no button held goes through, unless
// another one is already queued behind it, as on X11. Events sent by
// scripts are left alone.
class MoveCoalescer : public QObject {
public:
    explicit MoveCoalescer(QQuickWindow *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Held {
        QPointF local, global;
        Qt::MouseButtons buttons;
        Qt::KeyboardModifiers modifiers;
        Qt::MouseEventSource source;
        const QPointingDevice *device;
        quint64 timestamp;
    };
    bool laterMoveQueued(const QMouseEvent *move) const;
    void flush();

    QPointer<QQuickWindow> m_window;
    std::optional<Held> m_held;
    QTimer m_late;
};

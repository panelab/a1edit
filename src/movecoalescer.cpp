#include "movecoalescer.h"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <qpa/qwindowsysteminterface_p.h>

MoveCoalescer::MoveCoalescer(QQuickWindow *window)
    : QObject(window), m_window(window)
{
    window->installEventFilter(this);
    // Just before the frame's items are polished: what the move changes
    // makes this frame.
    connect(window, &QQuickWindow::afterAnimating, this, &MoveCoalescer::flush, Qt::DirectConnection);
    // A frame that doesn't come (a hidden window) doesn't hold a move for long.
    m_late.setSingleShot(true);
    m_late.setInterval(50);
    connect(&m_late, &QTimer::timeout, this, &MoveCoalescer::flush);
}

bool MoveCoalescer::laterMoveQueued(const QMouseEvent *move) const
{
    using Queue = QWindowSystemInterfacePrivate;
    // Any other input waiting keeps every move before it.
    for (const auto type : {Queue::Key, Queue::Wheel, Queue::Touch, Queue::Tablet, Queue::Enter, Queue::Leave, Queue::ContextMenu})
        if (Queue::peekWindowSystemEvent(type))
            return false;
    const auto *next = static_cast<Queue::MouseEvent *>(Queue::peekWindowSystemEvent(Queue::Mouse));
    return next && next->buttonType == QEvent::MouseMove && next->window.data() == m_window.data() && !next->nonClientArea
        && next->buttons == move->buttons() && next->modifiers == move->modifiers() && next->source == move->source();
}

void MoveCoalescer::flush()
{
    if (!m_held || !m_window)
        return;
    m_late.stop();
    const Held held = *m_held;
    m_held.reset();
    QMouseEvent move(QEvent::MouseMove, held.local, held.local, held.global, Qt::NoButton, held.buttons,
                     held.modifiers, held.source, held.device);
    move.setTimestamp(held.timestamp);
    QCoreApplication::sendEvent(m_window, &move);
}

bool MoveCoalescer::eventFilter(QObject *watched, QEvent *event)
{
    // Only the platform's own input (a script's sent events stay as sent,
    // and so does the move delivered here).
    if (watched != m_window || !event->spontaneous())
        return QObject::eventFilter(watched, event);
    const QEvent::Type type = event->type();
    if (type == QEvent::MouseMove) {
        const auto *move = static_cast<QMouseEvent *>(event);
        if (move->buttons() != Qt::NoButton) {
            // A drag: its handlers run once a frame, with the newest position.
            const bool first = !m_held;
            m_held = Held{move->position(), move->globalPosition(), move->buttons(), move->modifiers(),
                          move->source(), move->pointingDevice(), move->timestamp()};
            if (first) {
                m_window->update();
                m_late.start();
            }
            return true;
        }
        flush();
        if (laterMoveQueued(move))
            return true;
    } else if (m_held && (event->isInputEvent() || type == QEvent::Leave || type == QEvent::Enter
                          || type == QEvent::FocusOut || type == QEvent::Hide || type == QEvent::Close)) {
        // Anything else that comes in sees the drag where the pointer last was.
        flush();
    }
    return QObject::eventFilter(watched, event);
}

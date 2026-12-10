#include "movecoalescer.h"

#include <QMouseEvent>
#include <QQuickWindow>
#include <qpa/qwindowsysteminterface_p.h>

MoveCoalescer::MoveCoalescer(QQuickWindow *window)
    : QObject(window), m_window(window)
{
    window->installEventFilter(this);
}

bool MoveCoalescer::eventFilter(QObject *watched, QEvent *event)
{
    // Only the platform's own moves (a script's sent events stay as sent).
    if (event->type() != QEvent::MouseMove || !event->spontaneous() || watched != m_window)
        return QObject::eventFilter(watched, event);
    using Queue = QWindowSystemInterfacePrivate;
    // Any other input waiting keeps every move before it.
    for (const auto type : {Queue::Key, Queue::Wheel, Queue::Touch, Queue::Tablet, Queue::Enter, Queue::Leave, Queue::ContextMenu})
        if (Queue::peekWindowSystemEvent(type))
            return QObject::eventFilter(watched, event);
    const auto *next = static_cast<Queue::MouseEvent *>(Queue::peekWindowSystemEvent(Queue::Mouse));
    const auto *move = static_cast<QMouseEvent *>(event);
    if (next && next->buttonType == QEvent::MouseMove && next->window.data() == m_window.data() && !next->nonClientArea
        && next->buttons == move->buttons() && next->modifiers == move->modifiers() && next->source == move->source()) {
        return true;
    }
    return QObject::eventFilter(watched, event);
}

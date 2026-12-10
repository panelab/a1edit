#pragma once

#include <QObject>
#include <QPointer>

class QQuickWindow;

// Drops a pointer move when a later one for the same window is already
// queued, so a backlog of moves costs one delivery instead of one each.
// Qt's X11 backend does this itself (Qt::AA_CompressHighFrequencyEvents);
// its Wayland backend doesn't: there, every motion the compositor sends
// (up to the mouse's polling rate, often 1000 a second) reached the
// timeline's, the splitters' and the number fields' handlers, and once
// those ran slower than the moves came in, a drag fell further and
// further behind the pointer.
//
// Only moves are merged, with the same buttons and modifiers, and only
// while no other input waits: presses, releases, keys and wheel turns
// arrive as they did, in order, and the last position always arrives.
class MoveCoalescer : public QObject {
public:
    explicit MoveCoalescer(QQuickWindow *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QQuickWindow> m_window;
};

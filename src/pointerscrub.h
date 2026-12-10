#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>

class QQuickItem;
class QQuickWindow;
class QWindow;

// A drag that never runs out of screen: a scrubbable number keeps changing
// while the mouse keeps moving, even with the pointer against the edge of
// the desktop.
//
// Wherever the pointer meets an edge it comes back in from the opposite
// one. Elsewhere that is the pointer itself, wrapped at the desktop's edges.
// Wayland lets no app move the pointer, so there it is locked (pointer
// constraints), hidden, and the motion comes as relative deltas: a drawn
// pointer follows them, wrapping at the window's edges, and on release the
// real one is put where the drawn one ended. Either way moved() reports the
// motion in the window's logical pixels; begin() returns false when neither
// works and the caller goes on reading positions itself.
class PointerScrub : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
public:
    explicit PointerScrub(QObject *parent = nullptr);
    ~PointerScrub() override;

    bool active() const { return m_window != nullptr; }

    // (x, y): where the pointer is, in item's coordinates.
    Q_INVOKABLE bool begin(QQuickItem *item, qreal x, qreal y);
    Q_INVOKABLE void end();

    // Called from the Wayland listener.
    void relativeMotion(double dx, double dy);
    struct Wl;

signals:
    void moved(qreal dx, qreal dy, int modifiers);
    void activeChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool beginWayland(QQuickWindow *window, QPointF at);
    void endWayland();
    void releaseLock();
    bool beginWrap(QWindow *window);

    QPointer<QWindow> m_window;
    bool m_wayland = false;
    // Wrap mode: the last global position seen, after any warp.
    QPointF m_last;
    // Wayland: the drawn pointer and where it is in the window.
    QPointF m_at;
    QPointer<QQuickItem> m_drawn;
    Wl *m_wl = nullptr;
};

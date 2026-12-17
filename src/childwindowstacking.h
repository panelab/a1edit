#pragma once

#include <QObject>
#include <QPointer>

class QQuickItem;
class QQuickWindow;

// Qt 6.7 and later restack the native windows embedded in a Quick window
// (WindowContainer) after any item is added, removed or re-ordered:
// QQuickWindowPrivate::polishItems() then walks the whole item tree,
// sorting every item's children by z. A1Edit embeds no native windows, but
// the timeline adds clip items every frame while it zooms, so the walk ran
// on nearly every frame of a zoom, through every item of the window.
//
// This clears Qt's flag at the end of each frame's polish (an item polished
// last), so the walk never runs. Built only where the flag exists;
// elsewhere it does nothing.
class ChildWindowStacking : public QObject {
public:
    explicit ChildWindowStacking(QQuickWindow *window);
    ~ChildWindowStacking() override;
    // Whether this Qt has the flag (tests).
    static bool supported();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QQuickWindow> m_window;
    QQuickItem *m_last = nullptr;
};

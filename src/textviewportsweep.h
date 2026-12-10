#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

class QQuickWindow;

// Qt Quick's Text sets ItemObservesViewport on itself until it has laid its
// text out, and clears it then unless the text is very long. A Text whose
// text is empty skips that layout, so it keeps the flag for good (about 480
// of them in the main window).
// Every item above one then has Qt walk all its children, in paint order,
// whenever it moves or resizes, to tell them their transform changed: each
// step of a splitter drag walked most of the window's 14,000 items several
// times over, once per layout level that resized.
//
// This clears the flag on such Texts, as their own layout would, before
// the gestures that move whole panels: on a press, a wheel turn or a
// window resize, at most once a second. A Text whose text grows past Qt's
// large-text threshold sets the flag again itself.
class TextViewportSweep : public QObject {
public:
    explicit TextViewportSweep(QQuickWindow *window);
    // The Texts cleared, for tests.
    int sweep();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QQuickWindow> m_window;
    QElapsedTimer m_since;
    bool m_queued = false;
};

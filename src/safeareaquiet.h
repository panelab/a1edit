#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class QQuickWindow;

// Qt 6.9's ApplicationWindow attaches a SafeArea to the window's root item
// and to its content control (the style's MenuBar one more). Each listens
// to its item's transform, and every geometry change of those items (each
// step of a window resize) runs QQuickSafeArea::updateSafeAreasRecursively
// from there: a walk of the whole item tree with a findChild on every item,
// about half of a resize step's GUI time.
//
// A desktop window's safe area margins are zero, and those SafeAreas'
// margins then don't depend on where the items are (only on the margins
// ApplicationWindow adds for the menu bar, which it sets itself). So while
// the window reports none, this takes the SafeAreas off their items'
// transform changes. When the window reports margins (a notched screen in
// full screen), it puts them back and Qt works as it does without this.
// Built only where Qt's private SafeArea exists; elsewhere it does nothing.
class SafeAreaQuiet : public QObject {
public:
    explicit SafeAreaQuiet(QQuickWindow *window);
    // Whether it can work with this Qt (tests).
    static bool supported();
    // How many SafeAreas it took off transform changes (tests).
    int quieted() const { return m_quiet ? int(m_areas.size()) : 0; }

private:
    void apply();
    QPointer<QQuickWindow> m_window;
    QList<QPointer<QObject>> m_areas;
    bool m_quiet = false;
};

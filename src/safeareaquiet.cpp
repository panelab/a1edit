#include "safeareaquiet.h"

#include <QQuickItem>
#include <QQuickWindow>

#if __has_include(<private/qquicksafearea_p.h>) && __has_include(<private/qquickitem_p.h>)
#include <private/qquickitem_p.h>
#include <private/qquicksafearea_p.h>
#define A1EDIT_HAS_SAFE_AREA 1
#endif

bool SafeAreaQuiet::supported()
{
#ifdef A1EDIT_HAS_SAFE_AREA
    return true;
#else
    return false;
#endif
}

SafeAreaQuiet::SafeAreaQuiet(QQuickWindow *window)
    : QObject(window), m_window(window)
{
#ifdef A1EDIT_HAS_SAFE_AREA
    QQuickItem *root = window->contentItem();
    if (!root)
        return;
    // The window's own SafeAreas: on its root item, ApplicationWindow's
    // content control and the menu bar (within two items of the root).
    // Deeper ones (in a panel) are left alone.
    const auto depth = [root](QQuickItem *item) {
        int d = 0;
        while (item && item != root) {
            item = item->parentItem();
            ++d;
        }
        return item ? d : -1;
    };
    // Searched from the window: the menu bar's item belongs to it, not to
    // the root item.
    for (QQuickSafeArea *area : window->findChildren<QQuickSafeArea *>()) {
        const int d = depth(qobject_cast<QQuickItem *>(area->parent()));
        if (d >= 0 && d <= 2)
            m_areas.append(area);
    }
    connect(window, &QWindow::safeAreaMarginsChanged, this, &SafeAreaQuiet::apply);
    apply();
#endif
}

void SafeAreaQuiet::apply()
{
#ifdef A1EDIT_HAS_SAFE_AREA
    const bool quiet = m_window && m_window->safeAreaMargins().isNull();
    if (quiet == m_quiet)
        return;
    m_quiet = quiet;
    for (const QPointer<QObject> &held : std::as_const(m_areas)) {
        auto *area = qobject_cast<QQuickSafeArea *>(held.data());
        auto *item = area ? qobject_cast<QQuickItem *>(area->parent()) : nullptr;
        if (!item)
            continue;
        auto *d = QQuickItemPrivate::get(item);
        if (quiet) {
            d->removeItemChangeListener(area, QQuickItemPrivate::Matrix);
        } else {
            d->addItemChangeListener(area, QQuickItemPrivate::Matrix);
            QQuickSafeArea::updateSafeAreasRecursively(item);
        }
    }
#endif
}

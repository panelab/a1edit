#include "childwindowstacking.h"

#include <QEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <type_traits>
#include <utility>

#if __has_include(<private/qquickwindow_p.h>) && __has_include(<private/qquickitem_p.h>)
#include <private/qquickitem_p.h>
#include <private/qquickwindow_p.h>
#define A1EDIT_HAS_QUICK_PRIVATE 1
#endif

namespace {

#ifdef A1EDIT_HAS_QUICK_PRIVATE
// Whether QQuickWindowPrivate has needsChildWindowStackingOrderUpdate: a
// private member, so another Qt may rename or drop it.
template <typename T, typename = void>
struct HasStackingFlag : std::false_type {};
template <typename T>
struct HasStackingFlag<T, std::void_t<decltype(std::declval<T &>().needsChildWindowStackingOrderUpdate = false)>>
    : std::true_type {};

template <typename T>
void clearFlag(T *d)
{
    if constexpr (HasStackingFlag<T>::value)
        d->needsChildWindowStackingOrderUpdate = false;
}
#endif

// Polished last in the frame (see eventFilter): clears the flag after every
// other item's polish could have set it (a Column moving an item that just
// gained children does), just before Qt reads it.
class LastPolish : public QQuickItem {
public:
    explicit LastPolish(QQuickWindow *window) : m_window(window) {}

protected:
    void updatePolish() override
    {
#ifdef A1EDIT_HAS_QUICK_PRIVATE
        if (m_window)
            clearFlag(QQuickWindowPrivate::get(m_window.data()));
#endif
    }

private:
    QPointer<QQuickWindow> m_window;
};

}

bool ChildWindowStacking::supported()
{
#ifdef A1EDIT_HAS_QUICK_PRIVATE
    return HasStackingFlag<QQuickWindowPrivate>::value;
#else
    return false;
#endif
}

ChildWindowStacking::ChildWindowStacking(QQuickWindow *window)
    : QObject(window), m_window(window)
{
#ifdef A1EDIT_HAS_QUICK_PRIVATE
    if (!supported())
        return;
    // Not in the item tree: polishItems() only calls it, so it costs
    // nothing else.
    m_last = new LastPolish(window);
    m_last->setParent(this);
    window->installEventFilter(this);
#endif
}

ChildWindowStacking::~ChildWindowStacking()
{
#ifdef A1EDIT_HAS_QUICK_PRIVATE
    if (m_window && m_last)
        QQuickWindowPrivate::get(m_window.data())->itemsToPolish.removeAll(m_last);
#endif
}

bool ChildWindowStacking::eventFilter(QObject *watched, QEvent *event)
{
#ifdef A1EDIT_HAS_QUICK_PRIVATE
    // The frame's polish runs in the window's UpdateRequest (both render
    // loops). polishItems() takes items from the back of its list, so the
    // one at the front is polished last, after anything the others add.
    if (event->type() == QEvent::UpdateRequest && watched == m_window && m_last) {
        auto *d = QQuickWindowPrivate::get(m_window.data());
        auto *last = QQuickItemPrivate::get(m_last);
        if (!last->polishScheduled) {
            last->polishScheduled = true;
            d->itemsToPolish.prepend(m_last);
        }
        // The window handles the request here, so the item comes out of
        // the list again if this frame didn't polish (a hidden window): an
        // item left in it would keep other items' polish() from asking for
        // a frame.
        static_cast<QObject *>(m_window.data())->event(event);
        if (last->polishScheduled) {
            d->itemsToPolish.removeAll(m_last);
            last->polishScheduled = false;
        }
        return true;
    }
#endif
    return QObject::eventFilter(watched, event);
}

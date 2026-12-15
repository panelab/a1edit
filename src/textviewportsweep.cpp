#include "textviewportsweep.h"
#include <QEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <memory>
namespace {
constexpr int kLargeText = 10000;
int clearIn(QQuickItem *item) {
    int cleared = 0;
    if (item->flags().testFlag(QQuickItem::ItemObservesViewport) && item->inherits("QQuickText") && item->property("text").toString().size() <= kLargeText) {
        item->setFlag(QQuickItem::ItemObservesViewport, false); ++cleared;
    }
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children) cleared += clearIn(child);
    return cleared;
}
}

TextViewportSweep::TextViewportSweep(QQuickWindow *window)
    : QObject(window), m_window(window) {
    window->installEventFilter(this);
    auto first = std::make_shared<QMetaObject::Connection>();
    *first = connect(window, &QQuickWindow::frameSwapped, this, [this, first] {
        disconnect(*first); sweep();
    }, Qt::QueuedConnection);
}

int TextViewportSweep::sweep() { m_queued = false; m_since.start(); return m_window && m_window->contentItem() ? clearIn(m_window->contentItem()) : 0; }

bool TextViewportSweep::eventFilter(QObject *watched, QEvent *event) {
    const QEvent::Type type = event->type();
    if ((type == QEvent::MouseButtonPress || type == QEvent::Wheel || type == QEvent::Resize || type == QEvent::TouchBegin)
        && !m_queued && (!m_since.isValid() || m_since.elapsed() > 1000)) { m_queued = true; QTimer::singleShot(0, this, [this] { sweep(); }); }
    return QObject::eventFilter(watched, event);
}

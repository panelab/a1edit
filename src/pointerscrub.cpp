#include "pointerscrub.h"
#include "trimcursors.h"
#include <QCursor>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <cmath>
#ifdef A1EDIT_WAYLAND
#include <qpa/qplatformnativeinterface.h>
#include <wayland-client.h>
extern "C" {
#include "wayland/pointer-constraints-unstable-v1-client-protocol.h"
#include "wayland/relative-pointer-unstable-v1-client-protocol.h"
#include "wayland/pointer-constraints-unstable-v1-protocol.c"
#include "wayland/relative-pointer-unstable-v1-protocol.c"
}
#endif
struct PointerScrub::Wl {
#ifdef A1EDIT_WAYLAND
    bool probed = false;
    zwp_relative_pointer_manager_v1 *relativeManager = nullptr; zwp_pointer_constraints_v1 *constraints = nullptr;
    zwp_relative_pointer_v1 *relative = nullptr; zwp_locked_pointer_v1 *locked = nullptr;
    wl_surface *surface = nullptr; wl_display *display = nullptr;
#endif
};
Q_LOGGING_CATEGORY(lcScrub, "a1edit.scrub")
namespace {
class DrawnPointer : public QQuickPaintedItem {
public:
    explicit DrawnPointer(QQuickItem *parent) : QQuickPaintedItem(parent), m_pixmap(TrimCursors::pixmap("scrub")) {
        setSize(m_pixmap.deviceIndependentSize()); setZ(1e9);
    }
    void paint(QPainter *p) override { p->drawPixmap(0, 0, m_pixmap); }
private:
    QPixmap m_pixmap;
};
}

#ifdef A1EDIT_WAYLAND
namespace {
void registryGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
    auto *wl = static_cast<PointerScrub::Wl *>(data);
    const QByteArray what(interface);
    if (what == zwp_relative_pointer_manager_v1_interface.name)
        wl->relativeManager = static_cast<zwp_relative_pointer_manager_v1 *>(wl_registry_bind(registry, name, &zwp_relative_pointer_manager_v1_interface, 1));
    else if (what == zwp_pointer_constraints_v1_interface.name)
        wl->constraints = static_cast<zwp_pointer_constraints_v1 *>(wl_registry_bind(registry, name, &zwp_pointer_constraints_v1_interface, 1));
}

void registryGlobalRemove(void *, wl_registry *, uint32_t) {}
const wl_registry_listener registryListener = {registryGlobal, registryGlobalRemove};
void relativeMotion(void *data, zwp_relative_pointer_v1 *, uint32_t, uint32_t, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t, wl_fixed_t) {
    static_cast<PointerScrub *>(data)->relativeMotion(wl_fixed_to_double(dx), wl_fixed_to_double(dy));
}

const zwp_relative_pointer_v1_listener relativeListener = {relativeMotion};
}
#endif
PointerScrub::PointerScrub(QObject *parent) : QObject(parent), m_wl(new Wl) {}
PointerScrub::~PointerScrub() {
    end(); releaseLock();
#ifdef A1EDIT_WAYLAND
    if (m_wl->relativeManager) zwp_relative_pointer_manager_v1_destroy(m_wl->relativeManager);
    if (m_wl->constraints) zwp_pointer_constraints_v1_destroy(m_wl->constraints);
#endif
    delete m_wl;
}

bool PointerScrub::begin(QQuickItem *item, qreal x, qreal y) {
    qCDebug(lcScrub) << "begin" << item << x << y; end();
    QQuickWindow *window = item ? item->window() : nullptr;
    if (!window || qEnvironmentVariableIsSet("A1EDIT_SCRIPT")) return false;
    const bool ok = QGuiApplication::platformName() == QLatin1String("wayland")
                        ? beginWayland(window, item->mapToScene({x, y}))
                        : beginWrap(window);
    if (!ok) return false;
    m_window = window; emit activeChanged();
    return true;
}

void PointerScrub::end() {
    if (!m_window) return;
    if (m_wayland)
        endWayland();
    else m_window->removeEventFilter(this);
    m_wayland = false; m_window = nullptr; emit activeChanged();
}

void PointerScrub::relativeMotion(double dx, double dy) {
    qCDebug(lcScrub) << "relative motion" << dx << dy;
    if (!m_window) return;
    const qreal w = m_window->width(), h = m_window->height();
    m_at += QPointF(dx, dy);
    if (w > 0) m_at.setX(m_at.x() - std::floor(m_at.x() / w) * w);
    if (h > 0) m_at.setY(m_at.y() - std::floor(m_at.y() / h) * h);
    if (m_drawn) m_drawn->setPosition(m_at - QPointF(m_drawn->width() / 2, m_drawn->height() / 2));
    emit moved(dx, dy, int(QGuiApplication::queryKeyboardModifiers()));
}

bool PointerScrub::beginWayland(QQuickWindow *window, QPointF at) {
#ifdef A1EDIT_WAYLAND
    auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!app || !app->display() || !app->pointer()) return false;
    Wl &wl = *m_wl;
    if (!wl.probed) {
        wl.probed = true; wl.display = app->display(); wl_event_queue *queue = wl_display_create_queue(wl.display);
        auto *wrapped = static_cast<wl_display *>(wl_proxy_create_wrapper(wl.display));
        wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapped), queue); wl_registry *registry = wl_display_get_registry(wrapped);
        wl_proxy_wrapper_destroy(wrapped); wl_registry_add_listener(registry, &registryListener, &wl);
        wl_display_roundtrip_queue(wl.display, queue); wl_registry_destroy(registry);
        if (wl.relativeManager) wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wl.relativeManager), nullptr);
        if (wl.constraints) wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wl.constraints), nullptr);
        wl_event_queue_destroy(queue);
    }
    if (!wl.relativeManager) return false;
    auto *surface = static_cast<wl_surface *>(QGuiApplication::platformNativeInterface()->nativeResourceForWindow("surface", window));
    if (!surface) return false;
    releaseLock(); wl.surface = surface; wl.relative = zwp_relative_pointer_manager_v1_get_relative_pointer(wl.relativeManager, app->pointer());
    zwp_relative_pointer_v1_add_listener(wl.relative, &relativeListener, this);
    if (wl.constraints)
        wl.locked = zwp_pointer_constraints_v1_lock_pointer(wl.constraints, surface, app->pointer(), nullptr, ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT);
    wl_display_flush(wl.display); m_wayland = true; m_at = at;
    if (wl.locked) {
        QGuiApplication::setOverrideCursor(Qt::BlankCursor);
        m_drawn = new DrawnPointer(window->contentItem()); m_drawn->setPosition(m_at - QPointF(m_drawn->width() / 2, m_drawn->height() / 2));
    }
    qCDebug(lcScrub) << "locked" << bool(wl.locked) << "at" << at;
    return true;
#else
    Q_UNUSED(window);
    return false;
#endif
}

void PointerScrub::endWayland() {
#ifdef A1EDIT_WAYLAND
    Wl &wl = *m_wl;
    if (wl.relative) zwp_relative_pointer_v1_destroy(wl.relative);
    wl.relative = nullptr;
    if (m_drawn) { delete m_drawn; QGuiApplication::restoreOverrideCursor(); }
    if (wl.locked) {
        zwp_locked_pointer_v1_set_cursor_position_hint(wl.locked, wl_fixed_from_double(m_at.x()), wl_fixed_from_double(m_at.y()));
        if (auto *quick = qobject_cast<QQuickWindow *>(m_window.data())) {
            connect(quick, &QQuickWindow::frameSwapped, this, &PointerScrub::releaseLock, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
            quick->update();
        }
        QTimer::singleShot(250, this, &PointerScrub::releaseLock);
    }
    if (wl.display) wl_display_flush(wl.display);
#endif
}

void PointerScrub::releaseLock() {
#ifdef A1EDIT_WAYLAND
    Wl &wl = *m_wl;
    if (!wl.locked || wl.relative) return;
    zwp_locked_pointer_v1_destroy(wl.locked); wl.locked = nullptr; wl_display_flush(wl.display);
#endif
}

bool PointerScrub::beginWrap(QWindow *window) { m_last = QCursor::pos(window->screen()); window->installEventFilter(this); return true; }

bool PointerScrub::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_window || m_wayland || event->type() != QEvent::MouseMove) return false;
    const auto *move = static_cast<QMouseEvent *>(event);
    const QPointF at = move->globalPosition();
    QPointF delta = at - m_last;
    m_last = at;
    if (std::abs(delta.x()) > 300 || std::abs(delta.y()) > 300) delta = {};
    if (!delta.isNull()) emit moved(delta.x(), delta.y(), int(move->modifiers()));
    QScreen *screen = QGuiApplication::screenAt(at.toPoint());
    if (!screen) return false;
    const QRect desktop = screen->virtualGeometry();
    const int margin = 2;
    QPoint to = at.toPoint();
    if (to.x() <= desktop.left() + margin)
        to.setX(desktop.right() - margin - 1);
    else if (to.x() >= desktop.right() - margin) to.setX(desktop.left() + margin + 1);
    if (to.y() <= desktop.top() + margin)
        to.setY(desktop.bottom() - margin - 1);
    else if (to.y() >= desktop.bottom() - margin) to.setY(desktop.top() + margin + 1);
    if (to != at.toPoint() && QGuiApplication::screenAt(to)) { QCursor::setPos(screen, to); m_last = to; }
    return false;
}

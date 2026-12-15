#include "trimcursors.h"
#if defined(A1EDIT_QUICK_PRIVATE)
#include <QtQuick/private/qquickwindow_p.h>
#endif
#include <QCursor>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QScreen>
#include <algorithm>
#include <atomic>
#include <cmath>
namespace {
std::atomic<int> sizePixels{24};
int cacheGeneration = 0;
struct Ink {
    qreal s;
    qreal px(qreal v) const { return std::round(v * s); }
    void rect(QPainterPath &path, qreal x, qreal y, qreal w, qreal h) const {
        const qreal left = px(x), top = px(y);
        path.addRect(QRectF(left, top, std::max(1.0, px(x + w) - left), std::max(1.0, px(y + h) - top)));
    }
    void head(QPainterPath &path, qreal x, qreal y, int dx, int dy, qreal length, qreal half) const {
        QPolygonF tri;
        tri << QPointF(px(x), px(y));
        if (dx != 0)
            tri << QPointF(px(x - dx * length), px(y - half)) << QPointF(px(x - dx * length), px(y + half));
        else tri << QPointF(px(x - half), px(y - dy * length)) << QPointF(px(x + half), px(y - dy * length));
        path.addPolygon(tri); path.closeSubpath();
    }
    void twoWay(QPainterPath &path, qreal left, qreal right, qreal y, qreal length = 5, qreal half = 5) const {
        rect(path, left + length - 1, y - 1, right - left - 2 * length + 2, 2); head(path, left, y, -1, 0, length, half);
        head(path, right, y, 1, 0, length, half);
    }
    void bracket(QPainterPath &path, qreal x, int dir, qreal top = 5, qreal bottom = 27, qreal foot = 4) const {
        rect(path, x - 1, top, 2, bottom - top);
        const qreal from = dir > 0 ? x - 1 : x + 1 - foot - 1;
        rect(path, from, top, foot + 1, 2); rect(path, from, bottom - 2, foot + 1, 2);
    }
};
struct Layer {
    QPainterPath path;
    QColor fill;
    QColor rim = Qt::black;
};
void inkLayers(QPainter &p, QList<Layer> layers, qreal s) {
    const qreal rim = std::max(1.0, std::round(s));
    QPainterPath all;
    all.setFillRule(Qt::WindingFill);
    for (Layer &layer : layers) { layer.path.setFillRule(Qt::WindingFill); all.addPath(layer.path); }
    p.setRenderHint(QPainter::Antialiasing); p.save(); p.translate(0, rim); p.setBrush(Qt::NoBrush);
    for (const qreal spread : {4.0, 3.0, 2.0}) {
        p.setPen(QPen(QColor(0, 0, 0, 26), (2 + spread) * rim, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p.drawPath(all);
    }
    p.restore();
    for (const Layer &layer : layers) {
        p.setBrush(layer.rim); p.setPen(QPen(layer.rim, 2 * rim, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(layer.path); p.setPen(Qt::NoPen); p.setBrush(layer.fill); p.drawPath(layer.path);
    }
}

QCursor make(const QString &kind, bool head) {
    const qreal dpr = qGuiApp->primaryScreen() ? qGuiApp->primaryScreen()->devicePixelRatio() : 1;
    const int size = int(std::lround(sizePixels * 32 / 24.0));
    const int device = int(std::lround(size * dpr));
    QPixmap pixmap(device, device);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor red(0xee, 0x3a, 0x3a), yellow(0xf5, 0xcb, 0x2a), light(0xf2, 0xf2, 0xf2);
    const Ink ink{device / 32.0};
    QList<Layer> layers;
    QPointF hot(16, 16);
    if (kind == "trim" || kind == "ripple") {
        const int dir = head ? 1 : -1;
        const qreal edge = head ? 12 : 20;
        Layer shape{{}, kind == "ripple" ? yellow : red}; ink.bracket(shape.path, edge, dir, 7, 25, 3);
        ink.rect(shape.path, dir > 0 ? edge : edge - 6, 15, 6, 2); ink.head(shape.path, edge + 10 * dir, 16, dir, 0, 4, 4);
        layers << shape; hot = QPointF(edge, 16);
    } else if (kind == "roll") {
        Layer bars{{}, light}, edit{{}, red}; ink.rect(bars.path, 12, 8, 2, 16); ink.rect(bars.path, 18, 8, 2, 16); ink.rect(edit.path, 15, 7, 2, 18);
        ink.twoWay(edit.path, 6, 26, 12, 4, 3); ink.twoWay(edit.path, 6, 26, 20, 4, 3); layers << bars << edit;
    } else if (kind == "slip") {
        Layer edges{{}, red}, arrow{{}, light}; ink.bracket(edges.path, 6, 1, 7, 25, 3);
        ink.bracket(edges.path, 26, -1, 7, 25, 3); ink.twoWay(arrow.path, 10, 22, 16, 3, 3); layers << edges << arrow;
    } else if (kind == "slide") {
        Layer edges{{}, light}, block{{}, red}, arrow{{}, light}; ink.rect(edges.path, 5, 8, 2, 16);
        ink.rect(edges.path, 25, 8, 2, 16); ink.rect(block.path, 13, 9, 6, 14);
        ink.twoWay(arrow.path, 8, 24, 16, 3, 3); layers << edges << block << arrow;
    } else if (kind == "stretch") {
        Layer edge{{}, light}, arrow{{}, yellow}; ink.bracket(edge.path, head ? 7 : 25, head ? 1 : -1, 7, 25, 3);
        ink.twoWay(arrow.path, head ? 11 : 5, head ? 27 : 21, 16, 4, 4); layers << edge << arrow;
    } else if (kind == "move") {
        Layer cross{{}, light}; ink.rect(cross.path, 15, 9, 2, 14); ink.rect(cross.path, 9, 15, 14, 2); ink.head(cross.path, 16, 5, 0, -1, 4, 4);
        ink.head(cross.path, 16, 27, 0, 1, 4, 4); ink.head(cross.path, 5, 16, -1, 0, 4, 4); ink.head(cross.path, 27, 16, 1, 0, 4, 4); layers << cross;
    } else if (kind == "scrub") {
        Layer arrow{{}, light}; ink.twoWay(arrow.path, 5, 27, 16, 5, 4); layers << arrow;
    } else {
        const QColor dark(0x14, 0x14, 0x14);
        const QTransform grid = QTransform::fromScale(ink.s, ink.s);
        const auto shape = [&grid](std::initializer_list<QPointF> points) {
            QPainterPath path;
            path.addPolygon(QPolygonF(QList<QPointF>(points))); path.closeSubpath();
            return grid.map(path);
        };
        const auto stroke = [&grid](QPointF from, QPointF to, qreal width) {
            QPainterPath line(from);
            line.lineTo(to);
            QPainterPathStroker stroker;
            stroker.setWidth(width); stroker.setCapStyle(Qt::RoundCap);
            return grid.map(stroker.createStroke(line));
        };
        const auto dot = [&grid](QPointF centre, qreal radius) {
            QPainterPath path;
            path.addEllipse(centre, radius, radius);
            return grid.map(path);
        };
        const auto pointer = [&shape](qreal x, int dir) {
            return shape({{x, 4}, {x, 21.5}, {x + 4.4 * dir, 17.6}, {x + 7.4 * dir, 24.6},
                          {x + 10.6 * dir, 23.2}, {x + 7.7 * dir, 16.4}, {x + 13.4 * dir, 16.4}});
        };
        if (kind == "razor") {
            layers << Layer{shape({{7, 25}, {11.5, 13}, {23, 6}, {25.5, 8.5}, {18.5, 20}}), light};
            layers << Layer{dot({17.6, 13.2}, 1.7), dark, Qt::transparent}; hot = QPointF(7, 25);
        } else if (kind == "zoomIn" || kind == "zoomOut") {
            layers << Layer{stroke({19, 19}, {26, 26}, 3), light}; layers << Layer{dot({13, 13}, 7.5), light};
            Layer sign{{}, dark, Qt::transparent}; ink.rect(sign.path, 9, 12, 8, 2);
            if (kind == "zoomIn") ink.rect(sign.path, 12, 9, 2, 8);
            layers << sign; hot = QPointF(13, 13);
        } else if (kind == "trackForward" || kind == "trackBackward") {
            const int dir = kind == "trackForward" ? 1 : -1;
            const qreal x0 = dir > 0 ? 4 : 28;
            layers << Layer{pointer(x0, dir), dark, Qt::white}; Layer arrows{{}, light};
            ink.head(arrows.path, x0 + 18 * dir, 25, dir, 0, 5, 4); ink.head(arrows.path, x0 + 24 * dir, 25, dir, 0, 5, 4);
            layers << arrows; hot = QPointF(x0, 4);
        } else if (kind == "pen") {
            layers << Layer{shape({{6, 26}, {9.5, 16}, {20, 5.5}, {26.5, 12}, {16, 22.5}}), light};
            layers << Layer{stroke({7.5, 24.5}, {13.5, 18.5}, 1.3), dark, Qt::transparent};
            layers << Layer{dot({14.2, 17.8}, 1.6), dark, Qt::transparent}; hot = QPointF(6, 26);
        } else {
            layers << Layer{pointer(4, 1), dark, Qt::white}; Layer arrow{{}, light}; ink.twoWay(arrow.path, 17, 29, 26, 3, 3); layers << arrow;
            hot = QPointF(4, 4);
        }
    }
    inkLayers(p, layers, ink.s); p.end(); pixmap.setDevicePixelRatio(dpr);
    const qreal unit = size / 32.0;
    return QCursor(pixmap, int(std::lround(hot.x() * unit)), int(std::lround(hot.y() * unit)));
}
}

static QQuickItem *holder = nullptr;
namespace {
QHash<QQuickItem *, QCursor> &drawnCursors() { static QHash<QQuickItem *, QCursor> map; return map; }

class CursorOverlay : public QQuickPaintedItem {
public:
    explicit CursorOverlay(QQuickItem *parent) : QQuickPaintedItem(parent) { setZ(1e9); setVisible(false); }
    void show(const QCursor &cursor, QPointF scene) {
        const QPixmap pixmap = cursor.pixmap();
        if (pixmap.cacheKey() != m_pixmap.cacheKey()) { m_pixmap = pixmap; setSize(pixmap.deviceIndependentSize()); update(); }
        setPosition(scene - QPointF(cursor.hotSpot())); setVisible(true);
    }
    void paint(QPainter *p) override { p->drawPixmap(0, 0, m_pixmap); }
private:
    QPixmap m_pixmap;
};
QPointer<QQuickWindow> overlayWindow;
QPointer<CursorOverlay> overlay;
QPointF lastScene;
void hideOverlay() {
    if (overlay) overlay->setVisible(false);
}

void placeOverlay(QQuickWindow *window, QPointF scene) {
#if defined(A1EDIT_QUICK_PRIVATE) && QT_CONFIG(cursor)
    if (!window || !window->contentItem()) return;
    lastScene = scene;
    QQuickItem *from = holder;
    if (!from) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
        from = QQuickWindowPrivate::get(window)
                   ->findCursorItemAndHandler(window->contentItem(), window->contentItem()->mapFromScene(scene), scene)
                   .first;
#else
        from = QQuickWindowPrivate::get(window)->findCursorItemAndHandler(window->contentItem(), scene).first;
#endif
    }
    auto it = from ? drawnCursors().constFind(from) : drawnCursors().constEnd();
    if (it != drawnCursors().constEnd() && from->cursor().shape() != Qt::BlankCursor) { drawnCursors().remove(from); it = drawnCursors().constEnd(); }
    if (it == drawnCursors().constEnd()) { hideOverlay(); return; }
    if (overlayWindow != window || !overlay) { delete overlay; overlay = new CursorOverlay(window->contentItem()); overlayWindow = window; }
    overlay->show(it.value(), scene);
#else
    Q_UNUSED(window);
    Q_UNUSED(scene);
#endif
}
}

bool TrimCursors::drawnInWindow() {
#if defined(A1EDIT_QUICK_PRIVATE) && QT_CONFIG(cursor)
    static const bool on = [] {
        if (QGuiApplication::platformName() != QLatin1String("wayland")) return false;
        bool set = false;
        const int forced = qEnvironmentVariableIntValue("A1EDIT_DRAWN_CURSORS", &set);
        return set ? forced != 0 : qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    }();
    return on;
#else
    return false;
#endif
}

bool TrimCursors::eventFilter(QObject *watched, QEvent *event) {
    switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
        if (auto *window = qobject_cast<QQuickWindow *>(watched)) placeOverlay(window, static_cast<QMouseEvent *>(event)->scenePosition());
        break;
    case QEvent::Leave:
        if (watched == overlayWindow && !holder) hideOverlay();
        break;
    default: break;
    }
    return false;
}

void TrimCursors::setCursorSize(int pixels) {
    pixels = std::clamp(pixels, 16, 128);
    if (pixels == sizePixels) return;
    sizePixels = pixels; ++cacheGeneration;
}

int TrimCursors::cursorSize() { return sizePixels; }

QPointF TrimCursors::pointerIn(QQuickItem *item) const { return item ? item->mapFromGlobal(QPointF(QCursor::pos())) : QPointF(); }

QPixmap TrimCursors::pixmap(const QString &kind, bool head) { return make(kind, head).pixmap(); }

bool TrimCursors::save(const QString &kind, bool head, const QString &path) const { return make(kind, head).pixmap().save(path); }

void TrimCursors::apply(QQuickItem *item, const QString &kind, bool head) const {
    if (!item) return;
    static QHash<QString, QCursor> cache;
    static int generation = 0;
    if (generation != cacheGeneration) { cache.clear(); generation = cacheGeneration; }
    const QString key = kind + (head ? "/head" : "/tail");
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.insert(key, make(kind, head));
    auto *self = const_cast<TrimCursors *>(this);
    if (drawnInWindow()) {
        static bool watching = false;
        if (!watching) { watching = true; qGuiApp->installEventFilter(self); }
        if (!drawnCursors().contains(item)) connect(item, &QObject::destroyed, self, [item] { drawnCursors().remove(item); });
        drawnCursors().insert(item, it.value()); item->setCursor(Qt::BlankCursor);
        if (overlayWindow && overlay && overlay->isVisible()) placeOverlay(overlayWindow, lastScene);
    } else { item->setCursor(it.value()); }
    if (holder == item) QGuiApplication::changeOverrideCursor(item->cursor());
    if (item->property("_cursorHeld").isValid() || item->metaObject()->indexOfSignal("pressedChanged()") < 0) return;
    item->setProperty("_cursorHeld", true); connect(item, SIGNAL(pressedChanged()), self, SLOT(heldChanged()));
    connect(item, &QObject::destroyed, self, [item] {
        if (holder != item) return;
        holder = nullptr;
        QGuiApplication::restoreOverrideCursor();
    });
}

void TrimCursors::heldChanged() {
    auto *item = qobject_cast<QQuickItem *>(sender());
    if (!item) return;
    const bool pressed = item->property("pressed").toBool();
    if (holder && (pressed || holder == item)) { QGuiApplication::restoreOverrideCursor(); holder = nullptr; }
    if (pressed) { holder = item; QGuiApplication::setOverrideCursor(item->cursor()); }
    if (drawnInWindow() && item->window()) placeOverlay(item->window(), lastScene);
}

int TrimCursors::cursorShapeAt(QQuickItem *anyItem, double sceneX, double sceneY) const {
#if defined(A1EDIT_QUICK_PRIVATE) && QT_CONFIG(cursor)
    QQuickWindow *window = anyItem ? anyItem->window() : nullptr;
    if (!window) return -1;
    const QPointF scene(sceneX, sceneY);
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    const auto found = QQuickWindowPrivate::get(window)->findCursorItemAndHandler(window->contentItem(), window->contentItem()->mapFromScene(scene), scene);
#else
    const auto found = QQuickWindowPrivate::get(window)->findCursorItemAndHandler(window->contentItem(), scene);
#endif
    if (found.first && drawnCursors().contains(found.first)) return int(Qt::BitmapCursor);
    return found.first ? int(found.first->cursor().shape()) : -1;
#else
    Q_UNUSED(anyItem);
    Q_UNUSED(sceneX);
    Q_UNUSED(sceneY);
    return -1;
#endif
}

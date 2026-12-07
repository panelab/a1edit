#include "trimcursors.h"

#if defined(A1EDIT_QUICK_PRIVATE)
#include <QtQuick/private/qquickwindow_p.h>
#endif

#include <QCursor>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QQuickItem>
#include <QScreen>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace {

// One bracket: the vertical bar at `x` with feet pointing toward `dir`.
void bracket(QPainter &p, qreal x, int dir, const QColor &color)
{
    QPainterPath path;
    path.moveTo(x + 4 * dir, 3);
    path.lineTo(x, 3);
    path.lineTo(x, 21);
    path.lineTo(x + 4 * dir, 21);
    p.setPen(QPen(Qt::black, 4.2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(path);
    p.setPen(QPen(color, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(path);
}

// A small arrowhead at `x` pointing `dir`.
void arrow(QPainter &p, qreal x, int dir, const QColor &color)
{
    QPainterPath path;
    path.moveTo(x, 12);
    path.lineTo(x - 5 * dir, 7.5);
    path.lineTo(x - 5 * dir, 16.5);
    path.closeSubpath();
    p.setPen(QPen(Qt::black, 1.4));
    p.setBrush(color);
    p.drawPath(path);
}

// A two-way horizontal arrow on y = 12 with its tips at `left` and `right`.
void twoWay(QPainter &p, qreal left, qreal right, const QColor &color)
{
    QPainterPath path;
    path.moveTo(left, 12);
    path.lineTo(left + 4, 8.5);
    path.lineTo(left + 4, 11);
    path.lineTo(right - 4, 11);
    path.lineTo(right - 4, 8.5);
    path.lineTo(right, 12);
    path.lineTo(right - 4, 15.5);
    path.lineTo(right - 4, 13);
    path.lineTo(left + 4, 13);
    path.lineTo(left + 4, 15.5);
    path.closeSubpath();
    p.setPen(QPen(Qt::black, 1.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.setBrush(color);
    p.drawPath(path);
}

// A neighbouring clip's edge: a plain bar, so it reads as "not the clip
// being moved".
void bar(QPainter &p, qreal x, const QColor &color)
{
    p.setPen(QPen(Qt::black, 4.2, Qt::SolidLine, Qt::SquareCap));
    p.drawLine(QPointF(x, 4), QPointF(x, 20));
    p.setPen(QPen(color, 2, Qt::SolidLine, Qt::SquareCap));
    p.drawLine(QPointF(x, 4), QPointF(x, 20));
}

void addHead(QPainterPath &heads, qreal tipX, qreal y, int dir, qreal length, qreal half);

// The light grey halo round Premiere's trim cursors, so they read on dark
// track backgrounds as well as on bright clips.
const QColor kHalo(196, 196, 196, 235);

// Premiere's cursor look, drawn in layers so joins stay clean: a light grey
// halo round everything, then a thin black outline, then the colour. `lines`
// are stroked, `heads` (arrowheads) filled.
void layered(QPainter &p, const QPainterPath &lines, const QPainterPath &heads, const QColor &color, qreal width)
{
    const QColor halo = kHalo;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(halo, width + 3.6, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(lines);
    p.setPen(QPen(halo, 3.6, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(heads);
    p.setPen(QPen(Qt::black, width + 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(lines);
    p.setPen(QPen(Qt::black, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(heads);
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPath(lines);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPath(heads);
}

// Premiere's trim cursor: a bracket whose bar is at `edge` (the hot spot)
// with its feet toward `dir`, the clip being trimmed, and a short stem from
// its middle to an arrowhead pointing into the clip: "[>" at a clip's start,
// "<]" at its end.
void stemBracket(QPainter &p, qreal edge, int dir, const QColor &color)
{
    QPainterPath lines, heads;
    lines.moveTo(edge + 2.5 * dir, 4);
    lines.lineTo(edge, 4);
    lines.lineTo(edge, 20);
    lines.lineTo(edge + 2.5 * dir, 20);
    lines.moveTo(edge, 12);
    lines.lineTo(edge + 6 * dir, 12);
    addHead(heads, edge + 9 * dir, 12, dir, 3.6, 3);
    layered(p, lines, heads, color, 1.4);
}

// An arrowhead with its tip at (tipX, y), pointing `dir`.
void addHead(QPainterPath &heads, qreal tipX, qreal y, int dir, qreal length, qreal half)
{
    heads.moveTo(tipX, y);
    heads.lineTo(tipX - length * dir, y - half);
    heads.lineTo(tipX - length * dir, y + half);
    heads.closeSubpath();
}

std::atomic<int> sizePixels{24};
int cacheGeneration = 0;

QCursor make(const QString &kind, bool head)
{
    const qreal dpr = qGuiApp->primaryScreen() ? qGuiApp->primaryScreen()->devicePixelRatio() : 1;
    // Drawn on a 24-unit grid, scaled to the desktop's cursor size.
    const int size = sizePixels;
    const qreal scale = size / 24.0;
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale, scale);
    const QColor red(0xe8, 0x3b, 0x3b), yellow(0xf2, 0xc9, 0x2c);
    // The tools' own pointers, as Premiere draws them: white with a dark
    // outline so they read on any clip colour.
    const QPen outline(Qt::black, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    QPoint hot(12, 12);
    if (kind == "razor") {
        // A razor blade, its cutting corner at the hot spot.
        QPainterPath blade;
        blade.moveTo(5, 19);
        blade.lineTo(9, 9);
        blade.lineTo(19, 3);
        blade.lineTo(21, 5);
        blade.lineTo(15, 15);
        blade.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(blade);
        p.setBrush(Qt::black);
        p.drawEllipse(QPointF(14.2, 9.2), 1.6, 1.6);
        hot = QPoint(5, 19);
    } else if (kind == "zoomIn" || kind == "zoomOut") {
        p.setPen(QPen(Qt::black, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(14, 14), QPointF(20.5, 20.5));
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(14, 14), QPointF(20.5, 20.5));
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(9.5, 9.5), 6.5, 6.5);
        p.setPen(QPen(Qt::black, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(6.5, 9.5), QPointF(12.5, 9.5));
        if (kind == "zoomIn")
            p.drawLine(QPointF(9.5, 6.5), QPointF(9.5, 12.5));
        hot = QPoint(9, 9);
    } else if (kind == "trackForward" || kind == "trackBackward") {
        // The pointer with one arrow (or two) the way the selection runs.
        const int dir = kind == "trackForward" ? 1 : -1;
        const qreal x0 = dir > 0 ? 4 : 20;
        QPainterPath pointer;
        pointer.moveTo(x0, 3);
        pointer.lineTo(x0, 17);
        pointer.lineTo(x0 + 3.5 * dir, 13.5);
        pointer.lineTo(x0 + 6 * dir, 19);
        pointer.lineTo(x0 + 8 * dir, 18);
        pointer.lineTo(x0 + 5.5 * dir, 12.5);
        pointer.lineTo(x0 + 10 * dir, 12.5);
        pointer.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(pointer);
        for (const qreal at : {14.0, 19.0}) {
            QPainterPath head;
            const qreal tip = dir > 0 ? at + 4 : 24 - at - 4;
            head.moveTo(tip, 20);
            head.lineTo(tip - 4 * dir, 16.5);
            head.lineTo(tip - 4 * dir, 23.5);
            head.closeSubpath();
            p.setPen(QPen(Qt::black, 1.2));
            p.setBrush(Qt::white);
            p.drawPath(head);
        }
        hot = QPoint(int(x0), 3);
    } else if (kind == "pen") {
        // A pen nib, writing at its tip.
        QPainterPath nib;
        nib.moveTo(4, 20);
        nib.lineTo(7, 12);
        nib.lineTo(15, 4);
        nib.lineTo(20, 9);
        nib.lineTo(12, 17);
        nib.closeSubpath();
        p.setPen(outline);
        p.setBrush(Qt::white);
        p.drawPath(nib);
        p.setPen(QPen(Qt::black, 1.3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.5, 19.5), QPointF(10, 14));
        p.setBrush(Qt::black);
        p.drawEllipse(QPointF(10.5, 13.5), 1.3, 1.3);
        hot = QPoint(4, 20);
    } else if (kind == "stretch") {
        // Rate Stretch: the edge's bracket with a two-way arrow (it stretches
        // time, not the content).
        bracket(p, head ? 4 : 20, head ? 1 : -1, Qt::white);
        twoWay(p, head ? 8 : 4, head ? 21 : 17, QColor(0xf2, 0xc9, 0x2c));
    } else if (kind == "move") {
        // Four ways at once (a joint of two panel dividers): one cross of
        // arrows, white with a dark outline as the system's resize arrows.
        // Qt's own four-way cursor is a coarse bitmap on macOS.
        static const qreal pts[][2] = {{12, 2}, {15.5, 6.5}, {13.2, 6.5}, {13.2, 10.8}, {17.5, 10.8}, {17.5, 8.5}, {22, 12}, {17.5, 15.5},
                                       {17.5, 13.2}, {13.2, 13.2}, {13.2, 17.5}, {15.5, 17.5}, {12, 22}, {8.5, 17.5}, {10.8, 17.5},
                                       {10.8, 13.2}, {6.5, 13.2}, {6.5, 15.5}, {2, 12}, {6.5, 8.5}, {6.5, 10.8}, {10.8, 10.8},
                                       {10.8, 6.5}, {8.5, 6.5}};
        QPainterPath cross;
        cross.moveTo(pts[0][0], pts[0][1]);
        for (const auto &q : pts)
            cross.lineTo(q[0], q[1]);
        cross.closeSubpath();
        p.setPen(QPen(Qt::black, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::white);
        p.drawPath(cross);
    } else if (kind == "fade") {
        // A fade handle: the arrow pointer with a small two-way arrow at its
        // foot (the handle slides along the clip), as Premiere's.
        QPainterPath pointer;
        pointer.moveTo(3, 2);
        pointer.lineTo(3, 16);
        pointer.lineTo(6.6, 13);
        pointer.lineTo(9, 18.6);
        pointer.lineTo(11.8, 17.4);
        pointer.lineTo(9.5, 12.1);
        pointer.lineTo(13.4, 12.1);
        pointer.closeSubpath();
        p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::black);
        p.drawPath(pointer);
        p.translate(0, 7.5);
        twoWay(p, 11.5, 23, Qt::white);
        hot = QPoint(3, 2);
    } else if (kind == "slip") {
        // The clip's edges stay put while its content moves between them.
        bracket(p, 3, 1, red);
        bracket(p, 21, -1, red);
        twoWay(p, 6.5, 17.5, Qt::white);
    } else if (kind == "slide") {
        // The clip as a solid block that moves, with the neighbours' edges
        // on either side that trim to follow it.
        bar(p, 3, Qt::white);
        bar(p, 21, Qt::white);
        p.setPen(QPen(Qt::black, 1.4));
        p.setBrush(red);
        p.drawRect(QRectF(9.5, 5.5, 5, 13));
        twoWay(p, 5.5, 18.5, Qt::white);
    } else if (kind == "roll") {
        // Premiere's rolling edit: two light brackets back to back, the
        // edit point a red line between them, and a red two-way arrow across
        // all three near the top and another near the bottom.
        QPainterPath bars, centre, arrows, heads;
        for (const qreal x : {9.6, 14.4}) {
            bars.moveTo(x, 3.5);
            bars.lineTo(x, 20.5);
        }
        centre.moveTo(12, 3);
        centre.lineTo(12, 21);
        for (const qreal y : {8.5, 15.5}) {
            arrows.moveTo(6, y);
            arrows.lineTo(18, y);
            addHead(heads, 3, y, -1, 3.6, 3);
            addHead(heads, 21, y, 1, 3.6, 3);
        }
        QPainterPath all = bars;
        all.addPath(centre);
        all.addPath(arrows);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kHalo, 1.4 + 3.6, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(all);
        p.setPen(QPen(kHalo, 3.6, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(heads);
        const QPen outline(Qt::black, 3.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
        p.setPen(outline);
        p.drawPath(all);
        p.setPen(QPen(Qt::black, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(heads);
        p.setPen(QPen(kHalo, 1.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(bars);
        // The arrows' outline cuts across the light bars, as in Premiere.
        p.setPen(outline);
        p.drawPath(arrows);
        p.setPen(QPen(red, 1.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.drawPath(centre);
        p.drawPath(arrows);
        p.setPen(Qt::NoPen);
        p.setBrush(red);
        p.drawPath(heads);
        p.setBrush(Qt::NoBrush);
    } else {
        // The trim cursor, red for a regular trim, yellow for a ripple: the
        // bracket's feet and arrow point into the clip, its bar (the hot
        // spot) sits on the edit point.
        const QColor color = kind == "ripple" ? yellow : red;
        const int dir = head ? 1 : -1;          // into the clip
        const qreal edge = head ? 8 : 16;       // the bracket's bar
        stemBracket(p, edge, dir, color);
        hot = QPoint(int(edge), 12);
    }
    p.end();
    return QCursor(pixmap, int(std::lround(hot.x() * scale)), int(std::lround(hot.y() * scale)));
}

} // namespace

void TrimCursors::setCursorSize(int pixels)
{
    pixels = std::clamp(pixels, 16, 128);
    if (pixels == sizePixels)
        return;
    sizePixels = pixels;
    ++cacheGeneration;
}

int TrimCursors::cursorSize()
{
    return sizePixels;
}

QPointF TrimCursors::pointerIn(QQuickItem *item) const
{
    return item ? item->mapFromGlobal(QPointF(QCursor::pos())) : QPointF();
}

bool TrimCursors::save(const QString &kind, bool head, const QString &path) const
{
    return make(kind, head).pixmap().save(path);
}

void TrimCursors::apply(QQuickItem *item, const QString &kind, bool head) const
{
    if (!item)
        return;
    static QHash<QString, QCursor> cache;
    static int generation = 0;
    if (generation != cacheGeneration) {
        cache.clear();
        generation = cacheGeneration;
    }
    const QString key = kind + (head ? "/head" : "/tail");
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, make(kind, head));
    item->setCursor(it.value());
}

int TrimCursors::cursorShapeAt(QQuickItem *anyItem, double sceneX, double sceneY) const
{
#if defined(A1EDIT_QUICK_PRIVATE) && QT_CONFIG(cursor)
    QQuickWindow *window = anyItem ? anyItem->window() : nullptr;
    if (!window)
        return -1;
    const QPointF scene(sceneX, sceneY);
    // Qt 6.11 added the item-local position; 6.9 and 6.10 take only the
    // scene position (CI builds with 6.9).
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    const auto found = QQuickWindowPrivate::get(window)->findCursorItemAndHandler(
        window->contentItem(), window->contentItem()->mapFromScene(scene), scene);
#else
    const auto found = QQuickWindowPrivate::get(window)->findCursorItemAndHandler(window->contentItem(), scene);
#endif
    return found.first ? int(found.first->cursor().shape()) : -1;
#else
    Q_UNUSED(anyItem);
    Q_UNUSED(sceneX);
    Q_UNUSED(sceneY);
    return -1;
#endif
}

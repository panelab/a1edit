#pragma once

#include <QObject>
#include <QPointF>

class QQuickItem;

// Premiere's trim cursors, drawn once: a bracket facing the edit point with
// an arrow beside it, red for a regular trim, yellow for a ripple trim, and
// back-to-back brackets for a rolling edit. Slip shows fixed brackets with
// a two-way arrow between them, slide a clip block between two neighbour
// edges. QML's cursorShape only knows the
// system shapes, so an item gets one through apply().
class TrimCursors : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // kind: "trim", "ripple", "roll", "slip", "slide" or "fade" (a fade
    // handle's arrow); head: the clip's start edge (slip, slide and fade
    // ignore it).
    Q_INVOKABLE void apply(QQuickItem *item, const QString &kind, bool head) const;
    // The drawn cursor as an image file, to look at one (tests, docs).
    Q_INVOKABLE bool save(const QString &kind, bool head, const QString &path) const;
    // The desktop's cursor size in pixels (24 is the drawn size); cursors
    // already made are drawn again at the new size.
    Q_INVOKABLE void setCursorSize(int pixels);
    static int cursorSize();
    // The cursor the window shows at a scene point, as Qt picks it (the
    // topmost item there with a cursor of its own): a Qt::CursorShape,
    // Qt::BitmapCursor for a drawn one, -1 for none or when unknown. For
    // tests: an overlay's default arrow once hid every drawn cursor.
    Q_INVOKABLE int cursorShapeAt(QQuickItem *anyItem, double sceneX, double sceneY) const;
    // Where the pointer is now, in `item`'s coordinates: a tooltip on
    // something wide (a clip, a bar along a ruler) opens beside the pointer
    // rather than at the item's middle or its scrolled-away start.
    Q_INVOKABLE QPointF pointerIn(QQuickItem *item) const;
};

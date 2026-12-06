#pragma once

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// Opacity masks of every shape, for both renderers: Ellipse, Rectangle,
// 4-Point Polygon and Free Draw Bezier. A polygon's or path's points are
// kept relative to the mask's box (-0.5..0.5 across and down), so moving,
// sizing, turning and tracking the mask (Mask Center, Width, Height,
// Rotation, all keyframable) carries them along.
namespace maskshape {

enum Shape { None = 0, Ellipse = 1, Rectangle = 2, Polygon = 3, Bezier = 4 };
// Mask Blend Mode: how a mask joins the masks above it in the stack.
enum Blend { Add = 0, Subtract = 1, Intersect = 2, Difference = 3 };
// One coverage value joined to the coverage above (0..255).
inline int blendCoverage(int above, int mask, int mode)
{
    switch (mode) {
    case Subtract: return above * (255 - mask) / 255;
    case Intersect: return above * mask / 255;
    case Difference: return above > mask ? above - mask : mask - above;
    }
    return above > mask ? above : mask;
}

// "x,y;x,y;..." to points, and back.
QVector<QPointF> parsePoints(const QString &text);
QString formatPoints(const QVector<QPointF> &points);

// Pen paths keep Bezier handles with their points, as Illustrator does:
// "x,y,inX,inY,outX,outY" per point, the handles offsets from the point in
// the same box fractions. `handles` holds two per point (in, out), or is
// empty: then a Free Draw Bezier curves through its points (Catmull-Rom)
// and a polygon is straight. With handles every segment is the cubic
// p[i], p[i] + out[i], p[i+1] + in[i+1], p[i+1]: a point with both handles
// zero is a corner.
QVector<QPointF> parseHandles(const QString &text);
QString formatPoints(const QVector<QPointF> &points, const QVector<QPointF> &handles);
// The handles that draw exactly the curve a handle-less Free Draw Bezier
// draws through `points` (so editing one handle leaves the rest in place).
QVector<QPointF> smoothHandles(const QVector<QPointF> &points);
// The point at `t` on segment `i` (to the next point, closed), and the
// segment split there: the new point's handles and the trimmed handles
// either side, so a point added on a curve doesn't change its shape.
struct Split {
    QPointF point, in, out;   // the new point and its handles
    QPointF prevOut, nextIn;  // segment ends' handles after the split
};
Split splitSegment(const QVector<QPointF> &points, const QVector<QPointF> &handles, int i, double t);
// The segment and t nearest `p` (all in box fractions scaled by `scale`
// to pixels, so distance is measured on screen).
void nearestOnPath(const QVector<QPointF> &points, const QVector<QPointF> &handles, QPointF p, QSizeF scale, int *segment, double *t);
// The points a new polygon or path starts with: the box's corners.
QVector<QPointF> defaultPoints();

// The mask's outline in layer pixels: `box` is the mask's box there,
// turned `rotation` degrees about its center, grown (or shrunk, negative)
// by `expansion` pixels.
// `roundness` rounds its corners by that radius (Rounded Corners).
QPainterPath path(int shape, const QRectF &box, double rotation, double expansion, const QVector<QPointF> &points,
                  const QVector<QPointF> &handles = {}, double roundness = 0);

// The mask as coverage (white inside) at `size`, for a layer `layerSize`
// pixels big, with its edge softened by `feather` layer pixels.
QImage coverage(int shape, const QRectF &box, double rotation, double expansion, double feather, const QVector<QPointF> &points,
                QSizeF layerSize, QSize size, const QVector<QPointF> &handles = {}, double roundness = 0);

}

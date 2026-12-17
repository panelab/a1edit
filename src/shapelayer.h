#pragma once

#include "effects.h"

#include <QPainterPath>

// Shape layer extras (A10 #76 to #78) for the graphics' Shape layer: the
// Star, Round Corners on polygons and stars, and the operators After
// Effects puts on shape groups, applied to the layer's outline in this
// order: Offset Paths, Wiggle Paths, Trim Paths, Repeater, Merge Paths. Every one is a
// keyframable parameter of the Shape layer; at their defaults the outline
// comes back unchanged.
namespace shapelayer {

// An outline flattened once and walked by distance: pointAtPercent() and
// angleAtPercent() measure the whole path again on every call, so sampling
// an outline at n points with them costs n times its length (29 ms for a
// Wiggle on one rounded star). Lengths along the outline as Qt counts them:
// the pieces end to end, the jumps between them free.
struct Walker {
    QVector<QPointF> points;
    QVector<double> along; // distance at each point
    QVector<bool> starts;  // a point that begins a piece (no segment to it)
    double length = 0;
    bool closed = false;   // ends where it starts

    explicit Walker(const QPainterPath &path);
    // By distance from the start; past the ends of the outline, on along
    // the end's direction.
    QPointF pointAtDistance(double d) const;
    // The unit direction of travel (y down).
    QPointF tangentAtDistance(double d) const;
    // By fraction 0..1 of the length; the angle in degrees counterclockwise
    // from the x axis, y up (angleAtPercent's).
    QPointF pointAt(double t) const;
    double angleAt(double t) const;

private:
    std::pair<int, double> locate(double d) const;
};

// The Shape layer's extra parameters, appended to its definition.
QVector<ParamDef> params();

// A regular polygon (star false) or star inscribed in w x h centered on
// 0,0, a point at the top, its corners rounded by the layer's Round Corners.
QPainterPath regular(const Effect &e, double time, double w, double h, bool star);

// The operators over an outline; `time` in frames at `fps`.
QPainterPath operators(const QPainterPath &path, const Effect &e, double time, double fps);

// Whether the operators move the outline with time on their own, keys or
// none (Wiggle Paths drifts at Wiggles/Second): a graphic holding such a
// layer is drawn again every frame, not cached as a still.
bool movesOverTime(const Effect &e);

// The closed and open pieces an outline is made of, curves kept.
QVector<QPainterPath> pieces(const QPainterPath &path);

// Merge Paths over shapes: 1 Merge (their union), 2 Subtract (the first
// less all the others), 3 Intersect (where all of them overlap), 4 Exclude
// Intersections (where an odd number of them cover). 0 gives nothing.
QPainterPath merge(const QVector<QPainterPath> &shapes, int mode);

// Trim Paths alone: the part of the outline from `start` to `end` (0..1 of
// its length), turned by `offset` (0..1, wrapping), as an open path.
QPainterPath trim(const QPainterPath &path, double start, double end, double offset);

}

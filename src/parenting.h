#pragma once

#include <QString>

#include <QPointF>
#include <QTransform>

struct Clip;
struct Layer;
struct TimelineState;

// Parenting, as in After Effects: a child clip follows its parent's move,
// turn and scale. The clip item holds the parent's id ("parent") and where
// the parent stood when I linked them ("parentRest"), so linking never makes
// the child jump; from then on the child moves by however far the parent
// has moved from there. Parents can have parents. A null object is a
// Transparent Video clip used only as a parent.
namespace parenting {

// Made once: the render looks these up for every clip of every frame, and a
// const char * key built a QString per lookup.
inline const QString &parentKey()
{
    static const QString key = QStringLiteral("parent");
    return key;
}
inline const QString &restKey()
{
    static const QString key = QStringLiteral("parentRest");
    return key;
}

// Where a clip's own transform puts its pivot at sequence frame `frame`,
// with its turn and scale, its parents included.
struct Pose {
    QPointF pivot;
    double rotation = 0;
    double scaleX = 1, scaleY = 1;
};
Pose poseOf(const TimelineState &state, const Clip &clip, double frame, int depth = 0);

// How a child is moved at `frame` by its parent: a map for points in
// sequence pixels plus the turn and scale it adds. `active` is false for a
// clip without a parent.
struct Delta {
    bool active = false;
    QTransform map;
    double rotation = 0;
    double scaleX = 1, scaleY = 1;
};
Delta delta(const TimelineState &state, const Clip &clip, double frame, int depth = 0);
void apply(const Delta &delta, Layer *layer);

// True when making `parent` the parent of `child` would loop back to it.
bool wouldCycle(const TimelineState &state, int child, int parent);
// Links `child` to `parent` (0 unlinks) at sequence frame `frame`.
bool link(TimelineState &state, int child, int parent, double frame);

}

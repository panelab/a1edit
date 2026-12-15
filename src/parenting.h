#pragma once
#include <QString>
#include <QPointF>
#include <QTransform>
struct Clip;
struct Layer;
struct TimelineState;
namespace parenting {
inline const QString &parentKey() { static const QString key = QStringLiteral("parent"); return key; }
inline const QString &restKey() { static const QString key = QStringLiteral("parentRest"); return key; }

struct Pose {
    QPointF pivot;
    double rotation = 0;
    double scaleX = 1, scaleY = 1;
};
Pose poseOf(const TimelineState &state, const Clip &clip, double frame, int depth = 0);
struct Delta {
    bool active = false;
    QTransform map;
    double rotation = 0;
    double scaleX = 1, scaleY = 1;
};
Delta delta(const TimelineState &state, const Clip &clip, double frame, int depth = 0);
void apply(const Delta &delta, Layer *layer);
bool wouldCycle(const TimelineState &state, int child, int parent);
bool link(TimelineState &state, int child, int parent, double frame);
}

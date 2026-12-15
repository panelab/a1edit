#pragma once
#include "compositor.h"
#include <QImage>
#include <QPointF>
#include <QVector>
struct Clip;
struct TimelineState;
namespace motionblur {
inline const char *switchKey() { return "motionBlur"; }
bool switchedOn(const Clip &clip);
struct Placement {
    QPointF center;
    QSizeF size;
    double rotation = 0;
    QPointF anchor;
};
Placement place(const Layer &layer, const Layer::Sample &sample);
QVector<double> offsets(double angle, double phase, int count);
struct Pose {
    QPointF position;
    double scaleX = 1, scaleY = 1;
    double rotation = 0;
    QPointF anchor;
};
enum Part { MotionPart = 1, TransformPart = 2, BehaviorPart = 4 };
Pose pose(const Clip &clip, double time, double seconds, double fps, int parts);
Layer::Sample poseChange(const TimelineState &state, const Clip &clip, double frame, double time, double offset);
int adaptiveCount(double travel, int minimum, int limit);
void apply(const TimelineState &state, const Clip &clip, double frame, double time, double scale, int cap, Layer *layer);
Layer flattened(const Layer &layer, const FrameLayers &frame, QSize size);
}

#pragma once
#include "effects.h"
#include <QPointF>
struct Clip;
namespace behaviors {
bool handles(const QString &type);
QVector<EffectDef> definitions();
struct Change {
    QPointF offset;
    double scale = 1;
    double rotation = 0;
    double opacity = 1;
};
Change evaluate(const Effect &effect, double seconds, double clipSeconds);
Change combined(const Clip &clip, double seconds, double clipSeconds);
struct Block { double start = 0, length = 1; };
Block block(const Effect &effect, double clipSeconds);
void setBlock(Effect &effect, double from, double to, double clipSeconds);
double easeOutCubic(double t);
double easeOutBack(double t, double overshoot);
double easeOutBounce(double t, int bounces);
double easeOutElastic(double t, double period);
}

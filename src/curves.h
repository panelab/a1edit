#pragma once
#include "effects.h"
#include <QString>
#include <QStringList>
namespace curves {
QStringList presets();
QString presetName(const QString &id);
struct Bezier { double x1 = 1.0 / 3, y1 = 0, x2 = 2.0 / 3, y2 = 1; };
bool bezierFor(const QString &id, Bezier *out);
bool apply(Param &param, int index, const QString &id);
bool apply(Param &param, int index, const Bezier &curve);
bool read(const Param &param, int index, Bezier *out);
bool reverse(Param &param, double from, double to);
}

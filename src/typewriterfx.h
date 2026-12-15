#pragma once
#include "effects.h"
#include <QImage>
#include <QRect>
#include <QVector>
namespace typewriterfx {
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
QVector<QRect> characters(const QImage &image, int join = 1);
int shownCount(const Effect &effect, double time, double seconds, double clipSeconds, int total);
QImage reveal(const QImage &image, const Effect &effect, double time, double seconds, double clipSeconds);
}

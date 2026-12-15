#pragma once
#include "effects.h"
#include "layerfx.h"
#include <QImage>
#include <QVector>
namespace generators {
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
QImage fractalNoise(const Effect &effect, const layerfx::Context &context, QSize pixels);
QImage progressBar(const Effect &effect, const layerfx::Context &context, QSize pixels);
QImage audiogram(const Effect &effect, const layerfx::Context &context, QSize pixels);
QVector<float> spectrum(const QString &path, double seconds, int bands);
QVector<float> waveform(const QString &path, double seconds);
}

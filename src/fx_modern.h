#pragma once
#include "effects.h"
#include "layerfx.h"
#include <QStringList>
#include <QVariantMap>
#include <QVector>
namespace modernfx {
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
int inputTrack(const Effect &effect, double time);
QStringList pointKeys(const QString &type);
QVariantMap surprise(const QString &type, quint32 seed);
inline bool isModernKind(int kind) { return kind >= 100; }
void run(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay, float *out);
}

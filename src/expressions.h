#pragma once
#include "effects.h"
#include <QString>
struct Clip;
struct TimelineState;
namespace expressions {
QVector<EffectDef> controlDefinitions();
bool isControl(const QString &type);
QString loopKey(const QString &param);
QString wiggleKey(const QString &param);
QString expressionKey(const QString &param);
inline QString fpsKey() { return QStringLiteral("@fps"); }
bool any(const QVariantMap &strings);
double apply(const Effect &effect, const QString &key, const Param *param, double base, double time);
int loopMode(const QString &name);
double loopedValue(const Param &param, double time, int mode, int side = 0);
double noise(double x, quint32 seed);
class Scope {
public:
    Scope(const TimelineState *state, const Clip *clip); ~Scope(); Scope(const Scope &) = delete; Scope &operator=(const Scope &) = delete;
private:
    const TimelineState *m_state;
    const Clip *m_clip;
};
double evaluate(const QString &source, double value, double time, double fps, quint32 seed, QString *error = nullptr);
QString check(const TimelineState &state, const Clip &clip, const Effect &effect, const QString &key, double time);
}

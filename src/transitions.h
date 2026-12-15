#pragma once
#include <QColor>
#include <QImage>
#include <QPair>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <array>
struct TimelineState;
struct Clip;
struct FrameLayers;
namespace transitions {
struct Info {
    QString type;
    const char *name;
    const char *category;
    int kind;
    bool video = true;
    bool listed = true;
};
const QVector<Info> &all();
const Info *find(const QString &type);
bool twoSided(const QString &type);
inline int shaderFamily(int kind) { return kind >= 100 ? 2 : kind >= 60 ? 1 : 0; }
QVariantList settingsFor(const QString &type);
QVariant settingValue(const QString &type, const QVariantMap &settings, const QString &key);
struct Params {
    int kind = 0;
    double progress = 0;
    bool reverse = false;
    double antiAlias = 1;
    double border = 0;
    QColor borderColor = Qt::black;
    int direction = 0;
    QPointF center{0.5, 0.5};
    double a = 0, b = 0, c = 0;
    double d = 0, e = 0, f = 0;
    int easing = 3;
    double angle = 0;
    double seed = 0;
    QColor fill = QColor(128, 128, 128);
    QImage gradient;
};
Params paramsFor(const QString &type, const QVariantMap &settings, double progress);
QString drawnType(const QString &type, const QVariantMap &settings);
double shapedProgress(const QString &type, const QVariantMap &settings, double t);
bool eases(const QString &type);
double easeDefault(const QString &type);
double easeCurve(double in, double out, double t);
double audioFadeGain(const QString &type, double t, bool incoming);
QImage preview(const QString &type, const QVariantMap &settings, double progress, const QImage &from, const QImage &to);
QImage letterPicture(const QString &letter, const QColor &ground, QSize size);
using Packed = std::array<float, 36>;
bool isModern(const QString &type);
QVariantMap surprise(const QString &type, quint32 seed);
Packed pack(const Params &params, QSizeF sequence, QSizeF output);
QImage render(const QImage &from, const QImage &to, const Params &params, QSizeF sequence);
void pairLayers(const TimelineState &state, double frame, const QVector<QPair<int, int>> &starts, FrameLayers *out);
}

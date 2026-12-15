#pragma once
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QImage>
#include <QVector>
struct Clip;
struct Effect;
struct EffectDef;
struct Layer;
struct TimelineState;
namespace screenfx {
void appendCatalog(QVector<EffectDef> &defs);
bool handles(const QString &type);
struct ZoomBlock {
    double start = 0;
    double length = 0;
    double scale = 2;
    double x = 0.5;
    double y = 0.5;
    bool follow = false;
    bool spotlight = false;
    bool operator==(const ZoomBlock &) const = default;
};
QVector<ZoomBlock> zoomBlocks(const Effect &effect);
void setZoomBlocks(Effect &effect, QVector<ZoomBlock> blocks);
double spring(double t, double tension, double damping);
void springFor(const Effect &effect, double time, double *tension, double *damping);
struct Camera {
    double scale = 1;
    QPointF center{0.5, 0.5};
    double spot = 0;
    QRectF spotRect;
};
Camera camera(const Effect &effect, double time, double fps, const QString &cursorFile, QRectF picture = QRectF(0, 0, 1, 1), bool within = false);
bool zoomsWithin(const Clip &clip, const Effect &zoom, double time);
bool splitBlock(QVector<ZoomBlock> &blocks, int index, double at);
double nextZoomAmount(double scale);
struct CursorEvent {
    double t = 0;
    double x = 0, y = 0;
    int kind = 0;
    QString key;
};
struct Sidecar {
    double width = 0, height = 0;
    QVector<CursorEvent> moves;
    QVector<CursorEvent> clicks;
    QVector<CursorEvent> keys;
    bool valid() const { return width > 0 && height > 0; }
};
QString sidecarPath(const QString &media);
const Sidecar &sidecar(const QString &media);
bool writeSidecar(const QString &media, const Sidecar &data);
bool cursorAt(const Sidecar &data, double seconds, double smoothing, QPointF *at);
double cursorIdle(const Sidecar &data, double seconds);
QVector<ZoomBlock> autoZoomFromEvents(const Sidecar &data, double fps, double scale, double gap = 1.6);
struct MotionSample {
    double seconds = 0;
    double changed = 0;
    QRectF box;
};
QVector<MotionSample> motionSamples(const QVector<QImage> &frames, double step);
QVector<ZoomBlock> autoZoomFromMotion(const QVector<MotionSample> &samples, double fps, double maxScale = 2.5);
QVector<ZoomBlock> analyzeMotion(const QString &file, double fps);
void beforeLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                 bool preview, Layer &layer, QVector<Layer> *layers);
void afterLayer(const TimelineState &state, const Clip &clip, double time, qint64 frame, QSizeF sequence, double scale,
                bool preview, const Layer &layer, int first, QVector<Layer> *layers);
void setEditingClip(int clipId);
int editingClip();
}

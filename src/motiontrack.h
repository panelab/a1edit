#pragma once
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <functional>
struct Clip;
struct Layer;
struct TimelineState;
namespace motiontrack {
using Picture = std::function<QImage(int)>;
using Progress = std::function<bool(double)>;
QVector<QPointF> trackPoint(const QImage &first, QPointF start, const Picture &picture, int count, const Progress &progress = {});
using Finder = std::function<QVector<QRectF>(const QImage &)>;
QVector<QRectF> followFace(const Picture &picture, int count, const Progress &progress = {}, const Finder &finder = {});
QPointF toSequence(const TimelineState &state, const Clip &clip, const Layer &shown, double atFrame, double frame, QPointF fraction);
QPointF toPicture(const Layer &shown, QPointF point);
bool attach(TimelineState &state, int target, const QVector<double> &frames, const QVector<QPointF> &points);
int addFaceBlur(TimelineState &state, int id, const QVector<double> &frames, const QVector<QRectF> &boxes, double blurriness = 60);
}

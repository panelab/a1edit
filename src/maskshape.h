#pragma once
#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
namespace maskshape {
enum Shape { None = 0, Ellipse = 1, Rectangle = 2, Polygon = 3, Bezier = 4 };
enum Blend { Add = 0, Subtract = 1, Intersect = 2, Difference = 3 };
inline int blendCoverage(int above, int mask, int mode) {
    switch (mode) {
    case Subtract: return above * (255 - mask) / 255;
    case Intersect: return above * mask / 255;
    case Difference: return above > mask ? above - mask : mask - above;
    }
    return above > mask ? above : mask;
}

QVector<QPointF> parsePoints(const QString &text);
QString formatPoints(const QVector<QPointF> &points);
QVector<QPointF> parseHandles(const QString &text);
QString formatPoints(const QVector<QPointF> &points, const QVector<QPointF> &handles);
QVector<QPointF> smoothHandles(const QVector<QPointF> &points);
struct Split {
    QPointF point, in, out;
    QPointF prevOut, nextIn;
};
Split splitSegment(const QVector<QPointF> &points, const QVector<QPointF> &handles, int i, double t);
void nearestOnPath(const QVector<QPointF> &points, const QVector<QPointF> &handles, QPointF p, QSizeF scale, int *segment, double *t);
QVector<QPointF> defaultPoints();
QPainterPath path(int shape, const QRectF &box, double rotation, double expansion, const QVector<QPointF> &points,
                  const QVector<QPointF> &handles = {}, double roundness = 0);
QImage coverage(int shape, const QRectF &box, double rotation, double expansion, double feather, const QVector<QPointF> &points,
                QSizeF layerSize, QSize size, const QVector<QPointF> &handles = {}, double roundness = 0);
}

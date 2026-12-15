#pragma once
#include "effects.h"
#include <QPainterPath>
namespace shapelayer {
struct Walker {
    QVector<QPointF> points;
    QVector<double> along;
    QVector<bool> starts;
    double length = 0;
    bool closed = false;
    explicit Walker(const QPainterPath &path);
    QPointF pointAtDistance(double d) const;
    QPointF tangentAtDistance(double d) const;
    QPointF pointAt(double t) const;
    double angleAt(double t) const;
private:
    std::pair<int, double> locate(double d) const;
};
QVector<ParamDef> params();
QPainterPath regular(const Effect &e, double time, double w, double h, bool star);
QPainterPath operators(const QPainterPath &path, const Effect &e, double time);
QVector<QPainterPath> pieces(const QPainterPath &path);
QPainterPath merge(const QVector<QPainterPath> &shapes, int mode);
QPainterPath trim(const QPainterPath &path, double start, double end, double offset);
}

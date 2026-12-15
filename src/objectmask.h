#pragma once
#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QVector>
#include <vector>
namespace objectmask {
struct Selection {
    int width = 0, height = 0;
    std::vector<uint8_t> inside;
    int area = 0;
};
Selection select(const QImage &picture, QPoint seed);
Selection fromMask(const QImage &mask, QPointF keep);
QVector<QPointF> outline(const Selection &selection, int maxPoints = 64);
std::vector<uint8_t> cutGrid(int w, int h, const std::vector<float> &objectCost, const std::vector<float> &backgroundCost,
                             const std::vector<float> &right, const std::vector<float> &down);
}

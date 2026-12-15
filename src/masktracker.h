#pragma once
#include <QImage>
#include <QVector>
#include <atomic>
#include <functional>
namespace masktrack {
enum Method { Location = 0, LocationScale = 1, LocationScaleRotation = 2 };
enum Track { TrackPosition = 1, TrackScale = 2, TrackRotation = 4 };
constexpr int kFlagged = 8;
constexpr int kShape = 16;
constexpr int kPerspective = 32;
int flagsOf(int method);
int methodOf(int flags);
bool validMethod(int method);
struct Mask {
    double x = 0.5, y = 0.5;
    double width = 0.5, height = 0.5;
    double rotation = 0;
};
struct PlanarFrame {
    QVector<QPointF> corners;
    double confidence = 1.0;
    bool uncertain = false;
};
QVector<Mask> track(const QImage &first, const Mask &start, const std::function<QImage(int)> &picture, int count, int method,
                    const std::function<bool(double)> &progress = {});
QVector<PlanarFrame> trackPerspective(const QImage &first, const QVector<QPointF> &startCorners, const std::function<QImage(int)> &picture, int count,
                                      const std::function<bool(double)> &progress = {});
}

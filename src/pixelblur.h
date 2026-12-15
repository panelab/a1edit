#pragma once
#include <QString>
#include <QVector>
#include <QtGlobal>
#include <functional>
namespace pixelblur {
double exposure(double angle, double sourceFps, double sequenceFps, double speed);
int maxSamples(int quality);
int analysisFactor(int width, int detail);
struct Field {
    int cols = 0, rows = 0;
    double block = 8;
    QVector<float> dx, dy;
    bool isEmpty() const { return cols == 0; }
    void at(double x, double y, float *outX, float *outY) const; Field negated() const;
};
struct Gray {
    int w = 0, h = 0;
    QVector<uchar> px;
};
Gray downsample(const void *luma, int w, int h, int bytes, int bits, int factor);
Field motion(const Gray &from, const Gray &to, int factor);
template <typename T>
void blurPlane(const T *src, T *dst, int w, int h, int stride, const Field &forward, const Field &backward, double exposure, int maxSamples, double fieldScale);
bool render(const QString &source, const QString &target, double exposure, int quality, int detail, const std::function<bool(double)> &progress, QString *error);
}

#pragma once
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>
#include <array>
#include <vector>
namespace matte {
constexpr int kWorkSize = 384;
struct Stroke {
    bool include = true;
    double radius = 0.02;
    QVector<QPointF> points;
    bool operator==(const Stroke &) const = default;
};
struct KeyStrokes {
    double time = 0;
    QVector<Stroke> strokes;
};
QString strokesToJson(const QVector<KeyStrokes> &keys);
QVector<KeyStrokes> strokesFromJson(const QString &json);
QImage working(const QImage &picture);
struct Gmm {
    static constexpr int K = 5;
    struct Component {
        double weight = 0;
        std::array<double, 3> mean{};
        std::array<double, 9> inverse{};
        double logNorm = 0;
    };
    std::array<Component, K> parts;
    int used = 0;
    bool fit(const std::vector<float> &rgb);
    double cost(const float *c) const;
};
struct Models {
    Gmm subject, backdrop;
    bool valid = false;
};
QImage cutKey(const QImage &picture, const QVector<Stroke> &strokes, Models *models = nullptr);
QImage cutNext(const QImage &picture, const QImage &previousPicture, const QImage &previous, Models &models, const QVector<Stroke> &strokes = {});
QImage difference(const QImage &picture, const QImage &plate, double threshold, double softness);
QImage guided(const QImage &guide, const QImage &matte, int radius, double epsilon);
QImage adjust(const QImage &matte, double shift, double choke, double feather);
QImage blend(const QVector<QImage> &mattes, const QVector<double> &weights);
QColor backdrop(const QImage &picture, const QImage &matte);
std::vector<uint8_t> paint(const QVector<Stroke> &strokes, int w, int h);
struct KeySetup {
    QColor color;
    double tolerance = 30;
    double softness = 12;
    double spill = 50;
    double coverage = 0;
};
KeySetup smartKey(const QImage &picture);
}

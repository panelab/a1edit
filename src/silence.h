#pragma once
#include <QJsonObject>
#include <QVector>
#include <functional>
struct SequenceSet;
namespace silence {
struct Range {
    qint64 start = 0;
    qint64 end = 0;
    bool operator==(const Range &) const = default;
};
struct Levels {
    double fps = 30;
    qint64 from = 0;
    QVector<float> rmsDb;
    QVector<float> peakDb;
    double integratedLufs = -120;
    double truePeakDb = -120;
    double loudnessRange = 0;
};
Levels measure(const SequenceSet &scene, qint64 from, qint64 to, const std::function<bool(double)> &progress = {});
QVector<Range> silentRanges(const QVector<float> &rmsDb, qint64 from, double thresholdDb, qint64 minFrames, qint64 padFrames);
QJsonObject summary(const Levels &levels, double thresholdDb, qint64 minFrames, qint64 padFrames, int buckets);
QVector<Range> speechRegions(const QVector<float> &samples, int rate, double thresholdDb, qint64 minGap, qint64 padSamples);
}

#pragma once
#include <atomic>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>
struct Effect;
namespace colorpipe {
struct Options {
    std::atomic<bool> tetrahedral{true};
    std::atomic<float> hdrWhite{203.0f};
    std::atomic<bool> manageLog{false};
    std::atomic<bool> linearEffects{false};
    std::atomic<bool> passthrough{false};
};
Options &options();
enum LogTransfer {
    SLog3 = 3, VLog = 4, LogC3 = 5, FLog = 6, AppleLog = 7,
    AcesCct = 8, LLog = 9, LogC4 = 10, CanonLog = 11, CanonLog2 = 12, CanonLog3 = 13, DLog = 14, Log3G10 = 15,
    SLog1 = 16, SLog2 = 17, SLog3Gamut3 = 18, FLog2020 = 19, Dcdm = 20, P3Hlg = 21, P3Pq = 22, Rec601Ntsc = 23,
    Rec601Pal = 24, Rec709Scene = 25, Rec2020Scene = 26, Rec2100HlgScene = 27, Rec2100PqScene = 28, SRgb = 29,
    LastTransfer = SRgb
};
QList<int> inputSpaces();
inline bool uses601(int transfer) { return transfer == Rec601Ntsc || transfer == Rec601Pal; }
constexpr int PreserveRgb = 99;
int logTransferFor(const QString &path);
int cachedLogTransferFor(const QString &path);
QString logTransferName(int transfer);
void setLogOverride(const QString &path, int transfer);
int logOverride(const QString &path);
int logGeneration();
void setInputLut(const QString &path, const QString &lut);
QString inputLut(const QString &path);
void logToSdr(float rgb[3], int transfer);
float inputToLinear(float decoded, int transfer);
}

struct ColorLut {
    int size = 0;
    QImage image;
    quint64 serial = nextSerial();
    static quint64 nextSerial() { static std::atomic<quint64> counter{0}; return ++counter; }
    bool isNull() const { return size < 2 || image.isNull(); }
    void apply(float &r, float &g, float &b) const; void applyTetrahedral(float &r, float &g, float &b) const;
};
struct ToneCurve {
    QVector<QPointF> points;
    static ToneCurve parse(const QString &text);
    QString toString() const;
    bool isIdentity() const;
    double at(double x) const;
    double atPeriodic(double x) const;
    double atFlat(double x) const;
};
namespace lumetri {
std::shared_ptr<const ColorLut> bake(const Effect &lumetri, double time);
std::shared_ptr<const ColorLut> bakeStack(const QVector<const Effect *> &effects, double time);
bool isColorEffect(const QString &type);
Effect withSections(const Effect &lumetri);
bool writeCube(const QString &path, const QVector<const Effect *> &effects, double time, const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);
bool writeLook(const QString &path, const QVector<const Effect *> &effects, double time, const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);
std::shared_ptr<const ColorLut> bakeWithInput(const QString &inputPath, const std::function<void(float &, float &, float &)> &middle,
                                              const QString &middleKey, const std::shared_ptr<const ColorLut> &after);
std::shared_ptr<const ColorLut> loadCube(const QString &path, QString *error = nullptr);
void wheelColor(double x, double y, float rgb[3]);
void colorModeWhiteBalance(double r, double g, double b, double &temperature, double &tint);
}

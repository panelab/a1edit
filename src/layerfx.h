#pragma once
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>
struct Clip;
struct ColorLut;
struct FrameLayers;
struct Effect;
struct Layer;
namespace puppet { struct Warp; }
namespace layerfx {
constexpr int kPuppetKind = 37;
struct Pass {
    int kind = 0;
    float p[96] = {};
    QImage image;
    bool intermediate = false;
    bool original = false;
    std::shared_ptr<FrameLayers> input;
    struct Mask {
        int shape = 0;
        QRectF rect;
        double rotation = 0, expansion = 0, feather = 0, opacity = 1;
        bool invert = false;
        double roundness = 0;
        int blend = 0;
        QVector<QPointF> points;
        QVector<QPointF> handles;
        QSizeF layerSize;
        std::vector<Mask> more;
        bool operator==(const Mask &) const = default;
    } mask;
    std::shared_ptr<const ColorLut> lut;
    QVector<Mask> channels;
    std::shared_ptr<const puppet::Warp> warp;
};
QImage maskCoverage(const Pass::Mask &mask, QSize size);
void readMask(const Effect &effect, double time, QSizeF layerSize, Pass::Mask *mask);
QImage channelCoverage(const Pass &pass, QSize size);
constexpr int kMaxAdjustMasks = 7, kMaxAdjustShapes = 4;
void addColorAdjust(QVector<Pass> &passes, const Effect &adjust, const QVector<const Effect *> &masks, double time, QSizeF layerSize);
struct Context {
    double time = 0;
    double seconds = 0;
    QSizeF frame;
    double scale = 1;
    double motionScale = 1;
    const Clip *clip = nullptr;
    double fps = 30;
    bool background = true;
    const Layer *layer = nullptr;
};
bool handles(const QString &type);
void add(QVector<Pass> &passes, const Effect &effect, const Context &context);
Pass viewPass(double pan, double tilt, double fov, double aspect, int layout);
QImage drawParticles(const Effect &effect, const Context &context, QSize pixels);
int particleSpriteDecodes();
void apply(QImage &image, const QVector<Pass> &passes);
void applyPlain(QImage &image, const QVector<Pass> &passes);
int inputTrack(const Effect &effect, double time);
void fitDefaults(Effect &effect, QSizeF frame);
QStringList pointKeys(const QString &type);
constexpr int kFieldColumns = 6, kFieldRows = 4;
struct RollingMotion {
    QPointF velocity;
    QVector<QPointF> field;
};
bool rollingMotion(const QString &path, double fps, double time, bool detailed, bool background, RollingMotion *out);
}

#pragma once
#include <QColor>
#include <QImage>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <memory>
#include "layerfx.h"
struct Effect;
struct EffectDef;
struct FrameLayers;
struct StyleOp {
    enum Kind {
        None = 0, FindEdges, Emboss, ColorEmboss, Replicate, Strobe, AlphaGlow, BrushStrokes, RoughenEdges,
        Texturize, BlockDissolve, GradientWipe, LinearWipe, RadialWipe, VenetianBlinds, EdgeFeather, ChannelBlur,
        Convolution, Median, NoiseHls, Hold, BevelEdges, BevelAlpha, Checkerboard, Circle, Ellipse, Grid,
        CellPattern, DifferenceMatte, NonRedKey, RemoveMatte, CompoundBlur, CameraView, NoiseAlpha, WriteOn,
        Arithmetic, Blend, Calculations, CompoundArithmetic, SetMatte, SolidComposite, EyedropperFill, ImageMatte, Grain,
        Sharpen, Unsharp, Mosaic, Noise, Vignette, DirectionalBlur, Mirror
    };
    int kind = None;
    float p[12] = {};
    QColor c1 = Qt::white, c2 = Qt::black;
    std::shared_ptr<FrameLayers> map;
    layerfx::Pass::Mask mask;
};
namespace stylize {
void appendCatalog(QVector<EffectDef> &defs);
bool handles(const QString &type);
QVector<StyleOp> make(const Effect &effect, double time, double frame, double fps, QSizeF layer, int *mapTrack);
std::shared_ptr<FrameLayers> imageMap(const QImage &image, QSizeF size);
void apply(QImage &image, const QVector<StyleOp> &ops);
bool strobeOn(double seconds, double duration, double period, double probability);
}

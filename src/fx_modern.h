#pragma once

#include "effects.h"
#include "layerfx.h"

#include <QStringList>
#include <QVariantMap>
#include <QVector>

// The modern video effects of Premiere 25.5 to 27.0 that work on the whole
// picture: Bokeh, Channel, Compound, Focus, Radial and Zoom Blur, Sharpen,
// Gradient Tint, Fill, Gradient, Magnify, the Lights & Glows (Echo Glow,
// Edge Glow, Glint, Lens Flare, Light Leaks, RGB Split, Volumetric Rays,
// Wonder Glow), the modern Stylize ones (Bevel Alpha, Long Shadow, Mosaic,
// Posterize, Strobe Light, Emboss, Bevel & Emboss) and Rounded Crop,
// Stroke, Motion Tile and 3D Rotate. Each is one layer pass of kind 100 and
// up, drawn by shaders/modernfx.frag on the GPU and by run() here on the
// CPU from the same source (shaders/modernfx.glsl).
namespace modernfx {

QVector<EffectDef> effectDefs();
bool handles(const QString &type);
// Appends the effect's pass, if it does anything at these settings.
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
// The video track (counted from the bottom, 1 up) the effect reads, or 0.
int inputTrack(const Effect &effect, double time);
QStringList pointKeys(const QString &type);
// Surprise Me: a random new look for the effect, as {key: value} (numbers,
// and colors as "#rrggbb"); the same seed gives the same look.
QVariantMap surprise(const QString &type, quint32 seed);
// Whether a pass kind is one of these (modernfx.frag draws it).
inline bool isModernKind(int kind) { return kind >= 100; }

// The bytes a picture's floats came from: where its first row is, how far
// apart the rows are, and which byte of a texel each channel is.
struct Bytes {
    const uchar *bits = nullptr;
    qsizetype stride = 0;
    int r = 0, g = 1, b = 2, a = 3;
};
// One pass over premultiplied RGBA floats (w * h * 4) on the CPU: `out`
// gets the effect of `in`, with `overlay` (the same size, or null) as the
// second picture. Rows run in parallel. `bytes`, when `in` came from 8 bits,
// is quicker to look up. `plain` runs the shader's own lines for every
// pixel, which the faster ways of some kinds are tested against.
void run(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay, float *out, bool plain = false, const Bytes &bytes = {});
// The same from 8 bits straight to 8 bits (`out`, laid out as `bytes` says
// with rows `outStride` apart), without a float picture on either side, for
// the kinds that can; false for the rest.
bool runBytes(const layerfx::Pass &pass, const Bytes &bytes, int w, int h, const float *overlay, uchar *out, qsizetype outStride);

}

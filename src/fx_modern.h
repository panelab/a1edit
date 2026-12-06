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

// One pass over premultiplied RGBA floats (w * h * 4) on the CPU: `out`
// gets the effect of `in`, with `overlay` (the same size, or null) as the
// second picture. Rows run in parallel.
void run(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay, float *out);

}

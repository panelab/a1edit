#pragma once

#include <QColor>
#include <QImage>
#include <QPair>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <array>

struct TimelineState;
struct Clip;
struct FrameLayers;

// Premiere's video transitions beyond the plain dissolves. Most of them
// need both pictures at once (a cube needs both faces, a page turn shows the
// outgoing picture on the back of the page), so the clips either side of
// the cut are drawn into two pictures the size of the frame and mixed here
// pixel by pixel: on the GPU by shaders/transition.frag, on the CPU by
// render() below, from the same packed numbers.
namespace transitions {

struct Info {
    QString type;
    const char *name;
    const char *category; // under "Video Transitions/" or "Audio Transitions/"
    int kind;             // 0 for the per-clip ones (dissolves, dips, Morph Cut, Cross Zoom, audio)
    bool video = true;
    bool listed = true;   // false: kept for old projects, not in the Effects panel
};
const QVector<Info> &all();
const Info *find(const QString &type);

// Drawn from both pictures by this file, rather than by fading one clip.
bool twoSided(const QString &type);
// Which GPU shader draws a kind (GpuRenderer): 0 transition.frag (below
// 60), 1 transition_mt1.frag (60 to 99), 2 transition_mt2.frag (100 up).
inline int shaderFamily(int kind) { return kind >= 100 ? 2 : kind >= 60 ? 1 : 0; }

// The settings Effect Controls shows for a transition: {key, label, kind
// (number, choice, bool, color or file), defaultValue, min, max, step,
// suffix, choices}.
QVariantList settingsFor(const QString &type);
QVariant settingValue(const QString &type, const QVariantMap &settings, const QString &key);

// Everything one frame of a transition needs, lengths in sequence pixels.
struct Params {
    int kind = 0;
    double progress = 0;
    bool reverse = false;
    double antiAlias = 1;       // edge softness in output pixels
    double border = 0;
    QColor borderColor = Qt::black;
    int direction = 0;
    QPointF center{0.5, 0.5};   // fractions of the frame
    double a = 0, b = 0, c = 0; // per kind: bands, slices, softness, amounts
    double d = 0, e = 0, f = 0; // more of them, for the modern transitions
    int easing = 3;             // modern: Linear, Ease In, Ease Out, Ease In and Out
    double angle = 0;           // modern: a direction in degrees (0 points right, 90 down)
    double seed = 0;            // modern: the random look (Surprise Me picks a new one)
    QColor fill = QColor(128, 128, 128);
    QImage gradient;            // Gradient Wipe's picture, grayscale; null for the built-in ramp
};
Params paramsFor(const QString &type, const QVariantMap &settings, double progress);

// The type that draws it: a Cross Dissolve with a Focus Amount is mixed
// pixel by pixel from both pictures (spreading from its Focus Position)
// rather than by fading the incoming clip.
QString drawnType(const QString &type, const QVariantMap &settings);

// Effect Controls' Ease In and Ease Out (the Visual Curve Editor) and its
// Start and End: how far along the transition is at `t` of its duration.
// The classic video transitions ease; the modern ones have their own
// Easing, and audio fades their own curves.
double shapedProgress(const QString &type, const QVariantMap &settings, double t);
bool eases(const QString &type);
// Ease In's and Ease Out's value when not set, in percent: Premiere's 34
// for Cross Dissolve, none for the rest.
double easeDefault(const QString &type);
// The curve itself: t through a Bezier whose handles reach `in` and `out`
// percent of the way across, flat at both ends.
double easeCurve(double in, double out, double t);
// An audio transition's gain on one side at progress t (0..1): the incoming
// clip rises, the outgoing one falls along the mirrored curve.
double audioFadeGain(const QString &type, double t, bool incoming);

// Effect Controls' A and B previews: `type` at `progress` from `from` to
// `to` (same size), including the per-clip dissolves, dips and zooms.
QImage preview(const QString &type, const QVariantMap &settings, double progress, const QImage &from, const QImage &to);
// The stand-in pictures when the clips' own aren't shown: a letter on a
// colored ground, as Premiere's A and B.
QImage letterPicture(const QString &letter, const QColor &ground, QSize size);

// The numbers both renderers read, as the shader's vec4s after mvp and
// model: lengths turned into output pixels for a frame of `output` pixels
// showing a sequence of `sequence` pixels. Slot 7 (floats 28-31) is the
// renderer's own (where the frame sits); slot 8 holds the modern
// transitions' easing, angle and seed.
using Packed = std::array<float, 36>;

// The modern transitions (Premiere 25.5 to 27.0), kinds 60 and up, drawn
// by shaders/transition_modern.glsl on both renderers.
bool isModern(const QString &type);
// Surprise Me: settings for a new random look of `type`, every number and
// choice picked within its range from `seed` (the same seed, the same look).
QVariantMap surprise(const QString &type, quint32 seed);
Packed pack(const Params &params, QSizeF sequence, QSizeF output);

// The software path: `from` and `to` are the outgoing and incoming
// pictures (premultiplied, the output's size); the result is premultiplied.
QImage render(const QImage &from, const QImage &to, const Params &params, QSizeF sequence);

// Run after one track's clips are built into `out`: `starts` holds each
// clip's index in the state and its first layer. Clips in a two-sided
// transition at `frame` have their layers folded into transition layers.
void pairLayers(const TimelineState &state, double frame, const QVector<QPair<int, int>> &starts, FrameLayers *out);

}

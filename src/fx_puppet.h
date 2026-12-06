#pragma once

#include "layerfx.h"

#include <QLineF>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <memory>
#include <vector>

struct Effect;
struct Layer;

// Puppet (Video Effects > Distort): pins on the picture bend it as if it
// were a sheet of rubber. A triangle mesh covers the layer's opaque area
// (a coarse grid of cells that hold some alpha, grown by Expansion), each
// pin is bound to the triangle it was placed in, and moving the pins
// deforms the mesh As-Rigid-As-Possible (Sorkine and Alexa's local and
// global steps: each vertex's best rotation, then one linear solve). The
// solve's matrix depends only on the mesh and where the pins were placed,
// so it is factored once per (mesh, pin set) and cached; each frame only
// substitutes back with the pins' animated positions. Both renderers then
// draw the layer through the deformed mesh: the GPU as textured triangles
// (shaders/puppet.vert with layerfx.frag), the CPU with rasterize() here,
// pixel for pixel the same.
namespace puppet {

constexpr int kMaxPins = 32;

// The deformed mesh a pass draws: per vertex x, y (where it is now) and
// u, v (where it was), all in layer uv (0..1, y down); triangles as three
// vertex numbers each, drawn in order (a later one covers an earlier one
// where the sheet folds over itself, on both renderers).
struct Warp {
    std::vector<float> vertices;
    std::vector<quint32> indices;
};

bool handles(const QString &type);
QString pinKey(int slot, const char *suffix); // "pin3X", "pin3RestY", "pin3On"
// True for the parameters of a pin slot not in use, which the panels and
// the monitor's clip reads leave out (32 slots of 5 would otherwise cross
// to QML on every edit).
bool unusedPinParam(const Effect &effect, const QString &key);
// Appends the effect's pass when a pin has moved from where it was put.
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
// Draws `src` through the pass's mesh into `dst` (both premultiplied RGBA
// floats, w x h, dst cleared first): the CPU twin of the GPU draw.
void rasterize(const float *src, float *dst, int w, int h, const Warp &warp);

// The mesh as the Program Monitor's Show Mesh draws it: its edges at
// `time`, in the clip's frame pixels. The mesh comes from the picture's
// alpha as last drawn; before the clip has been drawn, from an opaque
// `frame`.
QVector<QLineF> wireframe(int clipId, int index, const Effect &effect, double time, QSizeF frame);

// For tests and the benchmark: the deformation alone, on a mesh built over
// a picture's alpha (`alpha` w x h bytes, or null for an opaque frame).
struct Stats {
    int vertices = 0, triangles = 0;
    bool factored = false; // this call built and factored the mesh
};
std::shared_ptr<const Warp> deform(const Effect &effect, double time, QSizeF frame, const uchar *alpha, int w, int h,
                                   qint64 contentKey, Stats *stats = nullptr);
// Drops every cached mesh (tests).
void clearCache();

}

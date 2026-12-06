#pragma once

#include "layerfx.h"
#include "parallel.h"

#include <QLineF>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <algorithm>
#include <cmath>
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
// The CPU twin of the GPU draw: calls draw(x, y, u, v) for each pixel of a
// w x h picture whose center lies inside a triangle of the mesh, with the
// triangle's interpolated rest uv there (the caller samples the picture
// at it and stores the result). Rows run across the cores; within a row a
// later triangle draws after an earlier one. Pixels no triangle covers are
// not visited (the caller clears them).
// `Vectors` false keeps to one pixel at a time (the reference the vector
// path must match, for tests).
template <bool Vectors = true, typename Draw>
void rasterize(int w, int h, const Warp &warp, Draw &&draw);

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

// Edges are owned by the top-left rule, so a pixel on a shared edge is
// drawn once, as on the GPU. Each row tests only the pixels near where the
// triangle crosses it (its span, widened by a pixel so rounding can't lose
// one); the exact test below then decides each of them as before.
// Where GCC and Clang have vectors, four pixels of a row are tested at
// once: each lane does what the one-pixel code does, operation for
// operation and in the same expressions (so a compiler fuses a multiply
// and add in both or neither), and the result is the same to the bit.
#if defined(__GNUC__) || defined(__clang__)
#define PUPPET_VECTORS 1
#endif

template <bool Vectors, typename Draw>
void rasterize(int w, int h, const Warp &warp, Draw &&draw)
{
    const size_t triangles = warp.indices.size() / 3;
    if (!triangles || w <= 0 || h <= 0)
        return;
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (size_t t = 0; t < triangles; ++t) {
            const quint32 *tri = &warp.indices[t * 3];
            const float *p0 = &warp.vertices[size_t(tri[0]) * 4];
            const float *p1 = &warp.vertices[size_t(tri[1]) * 4];
            const float *p2 = &warp.vertices[size_t(tri[2]) * 4];
            double x0 = double(p0[0]) * w, y0 = double(p0[1]) * h;
            double x1 = double(p1[0]) * w, y1 = double(p1[1]) * h;
            double x2 = double(p2[0]) * w, y2 = double(p2[1]) * h;
            const float *uv0 = p0 + 2, *uv1 = p1 + 2, *uv2 = p2 + 2;
            double area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
            if (area == 0)
                continue;
            if (area < 0) {
                // A fold: drawn all the same (the GPU culls nothing).
                std::swap(x1, x2);
                std::swap(y1, y2);
                std::swap(uv1, uv2);
                area = -area;
            }
            const int top = std::max(first, int(std::ceil(std::min({y0, y1, y2}) - 0.5)));
            const int bottom = std::min(last - 1, int(std::floor(std::max({y0, y1, y2}) - 0.5)));
            if (top > bottom)
                continue;
            const int left = std::max(0, int(std::ceil(std::min({x0, x1, x2}) - 0.5)));
            const int right = std::min(w - 1, int(std::floor(std::max({x0, x1, x2}) - 0.5)));
            if (left > right)
                continue;
            // Edge k is opposite vertex k. In y-down pixels with this
            // winding, an edge going up or a flat edge going right is
            // top-left: it owns the pixels on it.
            auto owns = [](double ax, double ay, double bx, double by) {
                const double dx = bx - ax, dy = by - ay;
                return dy < 0 || (dy == 0 && dx > 0);
            };
            const bool own0 = owns(x1, y1, x2, y2), own1 = owns(x2, y2, x0, y0), own2 = owns(x0, y0, x1, y1);
            // Edge a->b keeps (bx - ax) * (cy - ay) - (by - ay) * (cx - ax) >= 0,
            // a bound on cx on one side when the edge isn't flat.
            auto clip = [](double ax, double ay, double bx, double by, double cy, double &lo, double &hi) {
                const double dy = by - ay;
                if (dy == 0)
                    return;
                const double at = ax + (bx - ax) * (cy - ay) / dy;
                if (dy > 0)
                    hi = std::min(hi, at);
                else
                    lo = std::max(lo, at);
            };
            for (int py = top; py <= bottom; ++py) {
                const double cy = py + 0.5;
                double lo = left, hi = right + 1.0;
                clip(x1, y1, x2, y2, cy, lo, hi);
                clip(x2, y2, x0, y0, cy, lo, hi);
                clip(x0, y0, x1, y1, cy, lo, hi);
                // Clamped before turning to int: a nearly flat edge puts
                // its bound far outside the picture.
                const int from = int(std::clamp(std::floor(lo - 0.5) - 1, double(left), double(right) + 1));
                const int to = int(std::clamp(std::ceil(hi - 0.5) + 1, double(left) - 1, double(right)));
                int px = from;
#ifdef PUPPET_VECTORS
                if constexpr (Vectors) {
                    typedef double D4 __attribute__((vector_size(32)));
                    typedef float F4 __attribute__((vector_size(16)));
                    // Every operand a vector, so each expression has the
                    // one-pixel code's shape.
                    const D4 X0 = D4{} + x0, Y0 = D4{} + y0, X1 = D4{} + x1, Y1 = D4{} + y1, X2 = D4{} + x2, Y2 = D4{} + y2;
                    const D4 CY = D4{} + cy, AREA = D4{} + area;
                    for (; px + 3 <= to; px += 4) {
                        const D4 cx = D4{double(px), double(px + 1), double(px + 2), double(px + 3)} + 0.5;
                        const D4 e0 = (X2 - X1) * (CY - Y1) - (Y2 - Y1) * (cx - X1);
                        const D4 e1 = (X0 - X2) * (CY - Y2) - (Y0 - Y2) * (cx - X2);
                        const D4 e2 = (X1 - X0) * (CY - Y0) - (Y1 - Y0) * (cx - X0);
                        const F4 l0 = __builtin_convertvector(e0 / AREA, F4), l1 = __builtin_convertvector(e1 / AREA, F4);
                        const F4 l2 = 1.0f - l0 - l1;
                        const F4 u = uv0[0] * l0 + uv1[0] * l1 + uv2[0] * l2, v = uv0[1] * l0 + uv1[1] * l1 + uv2[1] * l2;
                        for (int i = 0; i < 4; ++i) {
                            if (e0[i] < 0 || e1[i] < 0 || e2[i] < 0)
                                continue;
                            if ((e0[i] == 0 && !own0) || (e1[i] == 0 && !own1) || (e2[i] == 0 && !own2))
                                continue;
                            draw(px + i, py, u[i], v[i]);
                        }
                    }
                }
#endif
                for (; px <= to; ++px) {
                    const double cx = px + 0.5;
                    const double e0 = (x2 - x1) * (cy - y1) - (y2 - y1) * (cx - x1);
                    const double e1 = (x0 - x2) * (cy - y2) - (y0 - y2) * (cx - x2);
                    const double e2 = (x1 - x0) * (cy - y0) - (y1 - y0) * (cx - x0);
                    if (e0 < 0 || e1 < 0 || e2 < 0)
                        continue;
                    if ((e0 == 0 && !own0) || (e1 == 0 && !own1) || (e2 == 0 && !own2))
                        continue;
                    const float l0 = float(e0 / area), l1 = float(e1 / area), l2 = 1.0f - l0 - l1;
                    draw(px, py, uv0[0] * l0 + uv1[0] * l1 + uv2[0] * l2, uv0[1] * l0 + uv1[1] * l1 + uv2[1] * l2);
                }
            }
        }
    });
}

}

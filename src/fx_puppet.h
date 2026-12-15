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
namespace puppet {
constexpr int kMaxPins = 32;
struct Warp {
    std::vector<float> vertices;
    std::vector<quint32> indices;
};
bool handles(const QString &type);
QString pinKey(int slot, const char *suffix);
bool unusedPinParam(const Effect &effect, const QString &key);
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
template <bool Vectors = true, typename Draw>
void rasterize(int w, int h, const Warp &warp, Draw &&draw);
QVector<QLineF> wireframe(int clipId, int index, const Effect &effect, double time, QSizeF frame);
struct Stats {
    int vertices = 0, triangles = 0;
    bool factored = false;
};
std::shared_ptr<const Warp> deform(const Effect &effect, double time, QSizeF frame, const uchar *alpha, int w, int h, qint64 contentKey, Stats *stats = nullptr);
void clearCache();
#if defined(__GNUC__) || defined(__clang__)
#define PUPPET_VECTORS 1
#endif
template <bool Vectors, typename Draw>
void rasterize(int w, int h, const Warp &warp, Draw &&draw) {
    const size_t triangles = warp.indices.size() / 3;
    if (!triangles || w <= 0 || h <= 0) return;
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
            if (area == 0) continue;
            if (area < 0) {
                std::swap(x1, x2);
                std::swap(y1, y2);
                std::swap(uv1, uv2);
                area = -area;
            }
            const int top = std::max(first, int(std::ceil(std::min({y0, y1, y2}) - 0.5)));
            const int bottom = std::min(last - 1, int(std::floor(std::max({y0, y1, y2}) - 0.5)));
            if (top > bottom) continue;
            const int left = std::max(0, int(std::ceil(std::min({x0, x1, x2}) - 0.5)));
            const int right = std::min(w - 1, int(std::floor(std::max({x0, x1, x2}) - 0.5)));
            if (left > right) continue;
            auto owns = [](double ax, double ay, double bx, double by) {
                const double dx = bx - ax, dy = by - ay;
                return dy < 0 || (dy == 0 && dx > 0);
            };
            const bool own0 = owns(x1, y1, x2, y2), own1 = owns(x2, y2, x0, y0), own2 = owns(x0, y0, x1, y1);
            auto clip = [](double ax, double ay, double bx, double by, double cy, double &lo, double &hi) {
                const double dy = by - ay;
                if (dy == 0) return;
                const double at = ax + (bx - ax) * (cy - ay) / dy;
                if (dy > 0)
                    hi = std::min(hi, at);
                else lo = std::max(lo, at);
            };
            for (int py = top; py <= bottom; ++py) {
                const double cy = py + 0.5;
                double lo = left, hi = right + 1.0;
                clip(x1, y1, x2, y2, cy, lo, hi); clip(x2, y2, x0, y0, cy, lo, hi); clip(x0, y0, x1, y1, cy, lo, hi);
                const int from = int(std::clamp(std::floor(lo - 0.5) - 1, double(left), double(right) + 1));
                const int to = int(std::clamp(std::ceil(hi - 0.5) + 1, double(left) - 1, double(right)));
                int px = from;
#ifdef PUPPET_VECTORS
                if constexpr (Vectors) {
                    typedef double D4 __attribute__((vector_size(32)));
                    typedef float F4 __attribute__((vector_size(16)));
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
                            if (e0[i] < 0 || e1[i] < 0 || e2[i] < 0) continue;
                            if ((e0[i] == 0 && !own0) || (e1[i] == 0 && !own1) || (e2[i] == 0 && !own2)) continue;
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
                    if (e0 < 0 || e1 < 0 || e2 < 0) continue;
                    if ((e0 == 0 && !own0) || (e1 == 0 && !own1) || (e2 == 0 && !own2)) continue;
                    const float l0 = float(e0 / area), l1 = float(e1 / area), l2 = 1.0f - l0 - l1;
                    draw(px, py, uv0[0] * l0 + uv1[0] * l1 + uv2[0] * l2, uv0[1] * l0 + uv1[1] * l1 + uv2[1] * l2);
                }
            }
        }
    });
}
}

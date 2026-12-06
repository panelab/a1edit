#include "fx_puppet.h"

#include "compositor.h"
#include "effects.h"
#include "parallel.h"
#include "timelinestate.h"

#include <QHash>
#include <QSet>
#include <QSysInfo>
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>

namespace puppet {

namespace {
// The slots' keys made once: the renderer reads them every frame.
struct PinKeys {
    QString on, restX, restY, x, y;
};
const PinKeys &keysOf(int slot)
{
    static const std::vector<PinKeys> table = [] {
        std::vector<PinKeys> t(kMaxPins + 1);
        for (int k = 1; k <= kMaxPins; ++k)
            t[k] = {pinKey(k, "On"), pinKey(k, "RestX"), pinKey(k, "RestY"), pinKey(k, "X"), pinKey(k, "Y")};
        return t;
    }();
    return table[size_t(slot)];
}

// How many local and global rounds each frame runs after the first solve.
// The first solve keeps every vertex's rotation as it was (a plain
// Laplacian edit); each round then turns each vertex's neighbourhood to
// best fit, so a bent arm keeps its width. Ten rounds settle a quarter turn
// on a 600 vertex mesh in well under a millisecond.
constexpr int kRounds = 10;
// How hard a pin holds its triangle, against the edges' unit springs: much
// stiffer, so pins land within a hundredth of a pixel of where they are put.
constexpr double kPinWeight = 1e4;
// A faint pull back to where each vertex was, so a piece of the picture
// with no pin of its own (an island in the alpha) stays put and the matrix
// stays positive definite.
constexpr double kRestWeight = 1e-7;
// Alpha above this counts as picture when the mesh is fitted.
constexpr int kAlphaThreshold = 8;

// The grid the mesh is cut from: which cells hold picture, in the clip's
// frame (sequence pixels before Motion's scale) so the same clip gives the
// same mesh at any preview resolution.
struct Grid {
    int cols = 0, rows = 0;
    double W = 0, H = 0;
    std::vector<uint8_t> cells; // cols x rows, row by row
    quint64 key = 0;            // the cells' content, for the rig cache
};

struct Pin {
    int slot = 0;
    double restX = 0, restY = 0; // where it was put, frame pixels
    double x = 0, y = 0;         // where it is at this time
};

// A mesh with its pins bound and its matrix factored: everything a frame
// needs but the pins' positions. Shared, never changed once built.
struct Rig {
    double W = 0, H = 0;
    int n = 0;
    std::vector<double> restX, restY;
    std::vector<quint32> triangles;
    std::vector<int> edgeA, edgeB; // each undirected edge once
    // Each pin: the three vertices of its triangle and its barycentric
    // weights there.
    struct Bind {
        int slot = 0;
        int v[3] = {0, 0, 0};
        double w[3] = {0, 0, 0};
    };
    std::vector<Bind> binds;
    // The banded Cholesky factor of the solve's matrix: row i keeps columns
    // i - band to i, at L[i * (band + 1) + (j - i + band)].
    int band = 0;
    std::vector<double> L;
    // The same factor transposed (row i keeps L(i..i + band, i)), so the
    // back substitution walks memory forward too.
    std::vector<double> U;
    quint64 key = 0;
};

// ---- A small banded Cholesky ---------------------------------------------------------
//
// The mesh numbers its vertices row by row across the grid, so a vertex
// only meets vertices at most one grid row (cols + 2 numbers) away: the
// matrix is banded, and factoring it costs n x band^2, solving n x band.

bool factor(Rig &rig, const std::vector<double> &A)
{
    const int n = rig.n, b = rig.band, w = b + 1;
    rig.L.assign(size_t(n) * w, 0.0);
    for (int i = 0; i < n; ++i) {
        const int first = std::max(0, i - b);
        for (int j = first; j <= i; ++j) {
            double sum = A[size_t(i) * w + (j - i + b)];
            const int k0 = std::max(first, j - b);
            const double *li = &rig.L[size_t(i) * w + (k0 - i + b)];
            const double *lj = &rig.L[size_t(j) * w + (k0 - j + b)];
            for (int k = k0; k < j; ++k)
                sum -= *li++ * *lj++;
            if (i == j) {
                if (!(sum > 0))
                    return false;
                rig.L[size_t(i) * w + b] = std::sqrt(sum);
            } else {
                rig.L[size_t(i) * w + (j - i + b)] = sum / rig.L[size_t(j) * w + b];
            }
        }
    }
    rig.U.assign(size_t(n) * w, 0.0);
    for (int i = 0; i < n; ++i)
        for (int j = std::max(0, i - b); j <= i; ++j)
            rig.U[size_t(j) * w + (i - j)] = rig.L[size_t(i) * w + (j - i + b)];
    return true;
}

// Solves L L^T x = bx and L L^T y = by in place: both coordinates in one
// walk over the factor.
void solve(const Rig &rig, double *x, double *y)
{
    const int n = rig.n, b = rig.band, w = b + 1;
    const double *L = rig.L.data(), *U = rig.U.data();
    for (int i = 0; i < n; ++i) {
        double sx = x[i], sy = y[i];
        const int k0 = std::max(0, i - b);
        const double *li = L + size_t(i) * w + (k0 - i + b);
        for (int k = k0; k < i; ++k, ++li) {
            sx -= *li * x[k];
            sy -= *li * y[k];
        }
        const double d = L[size_t(i) * w + b];
        x[i] = sx / d;
        y[i] = sy / d;
    }
    for (int i = n - 1; i >= 0; --i) {
        double sx = x[i], sy = y[i];
        const int k1 = std::min(n - 1, i + b);
        const double *ui = U + size_t(i) * w + 1;
        for (int k = i + 1; k <= k1; ++k, ++ui) {
            sx -= *ui * x[k];
            sy -= *ui * y[k];
        }
        const double d = U[size_t(i) * w];
        x[i] = sx / d;
        y[i] = sy / d;
    }
}

// ---- The grid over the picture's alpha ------------------------------------------------

quint64 mix64(quint64 h, quint64 v)
{
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

quint64 bitsOf(double v) { quint64 u; std::memcpy(&u, &v, sizeof u); return u; }

// Where the picture's alpha is: a pixel row pointer and how to step.
struct Alpha {
    const uchar *base = nullptr;
    qsizetype stride = 0;
    int bpp = 4, offset = 3, w = 0, h = 0;
};

// Marks the cells (cols x rows over the frame) whose area, grown by
// `grow` frame pixels, holds alpha above the threshold. A cell stops
// looking at its first opaque pixel, so opaque pictures cost a pixel a cell.
std::vector<uint8_t> occupied(const Alpha &a, int cols, int rows, double grow)
{
    std::vector<uint8_t> cells(size_t(cols) * rows, 1);
    if (!a.base)
        return cells;
    const double sx = double(a.w) / cols, sy = double(a.h) / rows;
    const double gx = grow * a.w, gy = grow * a.h; // grow is a fraction of the frame here
    parallelFor(rows, qint64(a.w) * a.h, [&](int first, int last) {
        for (int r = first; r < last; ++r)
            for (int c = 0; c < cols; ++c) {
                const int x0 = std::clamp(int(std::floor(c * sx - gx)), 0, a.w), x1 = std::clamp(int(std::ceil((c + 1) * sx + gx)), 0, a.w);
                const int y0 = std::clamp(int(std::floor(r * sy - gy)), 0, a.h), y1 = std::clamp(int(std::ceil((r + 1) * sy + gy)), 0, a.h);
                bool any = false;
                for (int y = y0; y < y1 && !any; ++y) {
                    const uchar *p = a.base + y * a.stride + x0 * a.bpp + a.offset;
                    for (int x = x0; x < x1; ++x, p += a.bpp)
                        if (*p > kAlphaThreshold) {
                            any = true;
                            break;
                        }
                }
                cells[size_t(r) * cols + c] = any ? 1 : 0;
            }
    });
    return cells;
}

struct GridKey {
    qint64 content;
    int triangles;
    quint64 expansion, W, H;
    bool operator==(const GridKey &) const = default;
};

QMutex &cacheLock()
{
    static QMutex lock;
    return lock;
}
// A few of the latest grids, rigs and solved warps, newest first. They are
// small (a rig is a few hundred kilobytes at the most triangles) and a
// session rarely bends more than a couple of layers at once.
std::list<std::pair<GridKey, std::shared_ptr<const Grid>>> &grids()
{
    static std::list<std::pair<GridKey, std::shared_ptr<const Grid>>> list;
    return list;
}
std::list<std::shared_ptr<const Rig>> &rigs()
{
    static std::list<std::shared_ptr<const Rig>> list;
    return list;
}
struct Solved {
    quint64 rig = 0, pins = 0;
    std::shared_ptr<const Warp> warp;
};
std::list<Solved> &solved()
{
    static std::list<Solved> list;
    return list;
}
// The grid each bent clip was last drawn with, for the monitor's Show Mesh.
QHash<quint64, std::shared_ptr<const Grid>> &shown()
{
    static QHash<quint64, std::shared_ptr<const Grid>> table;
    return table;
}
constexpr size_t kGrids = 8, kRigs = 8, kSolved = 8;

std::shared_ptr<const Grid> gridFor(const Alpha &alpha, qint64 content, QSizeF frame, int triangles, double expansion)
{
    const GridKey key{content, triangles, bitsOf(expansion), bitsOf(frame.width()), bitsOf(frame.height())};
    {
        QMutexLocker lock(&cacheLock());
        auto &list = grids();
        for (auto it = list.begin(); it != list.end(); ++it)
            if (it->first == key) {
                list.splice(list.begin(), list, it);
                return list.front().second;
            }
    }
    auto grid = std::make_shared<Grid>();
    grid->W = std::max(1.0, frame.width());
    grid->H = std::max(1.0, frame.height());
    // Two triangles a cell: square cells sized so the frame holds about
    // `triangles` of them, then (when the alpha covers only part of it)
    // smaller, so the picture itself gets about that many.
    auto cut = [&](double side) {
        grid->cols = std::clamp(int(std::lround(grid->W / side)), 1, 200);
        grid->rows = std::clamp(int(std::lround(grid->H / side)), 1, 200);
        grid->cells = occupied(alpha, grid->cols, grid->rows, expansion / grid->W);
    };
    double side = std::sqrt(grid->W * grid->H * 2 / std::max(2, triangles));
    cut(side);
    const double used = double(std::count(grid->cells.begin(), grid->cells.end(), 1)) / grid->cells.size();
    if (used > 0 && used < 0.8) {
        side *= std::sqrt(used);
        cut(side);
    }
    quint64 h = mix64(grid->cols, grid->rows);
    h = mix64(h, bitsOf(grid->W));
    h = mix64(h, bitsOf(grid->H));
    for (size_t i = 0; i < grid->cells.size(); i += 64) {
        quint64 word = 0;
        for (size_t j = i; j < std::min(grid->cells.size(), i + 64); ++j)
            word = (word << 1) | grid->cells[j];
        h = mix64(h, word);
    }
    grid->key = h;
    QMutexLocker lock(&cacheLock());
    auto &list = grids();
    list.emplace_front(key, grid);
    if (list.size() > kGrids)
        list.pop_back();
    return grid;
}

// ---- The rig: mesh, pins bound, matrix factored ---------------------------------------

std::shared_ptr<const Rig> buildRig(const Grid &grid, const std::vector<Pin> &pins, quint64 key)
{
    auto rig = std::make_shared<Rig>();
    rig->W = grid.W;
    rig->H = grid.H;
    rig->key = key;
    const int cols = grid.cols, rows = grid.rows;
    const double cw = grid.W / cols, ch = grid.H / rows;
    // Vertices at the used cells' corners, numbered row by row.
    std::vector<int> number(size_t(cols + 1) * (rows + 1), -1);
    auto used = [&](int c, int r) { return c >= 0 && r >= 0 && c < cols && r < rows && grid.cells[size_t(r) * cols + c]; };
    for (int r = 0; r <= rows; ++r)
        for (int c = 0; c <= cols; ++c)
            if (used(c - 1, r - 1) || used(c, r - 1) || used(c - 1, r) || used(c, r)) {
                number[size_t(r) * (cols + 1) + c] = rig->n++;
                rig->restX.push_back(c * cw);
                rig->restY.push_back(r * ch);
            }
    if (rig->n == 0)
        return nullptr;
    auto vertex = [&](int c, int r) { return number[size_t(r) * (cols + 1) + c]; };
    // Two triangles a cell, the diagonal alternating like a checkerboard so
    // the mesh bends the same way left and right.
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            if (!used(c, r))
                continue;
            const quint32 a = vertex(c, r), b = vertex(c + 1, r), d = vertex(c, r + 1), e = vertex(c + 1, r + 1);
            if ((c + r) % 2 == 0)
                rig->triangles.insert(rig->triangles.end(), {a, b, e, a, e, d});
            else
                rig->triangles.insert(rig->triangles.end(), {a, b, d, b, e, d});
        }
    // Each edge once: the cell's four sides and its diagonal.
    {
        QSet<quint64> seen;
        for (size_t t = 0; t < rig->triangles.size(); t += 3)
            for (int k = 0; k < 3; ++k) {
                int i = int(rig->triangles[t + k]), j = int(rig->triangles[t + (k + 1) % 3]);
                if (i > j)
                    std::swap(i, j);
                const quint64 id = (quint64(i) << 32) | quint64(j);
                if (seen.contains(id))
                    continue;
                seen.insert(id);
                rig->edgeA.push_back(i);
                rig->edgeB.push_back(j);
                rig->band = std::max(rig->band, j - i);
            }
    }
    // Pins bound to the triangle they were put in, or the nearest one when
    // put just off the picture.
    for (const Pin &pin : pins) {
        int bestT = -1;
        double bestD = 1e300, bw[3] = {0, 0, 0};
        const int pc = std::clamp(int(pin.restX / cw), 0, cols - 1), pr = std::clamp(int(pin.restY / ch), 0, rows - 1);
        // The cell under the pin first; only when it is empty, every cell.
        for (int pass = 0; pass < 2 && bestT < 0; ++pass)
            for (size_t t = 0; t < rig->triangles.size(); t += 3) {
                const quint32 *tri = &rig->triangles[t];
                const double ax = rig->restX[tri[0]], ay = rig->restY[tri[0]];
                const double bx = rig->restX[tri[1]], by = rig->restY[tri[1]];
                const double cx = rig->restX[tri[2]], cy = rig->restY[tri[2]];
                if (pass == 0) {
                    const double mx = (ax + bx + cx) / 3, my = (ay + by + cy) / 3;
                    if (int(mx / cw) != pc || int(my / ch) != pr)
                        continue;
                }
                const double det = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
                double l0 = ((by - cy) * (pin.restX - cx) + (cx - bx) * (pin.restY - cy)) / det;
                double l1 = ((cy - ay) * (pin.restX - cx) + (ax - cx) * (pin.restY - cy)) / det;
                double l2 = 1 - l0 - l1;
                const double outside = std::max({-l0, -l1, -l2, 0.0});
                if (outside < bestD) {
                    if (outside > 0) {
                        // Off this triangle: hold at its nearest corner mix.
                        l0 = std::max(l0, 0.0);
                        l1 = std::max(l1, 0.0);
                        l2 = std::max(l2, 0.0);
                        const double s = l0 + l1 + l2;
                        l0 /= s, l1 /= s, l2 /= s;
                    }
                    bestD = outside;
                    bestT = int(t);
                    bw[0] = l0, bw[1] = l1, bw[2] = l2;
                }
                if (outside == 0 && pass == 0)
                    break;
            }
        if (bestT < 0)
            continue;
        Rig::Bind bind;
        bind.slot = pin.slot;
        for (int k = 0; k < 3; ++k) {
            bind.v[k] = int(rig->triangles[size_t(bestT) + k]);
            bind.w[k] = bw[k];
        }
        rig->binds.push_back(bind);
    }
    // The matrix: unit springs on the edges, the pins' weights on their
    // triangles, and the faint pull to rest on the diagonal.
    const int b = rig->band, w = b + 1;
    std::vector<double> A(size_t(rig->n) * w, 0.0);
    auto add = [&](int i, int j, double v) {
        if (j > i)
            std::swap(i, j);
        A[size_t(i) * w + (j - i + b)] += v;
    };
    for (int i = 0; i < rig->n; ++i)
        add(i, i, kRestWeight);
    for (size_t e = 0; e < rig->edgeA.size(); ++e) {
        add(rig->edgeA[e], rig->edgeA[e], 1);
        add(rig->edgeB[e], rig->edgeB[e], 1);
        add(rig->edgeA[e], rig->edgeB[e], -1);
    }
    for (const Rig::Bind &bind : rig->binds)
        for (int p = 0; p < 3; ++p)
            for (int q = 0; q <= p; ++q) {
                add(bind.v[p], bind.v[q], kPinWeight * bind.w[p] * bind.w[q]);
            }
    if (!factor(*rig, A))
        return nullptr;
    return rig;
}

std::shared_ptr<const Rig> rigFor(const std::shared_ptr<const Grid> &grid, const std::vector<Pin> &pins, bool *built)
{
    quint64 key = grid->key;
    for (const Pin &pin : pins) {
        key = mix64(key, quint64(pin.slot));
        key = mix64(key, bitsOf(pin.restX));
        key = mix64(key, bitsOf(pin.restY));
    }
    {
        QMutexLocker lock(&cacheLock());
        auto &list = rigs();
        for (auto it = list.begin(); it != list.end(); ++it)
            if ((*it)->key == key) {
                list.splice(list.begin(), list, it);
                return list.front();
            }
    }
    // Built outside the lock: another thread may build the same rig at the
    // same moment, which only wastes the work once.
    std::shared_ptr<const Rig> rig = buildRig(*grid, pins, key);
    if (built)
        *built = true;
    if (!rig)
        return nullptr;
    QMutexLocker lock(&cacheLock());
    auto &list = rigs();
    list.push_front(rig);
    if (list.size() > kRigs)
        list.pop_back();
    return rig;
}

// The pins' positions as the deformed mesh: As-Rigid-As-Possible.
void arap(const Rig &rig, const std::vector<Pin> &pins, std::vector<double> &x, std::vector<double> &y)
{
    const int n = rig.n;
    std::vector<double> cs(static_cast<size_t>(n), 1.0), sn(static_cast<size_t>(n), 0.0); // each vertex's rotation
    std::vector<double> bx(static_cast<size_t>(n)), by(static_cast<size_t>(n));
    // The pins' targets, by slot.
    double tx[kMaxPins + 1] = {}, ty[kMaxPins + 1] = {};
    for (const Pin &pin : pins) {
        tx[pin.slot] = pin.x;
        ty[pin.slot] = pin.y;
    }
    // The first solve starts every vertex turned as the pins turned all
    // together (their best-fit rotation about their middle), so a puppet
    // swung round whole is rigid from the start and the rounds only have
    // the bends to settle.
    if (pins.size() >= 2) {
        double rx = 0, ry = 0, px = 0, py = 0;
        for (const Pin &pin : pins) {
            rx += pin.restX, ry += pin.restY, px += pin.x, py += pin.y;
        }
        rx /= pins.size(), ry /= pins.size(), px /= pins.size(), py /= pins.size();
        double a = 0, b = 0;
        for (const Pin &pin : pins) {
            const double ex = pin.restX - rx, ey = pin.restY - ry, dx = pin.x - px, dy = pin.y - py;
            a += ex * dx + ey * dy;
            b += ex * dy - ey * dx;
        }
        if (const double len = std::hypot(a, b); len > 1e-12) {
            std::fill(cs.begin(), cs.end(), a / len);
            std::fill(sn.begin(), sn.end(), b / len);
        }
    }
    x.resize(size_t(n));
    y.resize(size_t(n));
    std::vector<double> s00(static_cast<size_t>(n)), s01(static_cast<size_t>(n)), s10(static_cast<size_t>(n)), s11(static_cast<size_t>(n));
    for (int round = 0; round <= kRounds; ++round) {
        if (round > 0) {
            // Local step: each vertex's rotation that best carries its rest
            // edges onto the edges it has now (the 2D closed form of the
            // polar decomposition).
            std::fill(s00.begin(), s00.end(), 0.0);
            std::fill(s01.begin(), s01.end(), 0.0);
            std::fill(s10.begin(), s10.end(), 0.0);
            std::fill(s11.begin(), s11.end(), 0.0);
            for (size_t e = 0; e < rig.edgeA.size(); ++e) {
                const int i = rig.edgeA[e], j = rig.edgeB[e];
                const double ex = rig.restX[j] - rig.restX[i], ey = rig.restY[j] - rig.restY[i];
                const double dx = x[j] - x[i], dy = y[j] - y[i];
                s00[i] += ex * dx, s01[i] += ex * dy, s10[i] += ey * dx, s11[i] += ey * dy;
                s00[j] += ex * dx, s01[j] += ex * dy, s10[j] += ey * dx, s11[j] += ey * dy;
            }
            for (int i = 0; i < n; ++i) {
                const double a = s00[i] + s11[i], b = s01[i] - s10[i];
                const double len = std::hypot(a, b);
                if (len > 1e-12) {
                    cs[i] = a / len;
                    sn[i] = b / len;
                }
            }
        }
        // Global step: the positions whose edges best match the rotated
        // rest edges, with the pins held.
        for (int i = 0; i < n; ++i) {
            bx[i] = kRestWeight * rig.restX[i];
            by[i] = kRestWeight * rig.restY[i];
        }
        for (size_t e = 0; e < rig.edgeA.size(); ++e) {
            const int i = rig.edgeA[e], j = rig.edgeB[e];
            const double ex = rig.restX[i] - rig.restX[j], ey = rig.restY[i] - rig.restY[j];
            const double c = (cs[i] + cs[j]) / 2, s = (sn[i] + sn[j]) / 2;
            const double rx = c * ex - s * ey, ry = s * ex + c * ey;
            bx[i] += rx, by[i] += ry;
            bx[j] -= rx, by[j] -= ry;
        }
        for (const Rig::Bind &bind : rig.binds)
            for (int k = 0; k < 3; ++k) {
                bx[bind.v[k]] += kPinWeight * bind.w[k] * tx[bind.slot];
                by[bind.v[k]] += kPinWeight * bind.w[k] * ty[bind.slot];
            }
        solve(rig, bx.data(), by.data());
        x.swap(bx);
        y.swap(by);
        bx.resize(size_t(n));
        by.resize(size_t(n));
    }
}

std::vector<Pin> pinsOf(const Effect &e, double time, bool *moved)
{
    std::vector<Pin> pins;
    *moved = false;
    for (int slot = 1; slot <= kMaxPins; ++slot) {
        const PinKeys &key = keysOf(slot);
        const auto on = e.params.constFind(key.on);
        if (on == e.params.cend() || on->value < 0.5)
            continue;
        Pin pin;
        pin.slot = slot;
        pin.restX = e.param(key.restX, time);
        pin.restY = e.param(key.restY, time);
        pin.x = e.param(key.x, time);
        pin.y = e.param(key.y, time);
        *moved |= std::abs(pin.x - pin.restX) > 1e-3 || std::abs(pin.y - pin.restY) > 1e-3;
        pins.push_back(pin);
    }
    return pins;
}

std::shared_ptr<const Warp> warpFor(const std::shared_ptr<const Rig> &rig, const std::vector<Pin> &pins)
{
    quint64 key = 0;
    for (const Pin &pin : pins) {
        key = mix64(key, bitsOf(pin.x));
        key = mix64(key, bitsOf(pin.y));
    }
    {
        // A paused frame drawn again, or the same frame on both monitors.
        QMutexLocker lock(&cacheLock());
        for (auto it = solved().begin(); it != solved().end(); ++it)
            if (it->rig == rig->key && it->pins == key)
                return it->warp;
    }
    std::vector<double> x, y;
    arap(*rig, pins, x, y);
    auto warp = std::make_shared<Warp>();
    warp->vertices.resize(size_t(rig->n) * 4);
    for (int i = 0; i < rig->n; ++i) {
        float *v = &warp->vertices[size_t(i) * 4];
        v[0] = float(x[i] / rig->W);
        v[1] = float(y[i] / rig->H);
        v[2] = float(rig->restX[i] / rig->W);
        v[3] = float(rig->restY[i] / rig->H);
    }
    warp->indices = rig->triangles;
    QMutexLocker lock(&cacheLock());
    solved().push_front({rig->key, key, warp});
    if (solved().size() > kSolved)
        solved().pop_back();
    return warp;
}

int triangleCount(const Effect &e) { return int(e.param("triangles", 0)); }
double expansionOf(const Effect &e) { return e.param("expansion", 0); }

}

bool handles(const QString &type) { return type == QLatin1String("puppet"); }

QString pinKey(int slot, const char *suffix) { return QStringLiteral("pin%1%2").arg(slot).arg(QLatin1String(suffix)); }

bool unusedPinParam(const Effect &effect, const QString &key)
{
    if (key.size() < 4 || !key.startsWith(QLatin1String("pin")) || !key.at(3).isDigit())
        return false;
    int end = 3, slot = 0;
    while (end < key.size() && key.at(end).isDigit())
        slot = slot * 10 + key.at(end++).digitValue();
    if (slot < 1 || slot > kMaxPins)
        return false;
    const auto on = effect.params.constFind(keysOf(slot).on);
    return on == effect.params.cend() || on->value < 0.5;
}

void add(QVector<layerfx::Pass> &passes, const Effect &e, const layerfx::Context &c)
{
    bool moved = false;
    const std::vector<Pin> pins = pinsOf(e, c.time, &moved);
    if (pins.empty() || !c.layer)
        return;
    // Where the picture's alpha is: a title's or still's own pixels; a
    // video frame (no alpha) fills its frame.
    Alpha alpha;
    qint64 content = 0;
    const Layer &layer = *c.layer;
    if (layer.kind == Layer::Image && !layer.image.isNull() && layer.image.hasAlphaChannel()) {
        const QImage::Format f = layer.image.format();
        if (f == QImage::Format_ARGB32_Premultiplied || f == QImage::Format_ARGB32 || f == QImage::Format_RGBA8888
            || f == QImage::Format_RGBA8888_Premultiplied) {
            alpha = {layer.image.constBits(), layer.image.bytesPerLine(), 4, f == QImage::Format_ARGB32_Premultiplied || f == QImage::Format_ARGB32 ? (QSysInfo::ByteOrder == QSysInfo::LittleEndian ? 3 : 0) : 3,
                     layer.image.width(), layer.image.height()};
            content = layer.image.cacheKey();
        }
    } else if (layer.kind == Layer::Frame && layer.frame && layer.frame->format == VideoFrame::RGBA && layer.frame->rotation == 0
               && layer.frame->frame) {
        const VideoFrame &f = *layer.frame;
        alpha = {f.data(0), f.stride(0), 4, 3, f.width, f.height};
        content = qint64(mix64(mix64(quint64(quintptr(f.frame.get())), quint64(quintptr(f.data(0)))), quint64(f.frame->pts)));
    }
    if (!alpha.base)
        content = -1; // every opaque layer of a size shares one grid
    const std::shared_ptr<const Grid> grid = gridFor(alpha, content, c.frame, triangleCount(e), expansionOf(e));
    if (c.clip && c.clip->effects.size() > 0) {
        const qsizetype index = &e - c.clip->effects.constData();
        if (index >= 0 && index < c.clip->effects.size()) {
            QMutexLocker lock(&cacheLock());
            shown().insert((quint64(quint32(c.clip->id)) << 16) | quint64(index), grid);
        }
    }
    if (!moved)
        return;
    const std::shared_ptr<const Rig> rig = rigFor(grid, pins, nullptr);
    if (!rig || rig->binds.empty())
        return;
    layerfx::Pass pass;
    pass.kind = layerfx::kPuppetKind;
    pass.warp = warpFor(rig, pins);
    passes.append(pass);
}

std::shared_ptr<const Warp> deform(const Effect &effect, double time, QSizeF frame, const uchar *alphaBytes, int w, int h,
                                   qint64 contentKey, Stats *stats)
{
    bool moved = false;
    const std::vector<Pin> pins = pinsOf(effect, time, &moved);
    Alpha alpha;
    if (alphaBytes)
        alpha = {alphaBytes, qsizetype(w), 1, 0, w, h};
    const std::shared_ptr<const Grid> grid = gridFor(alpha, alphaBytes ? contentKey : -1, frame, triangleCount(effect), expansionOf(effect));
    bool built = false;
    const std::shared_ptr<const Rig> rig = rigFor(grid, pins, &built);
    if (!rig)
        return nullptr;
    if (stats) {
        stats->vertices = rig->n;
        stats->triangles = int(rig->triangles.size() / 3);
        stats->factored = built;
    }
    return warpFor(rig, pins);
}

QVector<QLineF> wireframe(int clipId, int index, const Effect &effect, double time, QSizeF frame)
{
    std::shared_ptr<const Grid> grid;
    {
        QMutexLocker lock(&cacheLock());
        grid = shown().value((quint64(quint32(clipId)) << 16) | quint64(index));
    }
    if (!grid && !frame.isEmpty())
        grid = gridFor(Alpha(), -1, frame, triangleCount(effect), expansionOf(effect));
    if (!grid)
        return {};
    bool moved = false;
    const std::vector<Pin> pins = pinsOf(effect, time, &moved);
    const std::shared_ptr<const Rig> rig = rigFor(grid, pins, nullptr);
    if (!rig)
        return {};
    std::vector<double> x = rig->restX, y = rig->restY;
    if (moved && !rig->binds.empty())
        arap(*rig, pins, x, y);
    QVector<QLineF> lines;
    lines.reserve(int(rig->edgeA.size()));
    for (size_t e = 0; e < rig->edgeA.size(); ++e)
        lines.append(QLineF(x[rig->edgeA[e]], y[rig->edgeA[e]], x[rig->edgeB[e]], y[rig->edgeB[e]]));
    return lines;
}

void clearCache()
{
    QMutexLocker lock(&cacheLock());
    grids().clear();
    rigs().clear();
    solved().clear();
    shown().clear();
}

// ---- The CPU's draw of the mesh -------------------------------------------------------
//
// What the GPU does with the same triangles: each pixel whose center lies
// inside a triangle (edges owned by the top-left rule, so a pixel on a
// shared edge is drawn once) takes the picture at the triangle's
// interpolated rest uv, sampled bilinearly with the edge clamped, and a
// later triangle covers an earlier one.

void rasterize(const float *src, float *dst, int w, int h, const Warp &warp)
{
    std::fill(dst, dst + size_t(w) * h * 4, 0.0f);
    const size_t triangles = warp.indices.size() / 3;
    if (!triangles || w <= 0 || h <= 0)
        return;
    auto sample = [&](float u, float v, float *out) {
        const float tx = u * w - 0.5f, ty = v * h - 0.5f;
        const float fx0 = std::floor(tx), fy0 = std::floor(ty);
        const float fx = tx - fx0, fy = ty - fy0;
        const int x0 = std::clamp(int(fx0), 0, w - 1), x1 = std::clamp(int(fx0) + 1, 0, w - 1);
        const int y0 = std::clamp(int(fy0), 0, h - 1), y1 = std::clamp(int(fy0) + 1, 0, h - 1);
        const float *a = src + (size_t(y0) * w + x0) * 4, *b = src + (size_t(y0) * w + x1) * 4;
        const float *c = src + (size_t(y1) * w + x0) * 4, *d = src + (size_t(y1) * w + x1) * 4;
        for (int k = 0; k < 4; ++k) {
            const float top = a[k] + (b[k] - a[k]) * fx, bottom = c[k] + (d[k] - c[k]) * fx;
            out[k] = top + (bottom - top) * fy;
        }
    };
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
            for (int py = top; py <= bottom; ++py) {
                const double cy = py + 0.5;
                float *row = dst + size_t(py) * w * 4;
                for (int px = left; px <= right; ++px) {
                    const double cx = px + 0.5;
                    const double e0 = (x2 - x1) * (cy - y1) - (y2 - y1) * (cx - x1);
                    const double e1 = (x0 - x2) * (cy - y2) - (y0 - y2) * (cx - x2);
                    const double e2 = (x1 - x0) * (cy - y0) - (y1 - y0) * (cx - x0);
                    if (e0 < 0 || e1 < 0 || e2 < 0)
                        continue;
                    if ((e0 == 0 && !own0) || (e1 == 0 && !own1) || (e2 == 0 && !own2))
                        continue;
                    const float l0 = float(e0 / area), l1 = float(e1 / area), l2 = 1.0f - l0 - l1;
                    sample(uv0[0] * l0 + uv1[0] * l1 + uv2[0] * l2, uv0[1] * l0 + uv1[1] * l1 + uv2[1] * l2, row + size_t(px) * 4);
                }
            }
        }
    });
}

}

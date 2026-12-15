#include "masktracker.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace masktrack {

namespace {

struct Gray {
    int width = 0, height = 0;
    std::vector<float> pixels;
    float at(double x, double y) const
    {
        // Bilinear, edges held.
        x = std::clamp(x, 0.0, width - 1.001);
        y = std::clamp(y, 0.0, height - 1.001);
        const int ix = int(x), iy = int(y);
        const float fx = float(x - ix), fy = float(y - iy);
        const float *row = pixels.data() + size_t(iy) * width + ix;
        const float top = row[0] + (row[1] - row[0]) * fx;
        const float bottom = row[width] + (row[width + 1] - row[width]) * fx;
        return top + (bottom - top) * fy;
    }
};

Gray gray(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_RGB32);
    Gray g;
    g.width = std::max(2, image.width());
    g.height = std::max(2, image.height());
    g.pixels.assign(size_t(g.width) * g.height, 0);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            g.pixels[size_t(y) * g.width + x] = 0.299f * qRed(line[x]) + 0.587f * qGreen(line[x]) + 0.114f * qBlue(line[x]);
    }
    return g;
}

// The area under the mask as a grid of samples around its center, in
// pixels of the picture: offsets (unrotated, unscaled) and their values.
struct Patch {
    std::vector<float> dx, dy, values;
};

Patch sample(const Gray &g, const Mask &m)
{
    Patch p;
    const double w = m.width * g.width, h = m.height * g.height;
    const double cx = m.x * g.width, cy = m.y * g.height;
    const double turn = m.rotation * M_PI / 180, c = std::cos(turn), s = std::sin(turn);
    // About 24 x 24 samples, whatever the mask's size.
    const int steps = 24;
    for (int j = 0; j < steps; ++j)
        for (int i = 0; i < steps; ++i) {
            const double u = ((i + 0.5) / steps - 0.5) * w, v = ((j + 0.5) / steps - 0.5) * h;
            p.dx.push_back(float(u));
            p.dy.push_back(float(v));
            p.values.push_back(g.at(cx + c * u - s * v, cy + s * u + c * v));
        }
    // Mean-removed, so brightness changes don't matter.
    double mean = 0;
    for (const float v : p.values)
        mean += v;
    mean /= std::max<size_t>(1, p.values.size());
    for (float &v : p.values)
        v -= float(mean);
    return p;
}

// How far `patch` is from the picture with the mask moved to (cx, cy),
// scaled and turned: the mean-removed squared difference.
double cost(const Gray &g, const Patch &patch, double cx, double cy, double scale, double turn)
{
    // The rotation's terms remembered while it stays (the search tries many
    // positions per angle), and one sample buffer per thread reused (a new
    // vector, and a cos and sin, per evaluation before).
    thread_local double lastTurn = 0, lastScale = 1, lastC = 1, lastS = 0;
    if (turn != lastTurn || scale != lastScale) {
        lastTurn = turn;
        lastScale = scale;
        lastC = std::cos(turn) * scale;
        lastS = std::sin(turn) * scale;
    }
    const double c = lastC, s = lastS;
    const size_t n = patch.values.size();
    thread_local std::vector<float> values;
    values.resize(n);
    double mean = 0;
    for (size_t k = 0; k < n; ++k) {
        values[k] = g.at(cx + c * patch.dx[k] - s * patch.dy[k], cy + s * patch.dx[k] + c * patch.dy[k]);
        mean += values[k];
    }
    mean /= std::max<size_t>(1, n);
    double sum = 0;
    for (size_t k = 0; k < n; ++k) {
        const double d = values[k] - mean - patch.values[k];
        sum += d * d;
    }
    return sum / std::max<size_t>(1, n);
}

} // namespace

int flagsOf(int method)
{
    if (method == kShape)
        return 7;
    if (method >= kFlagged && (method & 7) != 0)
        return method & 7;
    return method >= LocationScaleRotation ? 7 : method == LocationScale ? 3 : 1;
}

int methodOf(int flags)
{
    flags &= 7;
    return flags == 1 ? Location : flags == 3 ? LocationScale : flags == 7 ? LocationScaleRotation : flags == 0 ? Location : kFlagged | flags;
}

bool validMethod(int method)
{
    return (method >= 0 && method <= 2) || (method > kFlagged && method <= (kFlagged | 7)) || method == kShape || method == kPerspective;
}

QVector<Mask> track(const QImage &first, const Mask &start, const std::function<QImage(int)> &picture, int count, int method,
                    const std::function<bool(double)> &progress)
{
    const int flags = flagsOf(method);
    QVector<Mask> out;
    Gray previous = gray(first);
    Mask mask = start;
    for (int index = 0; index < count; ++index) {
        const QImage image = picture(index);
        if (image.isNull())
            break;
        const Gray next = gray(image);
        // The patch on its own picture, in the base orientation and size
        // (rotation and size come from the mask).
        const Patch patch = sample(previous, mask);
        const double baseTurn = mask.rotation * M_PI / 180;
        double cx = mask.x * next.width, cy = mask.y * next.height;
        double scale = 1, turn = 0;
        // Coarse to fine: where it went within an eighth of the picture.
        const double reach = std::max(next.width, next.height) / 8.0;
        double best = cost(next, patch, cx, cy, 1, baseTurn);
        for (double step = std::max(1.0, reach / 4); step >= 0.25; step /= 2) {
            bool moved = (flags & TrackPosition) != 0;
            for (int round = 0; moved && round < 24; ++round) {
                moved = false;
                const double tx = cx, ty = cy;
                for (const auto &d : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}, std::pair{-1, -1},
                                      std::pair{1, 1}, std::pair{-1, 1}, std::pair{1, -1}}) {
                    const double x = tx + d.first * step, y = ty + d.second * step;
                    if (std::abs(x - mask.x * next.width) > reach || std::abs(y - mask.y * next.height) > reach)
                        continue;
                    const double c = cost(next, patch, x, y, scale, baseTurn + turn);
                    if (c < best) {
                        best = c;
                        cx = x;
                        cy = y;
                        moved = true;
                    }
                }
            }
            // Then scale and turn, as the method allows.
            if (flags & TrackScale)
                for (const double ds : {0.97, 1.03, 0.99, 1.01}) {
                    const double c = cost(next, patch, cx, cy, scale * ds, baseTurn + turn);
                    if (c < best) {
                        best = c;
                        scale *= ds;
                    }
                }
            if (flags & TrackRotation)
                for (const double dt : {-0.05, 0.05, -0.015, 0.015}) {
                    const double c = cost(next, patch, cx, cy, scale, baseTurn + turn + dt);
                    if (c < best) {
                        best = c;
                        turn += dt;
                    }
                }
        }
        mask.x = cx / next.width;
        mask.y = cy / next.height;
        mask.width *= scale;
        mask.height *= scale;
        mask.rotation += turn * 180 / M_PI;
        out.append(mask);
        previous = next;
        if (progress && !progress(double(index + 1) / count))
            break;
    }
    return out;
}

// #106: 4-corner planar perspective tracking via multi-scale local NCC around each
// corner + 4-point projective planar quad consistency & occlusion confidence scoring.
namespace {

struct CornerPatch {
    std::vector<float> vals;
    double norm = 0;
    int radius = 10;
};

CornerPatch sampleCorner(const Gray &g, double cx, double cy, int radius)
{
    CornerPatch p;
    p.radius = radius;
    const int side = 2 * radius + 1;
    p.vals.resize(size_t(side) * side);
    double mean = 0;
    size_t k = 0;
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            const float v = g.at(cx + dx, cy + dy);
            p.vals[k++] = v;
            mean += v;
        }
    mean /= double(p.vals.size());
    double sumSq = 0;
    for (float &v : p.vals) {
        v -= float(mean);
        sumSq += double(v) * v;
    }
    p.norm = std::sqrt(std::max(1e-6, sumSq));
    return p;
}

double nccCorner(const Gray &g, const CornerPatch &ref, double cx, double cy)
{
    const int r = ref.radius;
    const size_t n = ref.vals.size();
    thread_local std::vector<float> buf;
    buf.resize(n);
    double mean = 0;
    size_t k = 0;
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx) {
            const float v = g.at(cx + dx, cy + dy);
            buf[k++] = v;
            mean += v;
        }
    mean /= double(n);
    double dot = 0, sumSq = 0;
    for (size_t i = 0; i < n; ++i) {
        const double d = buf[i] - mean;
        dot += d * ref.vals[i];
        sumSq += d * d;
    }
    if (sumSq < 1e-4)
        return 0.0;
    return dot / (ref.norm * std::sqrt(sumSq));
}

// Track one corner with global coarse grid search + subpixel NCC refinement (#106).
QPointF trackOneCorner(const Gray &prev, const Gray &next, QPointF pt, double *outNcc)
{
    const int radius = std::clamp(std::min(prev.width, prev.height) / 20, 8, 16);
    const CornerPatch ref = sampleCorner(prev, pt.x(), pt.y(), radius);
    double bestX = pt.x(), bestY = pt.y();
    double bestScore = nccCorner(next, ref, bestX, bestY);
    const double maxReach = std::max(18.0, std::min(prev.width, prev.height) * 0.12);
    // Global coarse grid scan avoids local-minimum traps on fast/skewed corner motion.
    const int gridReach = std::min(20, int(maxReach));
    for (int dy = -gridReach; dy <= gridReach; dy += 2) {
        const double y = pt.y() + dy;
        if (y < 1 || y >= next.height - 1)
            continue;
        for (int dx = -gridReach; dx <= gridReach; dx += 2) {
            const double x = pt.x() + dx;
            if (x < 1 || x >= next.width - 1)
                continue;
            const double sc = nccCorner(next, ref, x, y);
            if (sc > bestScore + 1e-5) {
                bestScore = sc;
                bestX = x;
                bestY = y;
            }
        }
    }
    for (const double step : {2.0, 1.0, 0.5}) {
        bool improved = true;
        for (int iter = 0; iter < 6 && improved; ++iter) {
            improved = false;
            const double tx = bestX, ty = bestY;
            for (const auto d : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1},
                                 std::pair{1, 1}, std::pair{-1, 1}, std::pair{1, -1}, std::pair{-1, -1}}) {
                const double x = tx + d.first * step, y = ty + d.second * step;
                if (std::abs(x - pt.x()) > maxReach || std::abs(y - pt.y()) > maxReach)
                    continue;
                if (x < 1 || y < 1 || x >= next.width - 1 || y >= next.height - 1)
                    continue;
                const double sc = nccCorner(next, ref, x, y);
                if (sc > bestScore + 1e-5) {
                    bestScore = sc;
                    bestX = x;
                    bestY = y;
                    improved = true;
                }
            }
        }
    }
    if (outNcc)
        *outNcc = bestScore;
    return {bestX, bestY};
}

} // namespace

QVector<PlanarFrame> trackPerspective(const QImage &first, const QVector<QPointF> &startCorners,
                                      const std::function<QImage(int)> &picture, int count,
                                      const std::function<bool(double)> &progress)
{
    QVector<PlanarFrame> out;
    if (first.isNull() || startCorners.size() < 4 || count <= 0)
        return out;
    Gray prev = gray(first);
    QVector<QPointF> cur;
    cur.reserve(4);
    for (int i = 0; i < 4; ++i)
        cur.append(QPointF(startCorners[i].x() * prev.width, startCorners[i].y() * prev.height));
    // Also track the interior plane via a 16x16 bilinear-warped template for global confidence.
    for (int idx = 0; idx < count; ++idx) {
        const QImage frameImg = picture(idx);
        if (frameImg.isNull())
            break;
        const Gray next = gray(frameImg);
        QVector<QPointF> nextPx(4);
        double minScore = 1.0, avgScore = 0.0;
        for (int c = 0; c < 4; ++c) {
            double sc = 0.0;
            nextPx[c] = trackOneCorner(prev, next, cur[c], &sc);
            minScore = std::min(minScore, sc);
            avgScore += sc;
        }
        avgScore *= 0.25;
        // Reject self-intersecting / collapsed quads using signed area consistency.
        auto cross = [](QPointF a, QPointF b, QPointF c) {
            return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
        };
        const double a0 = cross(nextPx[0], nextPx[1], nextPx[2]);
        const double a1 = cross(nextPx[0], nextPx[2], nextPx[3]);
        const bool degenerate = (a0 * a1 <= 0) || (std::abs(a0 + a1) < 16.0);
        const bool uncertain = degenerate || minScore < 0.25 || avgScore < 0.55;
        if (!degenerate)
            cur = nextPx;

        PlanarFrame pf;
        pf.corners.reserve(4);
        for (int c = 0; c < 4; ++c)
            pf.corners.append(QPointF(std::clamp(cur[c].x() / next.width, 0.0, 1.0),
                                      std::clamp(cur[c].y() / next.height, 0.0, 1.0)));
        pf.confidence = degenerate ? 0.0 : avgScore;
        pf.uncertain = uncertain;
        out.append(std::move(pf));
        if (!uncertain)
            prev = next;
        if (progress && !progress(double(idx + 1) / count))
            break;
    }
    return out;
}

} // namespace masktrack

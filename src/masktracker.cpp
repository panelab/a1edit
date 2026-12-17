#include "masktracker.h"

#include <QPolygonF>
#include <QTransform>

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
// pixels of the picture: offsets (unrotated, unscaled), their values
// (mean removed) and the values' norm.
struct Patch {
    std::vector<float> dx, dy, values;
    double norm = 0;
};

Patch sample(const Gray &g, const Mask &m, int steps = 24)
{
    Patch p;
    const double w = m.width * g.width, h = m.height * g.height;
    const double cx = m.x * g.width, cy = m.y * g.height;
    const double turn = m.rotation * M_PI / 180, c = std::cos(turn), s = std::sin(turn);
    // `steps` x `steps` samples (24 x 24 by default), whatever the mask's size.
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
    double sum = 0;
    for (float &v : p.values) {
        v -= float(mean);
        sum += double(v) * v;
    }
    p.norm = std::sqrt(sum);
    return p;
}

// How well `patch` matches the picture with the mask moved to (cx, cy),
// scaled and turned: normalized cross-correlation, 1 a perfect match, 0
// nothing alike (or nothing there: a flat area).
double score(const Gray &g, const Patch &patch, double cx, double cy, double scale, double turn)
{
    // The rotation's terms remembered while it stays (the search tries many
    // positions per angle), and one sample buffer per thread reused.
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
    double dot = 0, sum = 0;
    for (size_t k = 0; k < n; ++k) {
        const double d = values[k] - mean;
        dot += d * patch.values[k];
        sum += d * d;
    }
    if (sum < 1e-6 || patch.norm < 1e-6)
        return 0;
    return dot / (patch.norm * std::sqrt(sum));
}

// A match: the mask's center in picture pixels, and how good it is.
struct Fit {
    double x = 0, y = 0, score = -2;
};

// Climbs from `from` to the best nearby position, at each of `steps` in
// turn, staying within `reach` of (ox, oy).
Fit climb(const Gray &g, const Patch &patch, Fit from, double scale, double turn, std::initializer_list<double> steps, double ox, double oy,
          double reach)
{
    if (from.score < -1)
        from.score = score(g, patch, from.x, from.y, scale, turn);
    for (const double step : steps) {
        bool moved = true;
        for (int round = 0; moved && round < 24; ++round) {
            moved = false;
            const double tx = from.x, ty = from.y;
            for (const auto &d : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}, std::pair{-1, -1}, std::pair{1, 1},
                                  std::pair{-1, 1}, std::pair{1, -1}}) {
                const double x = tx + d.first * step, y = ty + d.second * step;
                if (std::abs(x - ox) > reach || std::abs(y - oy) > reach)
                    continue;
                const double v = score(g, patch, x, y, scale, turn);
                if (v > from.score) {
                    from = {x, y, v};
                    moved = true;
                }
            }
        }
    }
    return from;
}

// Every position within `reach` of (ox, oy) every 2 pixels, with a coarser
// patch: for a jump the climb can't find (fast motion, a wrong turn).
Fit scan(const Gray &g, const Patch &coarse, double ox, double oy, double scale, double turn, double reach)
{
    Fit best;
    const int r = int(std::ceil(reach / 2));
    for (int j = -r; j <= r; ++j)
        for (int i = -r; i <= r; ++i) {
            const double x = ox + 2 * i, y = oy + 2 * j;
            const double v = score(g, coarse, x, y, scale, turn);
            if (v > best.score)
                best = {x, y, v};
        }
    return best;
}

// The peak between samples: a parabola through the score one pixel either
// side, on each axis (the search alone lands on its grid, and each frame's
// rounding added up to pixels of drift over a clip).
Fit subpixel(const Gray &g, const Patch &patch, Fit at, double scale, double turn)
{
    const auto offset = [](double minus, double mid, double plus) {
        const double curve = minus - 2 * mid + plus;
        return curve < -1e-9 ? std::clamp(0.5 * (minus - plus) / curve, -0.5, 0.5) : 0.0;
    };
    const double dx = offset(score(g, patch, at.x - 1, at.y, scale, turn), at.score, score(g, patch, at.x + 1, at.y, scale, turn));
    const double dy = offset(score(g, patch, at.x, at.y - 1, scale, turn), at.score, score(g, patch, at.x, at.y + 1, scale, turn));
    const Fit refined{at.x + dx, at.y + dy, score(g, patch, at.x + dx, at.y + dy, scale, turn)};
    return refined.score >= at.score ? refined : at;
}

// Below this standard deviation (grey levels) a patch has nothing to follow.
constexpr double kWeakSeed = 3.0;
// A match worse than this (correlation) is a lost track, not a guess.
constexpr double kLost = 0.5;
// Below this a corner's window has no corner in it (cornerness()).
constexpr double kCornerness = 3.0;
// A match this good needs no wider search.
constexpr double kConfident = 0.85;
// The first picture's patch takes over from the last picture's when it
// matches at least this well: tracking against a fixed reference doesn't
// drift, tracking frame to frame does.
constexpr double kAnchored = 0.8;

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
                    const std::function<bool(double)> &progress, Outcome *outcome)
{
    const int flags = flagsOf(method);
    const bool position = (flags & TrackPosition) != 0;
    QVector<Mask> out;
    Outcome result;
    Gray previous = gray(first);
    // The first picture's patch: the reference every frame is pulled back
    // onto, and the seed checked for anything to follow at all (a flat
    // patch has no position; it just turns and scales by nothing).
    const Patch anchor = sample(previous, start);
    if (position && anchor.norm / std::sqrt(double(std::max<size_t>(1, anchor.values.size()))) < kWeakSeed) {
        result.weakSeed = true;
        if (outcome)
            *outcome = result;
        return out;
    }
    Mask mask = start;
    double vx = 0, vy = 0; // the last frame's move, in picture pixels
    for (int index = 0; index < count; ++index) {
        const QImage image = picture(index);
        if (image.isNull())
            break;
        const Gray next = gray(image);
        // The patch on its own picture, in the base orientation and size
        // (rotation and size come from the mask).
        const Patch patch = index == 0 ? anchor : sample(previous, mask);
        const double baseTurn = mask.rotation * M_PI / 180;
        const double lastX = mask.x * next.width, lastY = mask.y * next.height;
        // Searched around where it would be moving as it was, within an
        // eighth of the picture of there.
        const double reach = std::max(next.width, next.height) / 8.0;
        const double ox = position ? lastX + vx : lastX, oy = position ? lastY + vy : lastY;
        double scale = 1, turn = 0;
        Fit fit{ox, oy, -2};
        if (position) {
            fit = climb(next, patch, fit, scale, baseTurn, {4, 2, 1}, ox, oy, reach);
            if (fit.score < kConfident) {
                const Fit wide = scan(next, sample(previous, mask, 12), ox, oy, scale, baseTurn, reach);
                const Fit climbed = climb(next, patch, {wide.x, wide.y, -2}, scale, baseTurn, {1}, ox, oy, reach);
                if (climbed.score > fit.score)
                    fit = climbed;
            }
        } else {
            fit.score = score(next, patch, fit.x, fit.y, scale, baseTurn);
        }
        // Then scale and turn, as the method allows, and the position again.
        for (int round = 0; round < 4 && (flags & (TrackScale | TrackRotation)); ++round) {
            const double before = fit.score;
            if (flags & TrackScale)
                for (const double ds : {0.97, 1.03, 0.99, 1.01}) {
                    const double v = score(next, patch, fit.x, fit.y, scale * ds, baseTurn + turn);
                    if (v > fit.score) {
                        fit.score = v;
                        scale *= ds;
                    }
                }
            if (flags & TrackRotation)
                for (const double dt : {-0.05, 0.05, -0.015, 0.015}) {
                    const double v = score(next, patch, fit.x, fit.y, scale, baseTurn + turn + dt);
                    if (v > fit.score) {
                        fit.score = v;
                        turn += dt;
                    }
                }
            if (position)
                fit = climb(next, patch, fit, scale, baseTurn + turn, {1}, ox, oy, reach);
            if (fit.score <= before + 1e-6)
                break;
        }
        if (position) {
            fit = subpixel(next, patch, climb(next, patch, fit, scale, baseTurn + turn, {0.5}, ox, oy, reach), scale, baseTurn + turn);
            // Pulled back onto the first picture's look when that still
            // matches: frame-to-frame errors then don't add up to drift.
            const double ratio = mask.width * scale / std::max(1e-9, start.width);
            const double total = (mask.rotation * M_PI / 180 + turn);
            const Fit anchored = subpixel(next, anchor, climb(next, anchor, {fit.x, fit.y, -2}, ratio, total, {1, 0.5}, fit.x, fit.y, 3), ratio,
                                          total);
            if (anchored.score >= kAnchored)
                fit = {anchored.x, anchored.y, std::max(fit.score, anchored.score)};
            if (fit.score < kLost) {
                result.lostAt = index;
                break;
            }
            vx = fit.x - lastX;
            vy = fit.y - lastY;
        }
        mask.x = fit.x / next.width;
        mask.y = fit.y / next.height;
        mask.width *= scale;
        mask.height *= scale;
        mask.rotation += turn * 180 / M_PI;
        out.append(mask);
        result.confidence.append(fit.score);
        previous = next;
        if (progress && !progress(double(index + 1) / count))
            break;
    }
    if (outcome)
        *outcome = result;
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

// How well a corner's window pins down a position: the smaller eigenvalue
// of its gradients' structure tensor, per pixel (Shi-Tomasi). Near zero on
// a flat area and along a plain edge, where a match slides.
double cornerness(const Gray &g, double cx, double cy, int radius)
{
    double xx = 0, yy = 0, xy = 0;
    int n = 0;
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            const double x = cx + dx, y = cy + dy;
            const double gx = (g.at(x + 1, y) - g.at(x - 1, y)) / 2, gy = (g.at(x, y + 1) - g.at(x, y - 1)) / 2;
            xx += gx * gx;
            yy += gy * gy;
            xy += gx * gy;
            ++n;
        }
    xx /= n;
    yy /= n;
    xy /= n;
    return (xx + yy) / 2 - std::sqrt(std::max(0.0, (xx - yy) * (xx - yy) / 4 + xy * xy));
}

// The peak between samples, as subpixel() does for patches.
QPointF cornerPeak(const Gray &g, const CornerPatch &ref, QPointF at, double *score)
{
    const auto offset = [](double minus, double mid, double plus) {
        const double curve = minus - 2 * mid + plus;
        return curve < -1e-9 ? std::clamp(0.5 * (minus - plus) / curve, -0.5, 0.5) : 0.0;
    };
    const double mid = nccCorner(g, ref, at.x(), at.y());
    const QPointF moved(at.x() + offset(nccCorner(g, ref, at.x() - 1, at.y()), mid, nccCorner(g, ref, at.x() + 1, at.y())),
                        at.y() + offset(nccCorner(g, ref, at.x(), at.y() - 1), mid, nccCorner(g, ref, at.x(), at.y() + 1)));
    const double v = nccCorner(g, ref, moved.x(), moved.y());
    *score = std::max(v, mid);
    return v >= mid ? moved : at;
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
    const QPointF fine = cornerPeak(next, ref, {bestX, bestY}, &bestScore);
    if (outNcc)
        *outNcc = bestScore;
    return fine;
}

// The first picture's patch around a corner, matched again near where the
// frame-to-frame search put it: kept when it still matches well, so the
// corners don't drift.
QPointF anchorCorner(const Gray &next, const CornerPatch &first, QPointF at, double *score)
{
    double best = nccCorner(next, first, at.x(), at.y());
    QPointF found = at;
    for (const double step : {1.0, 0.5})
        for (int round = 0; round < 3; ++round) {
            const QPointF from = found;
            for (const auto d : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                const QPointF p(from.x() + d.first * step, from.y() + d.second * step);
                if (std::abs(p.x() - at.x()) > 3 || std::abs(p.y() - at.y()) > 3)
                    continue;
                const double v = nccCorner(next, first, p.x(), p.y());
                if (v > best) {
                    best = v;
                    found = p;
                }
            }
            if (found == from)
                break;
        }
    found = cornerPeak(next, first, found, &best);
    *score = best;
    return found;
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
    // Each corner's look on the first picture, and whether it has any: a
    // corner on a flat area (a mask drawn loosely around a subject) can't be
    // found by its looks, and goes where the corners that can go instead,
    // or with the whole area inside when none can.
    const int radius = std::clamp(std::min(prev.width, prev.height) / 20, 8, 16);
    QVector<CornerPatch> anchors;
    QVector<bool> textured;
    int strong = 0;
    for (const QPointF &c : cur) {
        anchors.append(sampleCorner(prev, c.x(), c.y(), radius));
        textured.append(cornerness(prev, c.x(), c.y(), radius) >= kCornerness);
        strong += textured.last();
    }
    const QRectF bounds = QPolygonF(cur).boundingRect();
    Mask inside;
    inside.x = bounds.center().x() / prev.width;
    inside.y = bounds.center().y() / prev.height;
    inside.width = bounds.width() / prev.width;
    inside.height = bounds.height() / prev.height;
    const Patch insideFirst = sample(prev, inside);
    QPointF insideAt = bounds.center(), insideMove;
    for (int idx = 0; idx < count; ++idx) {
        const QImage frameImg = picture(idx);
        if (frameImg.isNull())
            break;
        const Gray next = gray(frameImg);
        QVector<QPointF> nextPx(4);
        double minScore = 1.0, avgScore = 0.0;
        for (int c = 0; c < 4; ++c) {
            if (!textured[c])
                continue;
            double sc = 0.0;
            nextPx[c] = trackOneCorner(prev, next, cur[c], &sc);
            double held = 0;
            const QPointF anchored = anchorCorner(next, anchors[c], nextPx[c], &held);
            if (held >= kAnchored) {
                nextPx[c] = anchored;
                sc = std::max(sc, held);
            }
            minScore = std::min(minScore, sc);
            avgScore += sc;
        }
        if (strong < 4) {
            // The plain corners move as the textured ones do: shifted with
            // one, turned and scaled with two, as a plane with three.
            QVector<QPointF> from, to;
            for (int c = 0; c < 4; ++c)
                if (textured[c]) {
                    from.append(cur[c]);
                    to.append(nextPx[c]);
                }
            QTransform move;
            if (strong >= 3) {
                QTransform::quadToQuad(QPolygonF({from[0], from[1], from[2], from[0] + from[2] - from[1]}),
                                       QPolygonF({to[0], to[1], to[2], to[0] + to[2] - to[1]}), move);
            } else if (strong == 2) {
                const QPointF a = from[1] - from[0], b = to[1] - to[0];
                const double la = std::hypot(a.x(), a.y()), lb = std::hypot(b.x(), b.y());
                move.translate(to[0].x(), to[0].y());
                if (la > 1e-6) {
                    move.rotateRadians(std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x()));
                    move.scale(lb / la, lb / la);
                }
                move.translate(-from[0].x(), -from[0].y());
            } else if (strong == 1) {
                move.translate(to[0].x() - from[0].x(), to[0].y() - from[0].y());
            } else {
                // No corner to go by: the area inside, followed as a point
                // is (moving as it was, to a fraction of a pixel, held to
                // its first look).
                Mask now = inside;
                now.x = insideAt.x() / prev.width;
                now.y = insideAt.y() / prev.height;
                const Patch patch = sample(prev, now);
                const double reach = std::max(next.width, next.height) / 8.0;
                const double ox = insideAt.x() + insideMove.x(), oy = insideAt.y() + insideMove.y();
                Fit fit = climb(next, patch, {ox, oy, -2}, 1, 0, {4, 2, 1}, ox, oy, reach);
                if (fit.score < kConfident) {
                    const Fit wide = scan(next, sample(prev, now, 12), ox, oy, 1, 0, reach);
                    const Fit climbed = climb(next, patch, {wide.x, wide.y, -2}, 1, 0, {1}, ox, oy, reach);
                    if (climbed.score > fit.score)
                        fit = climbed;
                }
                fit = subpixel(next, patch, climb(next, patch, fit, 1, 0, {0.5}, ox, oy, reach), 1, 0);
                const Fit anchored = subpixel(next, insideFirst, climb(next, insideFirst, {fit.x, fit.y, -2}, 1, 0, {1, 0.5}, fit.x, fit.y, 3), 1, 0);
                if (anchored.score >= kAnchored)
                    fit = {anchored.x, anchored.y, std::max(fit.score, anchored.score)};
                minScore = avgScore = fit.score;
                // Lost: held where it was.
                insideMove = fit.score >= kLost ? QPointF(fit.x, fit.y) - insideAt : QPointF();
                insideAt += insideMove;
                move.translate(insideMove.x(), insideMove.y());
            }
            for (int c = 0; c < 4; ++c)
                if (!textured[c])
                    nextPx[c] = move.map(cur[c]);
        }
        if (strong > 0)
            avgScore /= strong;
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

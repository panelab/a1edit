#include "shapelayer.h"

#include <QCoreApplication>
#include <QPainterPathStroker>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <functional>
#include <QHash>
#include <QMutex>
#include <list>

namespace shapelayer {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// Corners rounded by cutting each one back by up to `radius` along both
// sides and joining the cuts with a curve through the old corner.
QPainterPath rounded(const QPolygonF &corners, double radius)
{
    QPainterPath path;
    const int n = corners.size();
    if (n < 3)
        return path;
    if (radius <= 0) {
        path.addPolygon(corners);
        path.closeSubpath();
        return path;
    }
    for (int i = 0; i < n; ++i) {
        const QPointF prev = corners[(i + n - 1) % n], at = corners[i], next = corners[(i + 1) % n];
        const QPointF a = prev - at, b = next - at;
        const double la = std::hypot(a.x(), a.y()), lb = std::hypot(b.x(), b.y());
        const double cut = std::min({radius, la / 2, lb / 2});
        const QPointF in = at + a / std::max(1e-9, la) * cut, out = at + b / std::max(1e-9, lb) * cut;
        if (i == 0)
            path.moveTo(in);
        else
            path.lineTo(in);
        path.quadTo(at, out);
    }
    path.closeSubpath();
    return path;
}

// A smooth pseudo-random value in -1..1 for a point along the outline and
// a moment, from a few fixed sines (no state, so any frame draws alone).
double wave(double along, double time, int channel)
{
    const double c = channel * 1.7;
    return (std::sin(along * 2.1 + time * 1.3 + c) + std::sin(along * 3.7 - time * 0.9 + c * 2.3) * 0.6
            + std::sin(along * 6.3 + time * 2.1 + c * 0.7) * 0.3)
           / 1.9;
}

// An outline flattened once and walked by distance: pointAtPercent() and
// angleAtPercent() measure the whole path again on every call, so sampling
// an outline at n points with them costs n times its length (29 ms for a
// Wiggle on one rounded star). Lengths along the outline as Qt counts them:
// the pieces end to end, the jumps between them free.
struct Walker {
    QVector<QPointF> points;
    QVector<double> along; // distance at each point
    QVector<bool> starts;  // a point that begins a piece (no segment to it)
    double length = 0;

    explicit Walker(const QPainterPath &path)
    {
        for (const QPolygonF &piece : path.toSubpathPolygons()) {
            for (int i = 0; i < piece.size(); ++i) {
                if (i > 0)
                    length += std::hypot(piece[i].x() - piece[i - 1].x(), piece[i].y() - piece[i - 1].y());
                points.append(piece[i]);
                along.append(length);
                starts.append(i == 0);
            }
        }
    }
    // The segment holding distance d: its end point's index (> 0), and how
    // far along it d is.
    std::pair<int, double> locate(double d) const
    {
        int i = int(std::upper_bound(along.begin(), along.end(), d) - along.begin());
        i = std::clamp(i, 1, int(points.size()) - 1);
        while (i > 1 && starts[i])
            --i; // the free jump into a piece: use the last real segment
        while (i < points.size() - 1 && starts[i])
            ++i;
        const double span = along[i] - along[i - 1];
        return {i, span > 1e-12 ? std::clamp((d - along[i - 1]) / span, 0.0, 1.0) : 0.0};
    }
    QPointF pointAt(double t) const
    {
        if (points.size() < 2)
            return points.isEmpty() ? QPointF() : points.first();
        const auto [i, f] = locate(std::clamp(t, 0.0, 1.0) * length);
        return points[i - 1] + (points[i] - points[i - 1]) * f;
    }
    // Degrees counterclockwise from the x axis, y up (angleAtPercent's).
    double angleAt(double t) const
    {
        if (points.size() < 2)
            return 0;
        const int i = locate(std::clamp(t, 0.0, 1.0) * length).first;
        const QPointF d = points[i] - points[i - 1];
        double a = std::atan2(-d.y(), d.x()) * 180 / M_PI;
        return a < 0 ? a + 360 : a;
    }
};

}

QVector<ParamDef> params()
{
    return {{"starInner", tr("Star Inner Radius"), 50, 1, 100, 0.5, 1, " %"},
            {"roundCorners", tr("Round Corners"), 0, 0, 2000, 0.5, 1, ""},
            {"offsetPath", tr("Offset Paths"), 0, -1000, 1000, 0.5, 1, ""},
            {"wiggleSize", tr("Wiggle Size"), 0, 0, 1000, 0.5, 1, ""},
            {"wiggleDetail", tr("Wiggle Detail"), 10, 1, 100, 1, 0, ""},
            {"wiggleSpeed", tr("Wiggles/Second"), 2, 0, 30, 0.1, 1, ""},
            {"trimStart", tr("Trim Start"), 0, 0, 100, 0.1, 1, " %"},
            {"trimEnd", tr("Trim End"), 100, 0, 100, 0.1, 1, " %"},
            {"trimOffset", tr("Trim Offset"), 0, -36000, 36000, 1, 1, "°"},
            {"repeatCopies", tr("Repeater Copies"), 1, 1, 100, 1, 0, ""},
            {"repeatX", tr("Repeater Position X"), 100, -10000, 10000, 1, 1, ""},
            {"repeatY", tr("Repeater Position Y"), 0, -10000, 10000, 1, 1, ""},
            {"repeatRotation", tr("Repeater Rotation"), 0, -3600, 3600, 0.5, 1, "°"},
            {"repeatScale", tr("Repeater Scale"), 100, 1, 1000, 0.5, 1, " %"},
            {"mergeMode", tr("Merge Paths"), 0, 0, 4, 1, 0, "",
             {tr("Off"), tr("Merge"), tr("Subtract"), tr("Intersect"), tr("Exclude Intersections")}, false},
            {"mergeShape", tr("Merge With"), 0, 0, 4, 1, 0, "",
             {tr("Its Own Pieces"), tr("Rectangle"), tr("Ellipse"), tr("Polygon"), tr("Star")}, false},
            {"mergeWidth", tr("Merge Shape Width"), 200, 1, 20000, 1, 0, ""},
            {"mergeHeight", tr("Merge Shape Height"), 200, 1, 20000, 1, 0, ""},
            {"mergeX", tr("Merge Shape Position X"), 0, -10000, 10000, 1, 1, ""},
            {"mergeY", tr("Merge Shape Position Y"), 0, -10000, 10000, 1, 1, ""},
            {"mergeRotation", tr("Merge Shape Rotation"), 0, -3600, 3600, 0.5, 1, "°"}};
}

QVector<QPainterPath> pieces(const QPainterPath &path)
{
    QVector<QPainterPath> out;
    QPainterPath piece;
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element el = path.elementAt(i);
        if (el.isMoveTo()) {
            if (!piece.isEmpty())
                out.append(piece);
            piece = QPainterPath();
            piece.moveTo(el);
        } else if (el.isLineTo()) {
            piece.lineTo(el);
        } else if (el.isCurveTo() && i + 2 < path.elementCount()) {
            piece.cubicTo(el, path.elementAt(i + 1), path.elementAt(i + 2));
            i += 2;
        }
    }
    if (!piece.isEmpty())
        out.append(piece);
    return out;
}

namespace {

// The booleans' results for the last few inputs: a still shape (or one
// whose merge isn't animated) gives the same outline every frame, and its
// union of 100 copies costs ~24 ms, so it is worked out once. Keyed on
// every coordinate (exact), at most 16 entries; the renderers call from
// several threads.
struct MergeCache {
    QMutex lock;
    std::list<std::pair<QByteArray, QPainterPath>> entries; // newest first
};

MergeCache &mergeCache()
{
    static MergeCache cache;
    return cache;
}

QByteArray mergeKey(const QVector<QPainterPath> &shapes, int mode)
{
    QByteArray key;
    int count = 0;
    for (const QPainterPath &s : shapes)
        count += s.elementCount();
    key.reserve(8 + shapes.size() * 4 + count * 17);
    key.append(char(mode));
    for (const QPainterPath &s : shapes) {
        const int n = s.elementCount();
        key.append(reinterpret_cast<const char *>(&n), sizeof n);
        for (int i = 0; i < n; ++i) {
            const QPainterPath::Element el = s.elementAt(i);
            key.append(char(el.type));
            key.append(reinterpret_cast<const char *>(&el.x), sizeof el.x);
            key.append(reinterpret_cast<const char *>(&el.y), sizeof el.y);
        }
    }
    return key;
}

QPainterPath mergeUncached(const QVector<QPainterPath> &input, int mode);

}

QPainterPath merge(const QVector<QPainterPath> &input, int mode)
{
    if (input.isEmpty() || mode <= 0)
        return {};
    // Exclude and a lone piece need no boolean.
    if (mode == 4 && input.size() != 2)
        return mergeUncached(input, mode);
    if (input.size() == 1)
        return mergeUncached(input, mode);
    const QByteArray key = mergeKey(input, mode);
    MergeCache &cache = mergeCache();
    {
        QMutexLocker locker(&cache.lock);
        for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
            if (it->first == key) {
                cache.entries.splice(cache.entries.begin(), cache.entries, it);
                return it->second;
            }
        }
    }
    const QPainterPath out = mergeUncached(input, mode);
    QMutexLocker locker(&cache.lock);
    cache.entries.emplace_front(key, out);
    while (cache.entries.size() > 16)
        cache.entries.pop_back();
    return out;
}

namespace {

QPainterPath mergeUncached(const QVector<QPainterPath> &input, int mode)
{
    QVector<QPainterPath> shapes = input;
    for (QPainterPath &s : shapes) {
        s.closeSubpath();
        s.setFillRule(Qt::WindingFill);
    }
    if (shapes.size() == 1)
        return shapes.first();
    // Combined in pairs, then pairs of pairs: each boolean sees two outlines
    // of similar size. (One simplified() over all the pieces at once, or a
    // running total, costs 50 to 60 times more on 100 copies.)
    const std::function<QPainterPath(int, int)> tree = [&](int a, int b) -> QPainterPath {
        if (b - a == 1)
            return shapes[a];
        const int m = (a + b) / 2;
        return tree(a, m).united(tree(m, b));
    };
    switch (mode) {
    case 1:
        return tree(0, int(shapes.size()));
    case 2:
        return shapes.first().subtracted(tree(1, int(shapes.size())));
    case 3: {
        QPainterPath out = shapes.first();
        for (int i = 1; i < shapes.size() && !out.isEmpty(); ++i)
            out = out.intersected(shapes[i]);
        return out;
    }
    default: {
        // Where an odd number of them cover. Two shapes (an outline and the
        // second shape): the union less the overlap, so an outline that
        // overlaps itself stays whole. More (the Repeater's copies): all of
        // them under the odd-even rule, which fills exactly that and whose
        // every edge is a border of it, so the stroke follows too; no
        // boolean (a pairwise one costs seconds on 100 copies).
        if (shapes.size() == 2)
            return shapes[0].united(shapes[1]).subtracted(shapes[0].intersected(shapes[1]));
        QPainterPath all;
        for (const QPainterPath &s : std::as_const(shapes))
            all.addPath(s);
        all.setFillRule(Qt::OddEvenFill);
        return all;
    }
    }
}

}

QPainterPath regular(const Effect &e, double time, double w, double h, bool star)
{
    const int sides = std::clamp(int(std::lround(e.param("sides", time))), 3, 64);
    const double inner = std::clamp(e.param("starInner", time), 1.0, 100.0) / 100;
    QPolygonF corners;
    const int count = star ? sides * 2 : sides;
    for (int i = 0; i < count; ++i) {
        const double angle = -M_PI / 2 + 2 * M_PI * i / count;
        const double r = star && i % 2 ? inner : 1.0;
        corners << QPointF(std::cos(angle) * w / 2 * r, std::sin(angle) * h / 2 * r);
    }
    return rounded(corners, e.param("roundCorners", time));
}

QPainterPath trim(const QPainterPath &path, double start, double end, double offset)
{
    start = std::clamp(start, 0.0, 1.0);
    end = std::clamp(end, 0.0, 1.0);
    if (end < start)
        std::swap(start, end);
    if (end - start >= 1 - 1e-9 || path.isEmpty())
        return path;
    QPainterPath out;
    if (end - start <= 1e-9)
        return out;
    const Walker walk(path);
    const double length = walk.length;
    // Sampled every two units or so: smooth curves stay smooth.
    const int steps = std::clamp(int(length * (end - start) / 2), 8, 4000);
    offset -= std::floor(offset);
    bool drawing = false;
    double last = -1;
    for (int i = 0; i <= steps; ++i) {
        double t = start + (end - start) * i / steps + offset;
        t -= std::floor(t);
        if (i == steps && t == 0 && end + offset >= 1)
            t = 1;
        // Wrapping past the end starts a second piece at the beginning.
        if (drawing && t < last) {
            out.lineTo(walk.pointAt(1));
            out.moveTo(walk.pointAt(0));
        }
        const QPointF p = walk.pointAt(t);
        if (!drawing)
            out.moveTo(p);
        else
            out.lineTo(p);
        drawing = true;
        last = t;
    }
    return out;
}

QPainterPath operators(const QPainterPath &input, const Effect &e, double time)
{
    QPainterPath path = input;
    // Offset Paths: grown by the outline of a stroke as wide as twice the
    // offset, or shrunk by taking it away.
    if (const double offset = e.param("offsetPath", time); std::abs(offset) > 1e-3) {
        QPainterPathStroker stroker;
        stroker.setWidth(std::abs(offset) * 2);
        stroker.setJoinStyle(Qt::RoundJoin);
        const QPainterPath band = stroker.createStroke(path);
        path = offset > 0 ? path.united(band) : path.subtracted(band);
    }
    // Wiggle Paths: every point of the outline pushed along its normal by a
    // smooth wave that drifts with time.
    if (const double size = e.param("wiggleSize", time); size > 1e-3 && !path.isEmpty()) {
        const double detail = std::clamp(e.param("wiggleDetail", time), 1.0, 100.0);
        const double phase = time / 30.0 * e.param("wiggleSpeed", time) * 2 * M_PI;
        const Walker walk(path);
        const int steps = std::clamp(int(walk.length / 3), 24, 3000);
        QPainterPath wiggled;
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i % steps) / steps;
            const QPointF p = walk.pointAt(t);
            const double angle = walk.angleAt(t) * M_PI / 180;
            const QPointF normal(std::sin(angle), std::cos(angle));
            const QPointF q = p + normal * size * wave(t * detail * 2 * M_PI, phase, 0);
            if (i == 0)
                wiggled.moveTo(q);
            else
                wiggled.lineTo(q);
        }
        wiggled.closeSubpath();
        path = wiggled;
    }
    // Trim Paths.
    const double start = e.param("trimStart", time) / 100, end = e.param("trimEnd", time) / 100;
    if (start > 1e-6 || end < 1 - 1e-6)
        path = trim(path, start, end, e.param("trimOffset", time) / 360);
    // Repeater: copies, each moved, turned and scaled from the one before.
    if (const int copies = std::clamp(int(std::lround(e.param("repeatCopies", time))), 1, 100); copies > 1) {
        const double dx = e.param("repeatX", time), dy = e.param("repeatY", time);
        const double rotation = e.param("repeatRotation", time), scale = e.param("repeatScale", time) / 100;
        QPainterPath all;
        all.setFillRule(Qt::WindingFill);
        QTransform step;
        step.translate(dx, dy);
        step.rotate(rotation);
        step.scale(scale, scale);
        QTransform t;
        for (int i = 0; i < copies; ++i) {
            all.addPath(t.map(path));
            t = step * t;
        }
        // Centered on the copies, so the layer's anchor stays in the middle.
        const QPointF middle = all.boundingRect().center() - path.boundingRect().center();
        path = all.translated(-middle);
    }
    // Merge Paths: the outline's own pieces (the Repeater's copies, a Pen
    // outline's separate loops) combined with each other, or the outline
    // combined with a second shape laid over it.
    if (const int mode = std::clamp(int(std::lround(e.param("mergeMode", time))), 0, 4); mode > 0 && !path.isEmpty()) {
        const int with = std::clamp(int(std::lround(e.param("mergeShape", time))), 0, 4);
        if (with == 0) {
            path = merge(pieces(path), mode);
        } else {
            const double w = std::max(1.0, e.param("mergeWidth", time)), h = std::max(1.0, e.param("mergeHeight", time));
            QPainterPath other;
            if (with == 1)
                other.addRect(-w / 2, -h / 2, w, h);
            else if (with == 2)
                other.addEllipse(QPointF(), w / 2, h / 2);
            else
                other = regular(e, time, w, h, with == 4);
            QTransform place;
            place.translate(e.param("mergeX", time), e.param("mergeY", time));
            place.rotate(e.param("mergeRotation", time));
            path = merge({path, place.map(other)}, mode);
        }
    }
    return path;
}

}

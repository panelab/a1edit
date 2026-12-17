#include "maskshape.h"
#include "parallel.h"

#include <QPainter>
#include <QPainterPathStroker>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <vector>

namespace maskshape {

QVector<QPointF> parsePoints(const QString &text)
{
    QVector<QPointF> out;
    for (const QString &pair : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList xy = pair.split(',');
        bool okX = false, okY = false;
        const double x = xy.value(0).toDouble(&okX), y = xy.value(1).toDouble(&okY);
        if (okX && okY && std::isfinite(x) && std::isfinite(y))
            out.append(QPointF(x, y));
    }
    return out;
}

QString formatPoints(const QVector<QPointF> &points)
{
    QStringList parts;
    for (const QPointF &p : points)
        parts << QString::number(p.x(), 'f', 4) + "," + QString::number(p.y(), 'f', 4);
    return parts.join(';');
}

QVector<QPointF> parseHandles(const QString &text)
{
    QVector<QPointF> out;
    bool any = false;
    const QStringList pairs = text.split(';', Qt::SkipEmptyParts);
    for (const QString &pair : pairs) {
        const QStringList v = pair.split(',');
        bool okX = false, okY = false;
        const double x = v.value(0).toDouble(&okX), y = v.value(1).toDouble(&okY);
        if (!okX || !okY || !std::isfinite(x) || !std::isfinite(y))
            continue; // as parsePoints skips it
        double h[4] = {0, 0, 0, 0};
        if (v.size() >= 6) {
            for (int k = 0; k < 4; ++k) {
                bool ok = false;
                const double d = v[2 + k].toDouble(&ok);
                h[k] = ok && std::isfinite(d) ? d : 0;
            }
            any = true;
        }
        out.append(QPointF(h[0], h[1]));
        out.append(QPointF(h[2], h[3]));
    }
    return any ? out : QVector<QPointF>();
}

QString formatPoints(const QVector<QPointF> &points, const QVector<QPointF> &handles)
{
    if (handles.size() != points.size() * 2)
        return formatPoints(points);
    QStringList parts;
    const auto n = [](double d) { return QString::number(d, 'f', 4); };
    for (int i = 0; i < points.size(); ++i) {
        const QPointF p = points[i], in = handles[2 * i], out = handles[2 * i + 1];
        parts << n(p.x()) + "," + n(p.y()) + "," + n(in.x()) + "," + n(in.y()) + "," + n(out.x()) + "," + n(out.y());
    }
    return parts.join(';');
}

QVector<QPointF> smoothHandles(const QVector<QPointF> &pts)
{
    // The Catmull-Rom curve path() draws: segment i's controls are
    // p1 + (p2 - p0) / 6 and p2 - (p3 - p1) / 6.
    const int n = int(pts.size());
    QVector<QPointF> out;
    out.reserve(2 * n);
    for (int i = 0; i < n; ++i) {
        const QPointF tangent = (pts[(i + 1) % n] - pts[(i - 1 + n) % n]) / 6.0;
        out.append(-tangent);
        out.append(tangent);
    }
    return out;
}

namespace {
QPointF cubicAt(QPointF a, QPointF b, QPointF c, QPointF d, double t)
{
    const double u = 1 - t;
    return a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t);
}
}

Split splitSegment(const QVector<QPointF> &pts, const QVector<QPointF> &handles, int i, double t)
{
    const int n = int(pts.size());
    Split s;
    if (n < 2 || handles.size() != 2 * n) {
        s.point = n ? pts[i % n] : QPointF();
        return s;
    }
    const int j = (i + 1) % n;
    const QPointF p0 = pts[i], p1 = pts[i] + handles[2 * i + 1], p2 = pts[j] + handles[2 * j], p3 = pts[j];
    // de Casteljau.
    const QPointF a = p0 + (p1 - p0) * t, b = p1 + (p2 - p1) * t, c = p2 + (p3 - p2) * t;
    const QPointF d = a + (b - a) * t, e = b + (c - b) * t;
    const QPointF m = d + (e - d) * t;
    s.point = m;
    s.in = d - m;
    s.out = e - m;
    s.prevOut = a - p0;
    s.nextIn = c - p3;
    return s;
}

void nearestOnPath(const QVector<QPointF> &pts, const QVector<QPointF> &handles, QPointF p, QSizeF scale, int *segment, double *t)
{
    const int n = int(pts.size());
    *segment = 0;
    *t = 0.5;
    double best = 1e300;
    const bool curved = handles.size() == 2 * n;
    const auto px = [&](QPointF q) { return QPointF(q.x() * scale.width(), q.y() * scale.height()); };
    const QPointF target = px(p);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        const QPointF a = pts[i], d = pts[j];
        const QPointF b = curved ? a + handles[2 * i + 1] : a, c = curved ? d + handles[2 * j] : d;
        // Coarse samples, then a finer look around the best.
        double localT = 0, localBest = 1e300;
        for (int k = 0; k <= 32; ++k) {
            const double u = k / 32.0;
            const QPointF q = px(cubicAt(a, b, c, d, u)) - target;
            const double dist = QPointF::dotProduct(q, q);
            if (dist < localBest) { localBest = dist; localT = u; }
        }
        for (int k = -8; k <= 8; ++k) {
            const double u = std::clamp(localT + k / 256.0, 0.0, 1.0);
            const QPointF q = px(cubicAt(a, b, c, d, u)) - target;
            const double dist = QPointF::dotProduct(q, q);
            if (dist < localBest) { localBest = dist; localT = u; }
        }
        if (localBest < best) {
            best = localBest;
            *segment = i;
            *t = localT;
        }
    }
}

QVector<QPointF> defaultPoints()
{
    return {QPointF(-0.5, -0.5), QPointF(0.5, -0.5), QPointF(0.5, 0.5), QPointF(-0.5, 0.5)};
}

namespace {
// The outline grown (positive) or shrunk by `by` with round joins.
QPainterPath offset(const QPainterPath &path, double by)
{
    if (std::abs(by) < 0.01 || path.isEmpty())
        return path;
    QPainterPathStroker stroker;
    stroker.setWidth(2 * std::abs(by));
    stroker.setJoinStyle(Qt::RoundJoin);
    const QPainterPath edge = stroker.createStroke(path);
    QPainterPath out = by > 0 ? path.united(edge) : path.subtracted(edge);
    out.setFillRule(Qt::WindingFill);
    return out;
}
}

QPainterPath path(int shape, const QRectF &box, double rotation, double expansion, const QVector<QPointF> &given,
                  const QVector<QPointF> &handles, double roundness)
{
    QPainterPath out;
    if (shape == Ellipse || shape == Rectangle) {
        const QRectF grown = box.adjusted(-expansion, -expansion, expansion, expansion);
        const double r = std::min({std::max(roundness, 0.0), std::abs(grown.width()) / 2, std::abs(grown.height()) / 2});
        if (shape == Ellipse)
            out.addEllipse(grown);
        else if (r > 0.01)
            out.addRoundedRect(grown, r, r);
        else
            out.addRect(grown);
    } else if (shape == Polygon || shape == Bezier) {
        const QVector<QPointF> rel = given.size() >= 3 ? given : defaultPoints();
        QVector<QPointF> pts;
        for (const QPointF &p : rel)
            pts.append(QPointF(box.center().x() + p.x() * box.width(), box.center().y() + p.y() * box.height()));
        if (given.size() >= 3 && handles.size() == 2 * given.size()) {
            // Pen handles: each segment its own cubic, corners where both
            // handles are zero.
            const int n = int(pts.size());
            const auto scaled = [&](QPointF h) { return QPointF(h.x() * box.width(), h.y() * box.height()); };
            out.moveTo(pts[0]);
            for (int i = 0; i < n; ++i) {
                const int j = (i + 1) % n;
                const QPointF c1 = pts[i] + scaled(handles[2 * i + 1]), c2 = pts[j] + scaled(handles[2 * j]);
                if (c1 == pts[i] && c2 == pts[j])
                    out.lineTo(pts[j]);
                else
                    out.cubicTo(c1, c2, pts[j]);
            }
            out.closeSubpath();
        } else if (shape == Polygon) {
            out.addPolygon(QPolygonF(pts));
            out.closeSubpath();
        } else {
            // A smooth closed curve through every point (Catmull-Rom as
            // cubic Beziers).
            const int n = int(pts.size());
            out.moveTo(pts[0]);
            for (int i = 0; i < n; ++i) {
                const QPointF p0 = pts[(i - 1 + n) % n], p1 = pts[i], p2 = pts[(i + 1) % n], p3 = pts[(i + 2) % n];
                out.cubicTo(p1 + (p2 - p0) / 6.0, p2 - (p3 - p1) / 6.0, p2);
            }
            out.closeSubpath();
        }
        out.setFillRule(Qt::WindingFill);
        if (roundness > 0.01) {
            // Rounded Corners: shrink then grow by the radius rounds the
            // outward corners, grow then shrink the inward ones; edges
            // and curves away from corners stay where they were.
            const QRectF b = out.boundingRect();
            const double r = std::min(roundness, std::min(b.width(), b.height()) / 2 - 0.5);
            if (r > 0.01) {
                QPainterPath opened = offset(offset(out, -r), r);
                if (!opened.isEmpty())
                    out = offset(offset(opened, r), -r);
            }
        }
        out = offset(out, expansion);
    }
    if (rotation != 0 && !out.isEmpty())
        out = QTransform().translate(box.center().x(), box.center().y()).rotate(rotation).translate(-box.center().x(), -box.center().y()).map(out);
    return out;
}

namespace {
// Three box blurs make a close Gaussian; `radius` in pixels. Only `area`
// changes: the caller makes it hold every lit pixel plus three radii, so
// the result is the same as over the whole picture.
void blur(QImage &image, double radius, QRect area)
{
    const int r = int(std::round(radius / 1.7));
    area &= image.rect();
    if (r < 1 || area.isEmpty())
        return;
    const int left = area.left(), top = area.top(), w = area.width(), h = area.height();
    // One detach, then raw rows: scanLine() per pixel was most of the time.
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    // Keep the horizontal result separate so both passes stream along
    // rows. Each vertical worker owns adjacent columns and their sums.
    const int diameter = 2 * r + 1;
    QByteArray scratch(qsizetype(w) * h, Qt::Uninitialized);
    auto *temp = reinterpret_cast<uchar *>(scratch.data());
    for (int pass = 0; pass < 3; ++pass) {
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                const uchar *row = bits + (top + y) * stride + left;
                uchar *out = temp + qsizetype(y) * w;
                int sum = (r + 1) * row[0];
                for (int x = 1; x <= r; ++x)
                    sum += row[std::min(x, w - 1)];
                for (int x = 0; x < w; ++x) {
                    out[x] = uchar(sum / diameter);
                    sum += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
                }
            }
        });
        constexpr int tile = 128;
        parallelFor((w + tile - 1) / tile, qint64(w) * h, [&](int first, int last) {
            for (int block = first; block < last; ++block) {
                const int x = block * tile, count = std::min(tile, w - x);
                int sums[tile];
                for (int i = 0; i < count; ++i)
                    sums[i] = (r + 1) * temp[x + i];
                for (int y = 1; y <= r; ++y) {
                    const uchar *row = temp + qsizetype(std::min(y, h - 1)) * w + x;
                    for (int i = 0; i < count; ++i)
                        sums[i] += row[i];
                }
                for (int y = 0; y < h; ++y) {
                    const uchar *enter = temp + qsizetype(std::min(y + r + 1, h - 1)) * w + x;
                    const uchar *leave = temp + qsizetype(std::max(y - r, 0)) * w + x;
                    uchar *out = bits + (top + y) * stride + left + x;
                    for (int i = 0; i < count; ++i) {
                        out[i] = uchar(sums[i] / diameter);
                        sums[i] += enter[i] - leave[i];
                    }
                }
            }
        });
    }
}
}

QImage coverage(int shape, const QRectF &box, double rotation, double expansion, double feather, const QVector<QPointF> &points,
                QSizeF layerSize, QSize size, const QVector<QPointF> &handles, double roundness)
{
    QImage out(size.expandedTo(QSize(1, 1)), QImage::Format_Grayscale8);
    out.fill(0);
    if (layerSize.isEmpty())
        return out;
    const double sx = size.width() / layerSize.width(), sy = size.height() / layerSize.height();
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(sx, sy);
    const QPainterPath shapePath = path(shape, box, rotation, expansion, points, handles, roundness);
    painter.fillPath(shapePath, Qt::white);
    painter.end();
    // The blur spreads at most three box radii past the lit pixels.
    const double radius = feather * std::min(sx, sy);
    const int reach = 3 * int(std::round(radius / 1.7)) + 3;
    const QRectF lit = QTransform::fromScale(sx, sy).mapRect(shapePath.boundingRect());
    blur(out, radius, lit.toAlignedRect().adjusted(-reach, -reach, reach, reach));
    return out;
}

}

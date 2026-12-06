#include "typewriterfx.h"

#include <QCoreApplication>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <list>

namespace typewriterfx {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// A pixel counts as ink from this alpha up (premultiplied ARGB32).
constexpr int kInk = 12;

struct Found { qint64 key = 0; int join = 0; QSize size; QVector<QRect> boxes; };
struct Shown { qint64 key = 0; QString look; QImage image; };

QMutex cacheLock;
std::list<Found> &foundCache() { static std::list<Found> c; return c; }
std::list<Shown> &shownCache() { static std::list<Shown> c; return c; }

}

QVector<EffectDef> effectDefs()
{
    EffectDef def;
    def.type = "typewriterFx";
    def.name = tr("Typewriter");
    def.category = "Video Effects/Transform";
    def.params = {{"speed", tr("Characters per Second"), 12, 0.1, 200, 0.5, 1, ""},
                  {"start", tr("Start"), 0, 0, 3600, 0.05, 2, " s"},
                  {"mode", tr("Timing"), 0, 0, 1, 1, 0, "", {tr("Speed"), tr("Progress")}, false},
                  {"progress", tr("Progress"), 100, 0, 100, 0.5, 1, " %"},
                  {"join", tr("Join Gaps Under"), 1, 0, 40, 1, 0, " px"},
                  {"cursor", tr("Cursor"), 0, 0, 1, 1, 0, "", {}, false},
                  {"reverse", tr("Type Out at the End"), 0, 0, 1, 1, 0, "", {}, false}};
    def.strings = {{"cursorColor", tr("Cursor Color"), "#ffffff", "color"}};
    return {def};
}

bool handles(const QString &type) { return type == QLatin1String("typewriterFx"); }

QVector<QRect> characters(const QImage &source, int join)
{
    QVector<QRect> out;
    if (source.isNull())
        return out;
    const QImage image = source.format() == QImage::Format_ARGB32_Premultiplied || source.format() == QImage::Format_ARGB32
                         ? source : source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = image.width(), h = image.height();
    auto ink = [&](int x, int y) { return qAlpha(reinterpret_cast<const QRgb *>(image.constScanLine(y))[x]) >= kInk; };
    // Lines: runs of rows with any ink.
    QVector<char> rowInk(h, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < w; ++x)
            if (qAlpha(row[x]) >= kInk) {
                rowInk[y] = 1;
                break;
            }
    }
    // Bands of inked rows; a thin band close to a taller one (an accent,
    // the dot of an i, an underline) belongs to that line.
    QVector<QPair<int, int>> bands;
    for (int y = 0; y < h;) {
        if (!rowInk[y]) {
            ++y;
            continue;
        }
        int end = y;
        while (end < h && rowInk[end])
            ++end;
        bands.append({y, end});
        y = end;
    }
    for (bool merged = true; merged;) {
        merged = false;
        for (int i = 0; i + 1 < bands.size(); ++i) {
            const int a = bands[i].second - bands[i].first, b = bands[i + 1].second - bands[i + 1].first;
            const int gap = bands[i + 1].first - bands[i].second;
            if (std::min(a, b) * 2 < std::max(a, b) && gap * 2 < std::max(a, b)) {
                bands[i].second = bands[i + 1].second;
                bands.remove(i + 1);
                merged = true;
                break;
            }
        }
    }
    QVector<char> colInk(w);
    for (const auto &[y0, y1] : bands) {
        // Characters: runs of ink columns in the line, small gaps joined.
        std::fill(colInk.begin(), colInk.end(), 0);
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x)
                if (!colInk[x] && ink(x, y))
                    colInk[x] = 1;
        for (int x0 = 0; x0 < w;) {
            if (!colInk[x0]) {
                ++x0;
                continue;
            }
            int x1 = x0;
            for (;;) {
                while (x1 < w && colInk[x1])
                    ++x1;
                int gap = x1;
                while (gap < w && !colInk[gap])
                    ++gap;
                if (gap < w && gap - x1 < join)
                    x1 = gap;
                else
                    break;
            }
            out.append(QRect(QPoint(x0, y0), QPoint(x1 - 1, y1 - 1)));
            x0 = x1;
        }
    }
    return out;
}

int shownCount(const Effect &effect, double time, double seconds, double clipSeconds, int total)
{
    double count;
    if (effect.param("mode", time) >= 0.5) {
        // Progress, keyframed: the pace is the keyframes'.
        count = std::floor(total * effect.param("progress", time) / 100 + 1e-9);
    } else {
        const double speed = std::max(0.1, effect.param("speed", time));
        count = std::floor((seconds - effect.param("start", time)) * speed + 1e-9);
        // Typed out again at the end: the last characters go first, so the
        // line is empty on the clip's last frame.
        if (effect.param("reverse", time) >= 0.5)
            count = std::min(count, std::floor((clipSeconds - seconds) * speed + 1e-9));
    }
    return std::clamp(int(count), 0, total);
}

QImage reveal(const QImage &image, const Effect &effect, double time, double seconds, double clipSeconds)
{
    if (image.isNull())
        return image;
    const int join = std::max(0, int(effect.param("join", time)));
    const qint64 key = image.cacheKey();
    QVector<QRect> boxes;
    {
        QMutexLocker lock(&cacheLock);
        auto &found = foundCache();
        const auto hit = std::find_if(found.begin(), found.end(), [&](const Found &f) { return f.key == key && f.join == join && f.size == image.size(); });
        if (hit != found.end()) {
            found.splice(found.begin(), found, hit);
            boxes = found.front().boxes;
        }
    }
    if (boxes.isEmpty()) {
        boxes = characters(image, join);
        QMutexLocker lock(&cacheLock);
        auto &found = foundCache();
        found.push_front({key, join, image.size(), boxes});
        while (found.size() > 8)
            found.pop_back();
    }
    if (boxes.isEmpty())
        return image;
    const int count = shownCount(effect, time, seconds, clipSeconds, int(boxes.size()));
    const bool cursor = effect.param("cursor", time) >= 0.5 && std::fmod(std::max(0.0, seconds), 1.0) < 0.5;
    if (count >= boxes.size() && !cursor)
        return image;
    const QString cursorColor = effect.strings.value("cursorColor", "#ffffff").toString();
    const QString look = QString::number(count) + (cursor ? "|" + cursorColor : QString());
    {
        QMutexLocker lock(&cacheLock);
        auto &shown = shownCache();
        const auto hit = std::find_if(shown.begin(), shown.end(), [&](const Shown &s) { return s.key == key && s.look == look; });
        if (hit != shown.end()) {
            shown.splice(shown.begin(), shown, hit);
            return shown.front().image;
        }
    }
    const QImage source = image.format() == QImage::Format_ARGB32_Premultiplied ? image
                                                                                 : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage out(image.size(), QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(image.devicePixelRatio());
    out.fill(Qt::transparent);
    // A character keeps the whole height of its line, so descenders and
    // accents come with it: its box's rows copied straight across.
    const QRect bounds = out.rect();
    for (int i = 0; i < count; ++i) {
        const QRect r = boxes[i] & bounds;
        for (int y = r.top(); y <= r.bottom(); ++y)
            memcpy(reinterpret_cast<QRgb *>(out.scanLine(y)) + r.left(), reinterpret_cast<const QRgb *>(source.constScanLine(y)) + r.left(),
                   size_t(r.width()) * sizeof(QRgb));
    }
    QPainter painter(&out);
    if (cursor) {
        // A bar the line's height just after the last character shown (or
        // before the first, when none is yet).
        const QRect &at = boxes[std::min(count, int(boxes.size()) - 1)];
        const int barW = std::max(2, at.height() / 12);
        const int x = count == 0 ? at.left() - barW * 2 : boxes[count - 1].right() + barW;
        const int line = count == 0 ? 0 : count - 1;
        painter.fillRect(QRect(x, boxes[line].top(), barW, boxes[line].height()), QColor(cursorColor));
    }
    painter.end();
    QMutexLocker lock(&cacheLock);
    auto &shown = shownCache();
    shown.push_front({key, look, out});
    // A few revealed frames at most (about 8 MB each at 1080p).
    while (shown.size() > 4)
        shown.pop_back();
    return out;
}

}

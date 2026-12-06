#include "textpath.h"

#include "effects.h"
#include "shapelayer.h"

#include <QCoreApplication>
#include <QMutex>
#include <QCache>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QHash>
#include <QRawFont>
#include <QTextLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>
#include <tuple>
#include <numeric>
#include <random>

namespace textpath {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("TextAnimator", text); }

// One line's glyphs from its shaped layout: x along the line from its
// start, the character each came from. Outlines fetched once per glyph id
// (the font engine builds one again on every call; a line repeats letters).
struct LineGlyph {
    QPainterPath outline;
    double x = 0, advance = 0;
    int character = 0; // in the line
};

QVector<LineGlyph> shapeLineUncached(const QString &line, const QFont &font, double *width)
{
    QVector<LineGlyph> out;
    *width = 0;
    if (line.isEmpty())
        return out;
    QTextLayout layout(line, font);
    layout.beginLayout();
    QTextLine tl = layout.createLine();
    if (!tl.isValid()) {
        layout.endLayout();
        return out;
    }
    tl.setLineWidth(1e7);
    layout.endLayout();
    *width = tl.naturalTextWidth();
    const double ascent = tl.ascent();
    const auto runs = layout.glyphRuns(-1, -1, QTextLayout::GlyphRunRetrievalFlags(QTextLayout::RetrieveGlyphIndexes
                                                                                    | QTextLayout::RetrieveGlyphPositions
                                                                                    | QTextLayout::RetrieveStringIndexes));
    // Each glyph's character. A line in one font has it from the run;
    // across fonts (an emoji font as the fallback family takes the spaces)
    // Qt 6.9 numbers the later glyphs 0, so it comes from where the glyph
    // sits between the line's cursor positions instead.
    // Character spans sorted by their left edge, searched per glyph.
    QVector<std::pair<double, int>> spans;
    if (runs.size() > 1) {
        spans.reserve(line.size());
        double from = tl.cursorToX(0);
        for (int c = 0; c < line.size(); ++c) {
            const double to = tl.cursorToX(c + 1);
            if (from != to)
                spans.append({std::min(from, to), c});
            from = to;
        }
        std::sort(spans.begin(), spans.end());
    }
    const auto characterAt = [&](double x) {
        auto it = std::upper_bound(spans.begin(), spans.end(), std::pair<double, int>(x + 0.01, INT_MAX));
        return it == spans.begin() ? 0 : std::prev(it)->second;
    };
    for (const QGlyphRun &run : runs) {
        const QRawFont raw = run.rawFont();
        const QVector<quint32> indexes = run.glyphIndexes();
        const QVector<QPointF> positions = run.positions();
        const QList<qsizetype> chars = run.stringIndexes();
        const QVector<QPointF> advances = raw.advancesForGlyphIndexes(indexes);
        QHash<quint32, QPainterPath> outlines;
        for (int k = 0; k < indexes.size(); ++k) {
            auto found = outlines.find(indexes[k]);
            if (found == outlines.end())
                found = outlines.insert(indexes[k], raw.pathForGlyph(indexes[k]));
            LineGlyph g;
            g.outline = found->translated(0, positions[k].y() - ascent);
            g.x = positions[k].x();
            g.advance = k < advances.size() ? advances[k].x() : 0;
            g.character = !spans.isEmpty() ? characterAt(g.x) : k < chars.size() ? int(chars[k]) : 0;
            out.append(g);
        }
    }
    std::sort(out.begin(), out.end(), [](const LineGlyph &a, const LineGlyph &b) { return a.x < b.x; });
    return out;
}

// Shaped lines by font and text: animated text lays out the same lines
// every frame, and shaping is most of its cost (4 ms for a 2,000
// character line). Up to 50,000 glyphs (their outlines are shared with the
// glyph cache, so a few MB); frames render on several threads.
struct ShapedLine {
    QVector<LineGlyph> glyphs;
    double width = 0;
};

QVector<LineGlyph> shapeLine(const QString &line, const QFont &font, double *width)
{
    static QMutex mutex;
    static QCache<QString, ShapedLine> cache(50000);
    // The key: everything that shapes it (QFont::key leaves out kerning
    // and the OpenType features).
    QString key = font.key() + QChar(0x1f) + font.families().join(QChar(0x1e)) + QChar(font.kerning() ? 'k' : '-');
    for (const QFont::Tag &tag : font.featureTags())
        key += tag.toString() + QString::number(font.featureValue(tag));
    key += QChar(0x1f) + line;
    {
        QMutexLocker lock(&mutex);
        if (const ShapedLine *hit = cache.object(key)) {
            *width = hit->width;
            return hit->glyphs;
        }
    }
    auto *shaped = new ShapedLine;
    shaped->glyphs = shapeLineUncached(line, font, &shaped->width);
    *width = shaped->width;
    QVector<LineGlyph> out = shaped->glyphs;
    QMutexLocker lock(&mutex);
    cache.insert(key, shaped, qMax(1, int(out.size())));
    return out;
}

// Word and character numbering over all lines (lines joined by '\n').
struct Numbering {
    QVector<int> lineStart; // first character of each line
    QVector<int> wordOf;    // per character of the joined text
};

Numbering number(const QStringList &lines)
{
    Numbering n;
    int at = 0, word = -1;
    bool inWord = false;
    for (const QString &line : lines) {
        n.lineStart.append(at);
        for (const QChar c : line) {
            const bool space = c.isSpace();
            if (!space && !inWord)
                ++word;
            inWord = !space;
            n.wordOf.append(std::max(0, word));
        }
        inWord = false;
        n.wordOf.append(std::max(0, word)); // the '\n'
        at += int(line.size()) + 1;
    }
    return n;
}

double shaped(int shape, double u)
{
    switch (shape) {
    case 1: return u;
    case 2: return 1 - u;
    case 3: return 1 - std::abs(2 * u - 1);
    case 4: return std::sqrt(std::max(0.0, 1 - (2 * u - 1) * (2 * u - 1)));
    case 5: return 0.5 - 0.5 * std::cos(2 * M_PI * u);
    default: return 1;
    }
}

}

QPainterPath guide(const QString &kind, double width, double height)
{
    const double w = std::max(1.0, width), h = std::max(1.0, height);
    QPainterPath path;
    if (kind == "Circle") {
        // Qt's angles run counterclockwise on screen; from the bottom (270)
        // a negative sweep goes clockwise, up the left side to the top.
        const QRectF box(-w / 2, -h / 2, w, h);
        path.arcMoveTo(box, 270);
        path.arcTo(box, 270, -360);
    } else if (kind == "Arc") {
        // The top half of an ellipse whose ends sit on the box's bottom
        // corners and whose crown touches its top.
        const QRectF box(-w / 2, -h / 2, w, 2 * h);
        path.arcMoveTo(box, 180);
        path.arcTo(box, 180, -180);
    } else if (kind == "Wave") {
        const int steps = 128;
        for (int i = 0; i <= steps; ++i) {
            const double u = double(i) / steps;
            const QPointF p(-w / 2 + w * u, -h / 2 * std::sin(2 * M_PI * u));
            if (i == 0)
                path.moveTo(p);
            else
                path.lineTo(p);
        }
    }
    return path;
}

QVector<Glyph> onPath(const QPainterPath &guidePath, const QStringList &lines, const QFont &font, const Options &o)
{
    QVector<Glyph> out;
    const shapelayer::Walker walk(o.flip ? guidePath.toReversed() : guidePath);
    if (walk.length <= 1e-6)
        return out;
    const Numbering n = number(lines);
    const bool right = o.align == "Right" || o.align == "Justify Right";
    const bool center = o.align == "Center" || o.align == "Justify Center";
    for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        const QString &line = lines[lineIndex];
        double width = 0;
        const QVector<LineGlyph> glyphs = shapeLine(line, font, &width);
        const double start = o.offset * walk.length - (right ? width : center ? width / 2 : 0);
        // Above the guide by the shift; each later line a line lower.
        const double rise = o.shift - lineIndex * o.lineHeight;
        for (const LineGlyph &lg : glyphs) {
            double d = start + lg.x + lg.advance / 2;
            if (walk.closed)
                d -= std::floor(d / walk.length) * walk.length;
            const QPointF at = walk.pointAtDistance(d);
            const QPointF t = o.perpendicular ? walk.tangentAtDistance(d) : QPointF(1, 0);
            const QPointF up(t.y(), -t.x());
            Glyph g;
            g.outline = lg.outline;
            g.advance = lg.advance;
            // Glyph space -> layer space: the glyph's middle on the guide,
            // its x along the guide.
            g.place = QTransform::fromTranslate(-lg.advance / 2, 0)
                      * QTransform(t.x(), t.y(), -t.y(), t.x(), at.x() + up.x() * rise, at.y() + up.y() * rise);
            g.character = n.lineStart[lineIndex] + lg.character;
            g.word = n.wordOf.value(g.character);
            g.line = lineIndex;
            g.space = lg.character < line.size() && line.at(lg.character).isSpace();
            out.append(g);
        }
    }
    return out;
}

QVector<Glyph> straight(const QStringList &lines, const QFont &font, const QString &align, double width, double lineHeight,
                        double firstBaseline)
{
    QVector<Glyph> out;
    const Numbering n = number(lines);
    const bool justify = align.startsWith("Justify");
    const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                            : justify ? "Left" : align;
    for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        const QString &line = lines[lineIndex];
        double lineWidth = 0;
        const QVector<LineGlyph> glyphs = shapeLine(line, font, &lineWidth);
        const bool lastLine = lineIndex == lines.size() - 1;
        const int spaces = int(std::count(line.begin(), line.end(), QChar(' ')));
        const bool spread = justify && spaces > 0 && (!lastLine || align == "Justify All");
        const double x0 = -width / 2 + (spread || lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
        const double baseline = firstBaseline + lineIndex * lineHeight;
        // Spread lines put each word where the plain layer does: words
        // measured alone, the room left shared between them. Glyphs keep
        // their place inside their word. A character's word is the number
        // of spaces before it.
        QVector<int> spacesBefore(line.size() + 1, 0);
        for (int c = 0; c < line.size(); ++c)
            spacesBefore[c + 1] = spacesBefore[c] + (line.at(c) == ' ');
        QVector<double> wordAt, wordFrom;
        if (spread) {
            const QFontMetricsF metrics(font);
            const QStringList words = line.split(' ');
            double wordsWidth = 0;
            for (const QString &word : words)
                wordsWidth += metrics.horizontalAdvance(word);
            const double gap = (width - wordsWidth) / qMax(1, int(words.size()) - 1);
            double x = 0;
            for (const QString &word : words) {
                wordAt.append(x);
                x += metrics.horizontalAdvance(word) + gap;
            }
            // Where each word starts in the shaped line.
            wordFrom.fill(-1, words.size());
            for (const LineGlyph &lg : glyphs) {
                const int c = std::clamp(lg.character, 0, int(line.size()));
                const int w = std::min(spacesBefore[c], int(words.size()) - 1);
                if (c < line.size() && line.at(c) != ' ' && (wordFrom[w] < 0 || lg.x < wordFrom[w]))
                    wordFrom[w] = lg.x;
            }
        }
        for (const LineGlyph &lg : glyphs) {
            double x = x0 + lg.x;
            if (spread) {
                const int c = std::clamp(lg.character, 0, int(line.size()));
                const int w = std::min(spacesBefore[c], int(wordAt.size()) - 1);
                x = x0 + wordAt[w] + (wordFrom[w] >= 0 ? lg.x - wordFrom[w] : 0);
            }
            Glyph g;
            g.outline = lg.outline;
            g.advance = lg.advance;
            g.place = QTransform::fromTranslate(x, baseline);
            g.character = n.lineStart[lineIndex] + lg.character;
            g.word = n.wordOf.value(g.character);
            g.line = lineIndex;
            g.space = lg.character < line.size() && line.at(lg.character).isSpace();
            out.append(g);
        }
    }
    return out;
}

Animator Animator::read(const Effect &e, double time)
{
    Animator a;
    a.on = e.param("animOn", time) >= 0.5;
    if (!a.on)
        return a;
    a.by = std::clamp(int(std::lround(e.param("animBy", time))), 0, 3);
    a.shape = std::clamp(int(std::lround(e.param("animShape", time))), 0, 5);
    a.start = e.param("animStart", time) / 100;
    a.end = e.param("animEnd", time) / 100;
    a.offset = e.param("animOffset", time) / 100;
    a.amount = e.param("animAmount", time) / 100;
    a.random = e.param("animRandom", time) >= 0.5;
    a.seed = int(std::lround(e.param("animSeed", time)));
    a.x = e.param("animX", time);
    a.y = e.param("animY", time);
    a.scale = e.param("animScale", time) / 100;
    a.rotation = e.param("animRotation", time);
    a.opacity = std::clamp(e.param("animOpacity", time) / 100, 0.0, 1.0);
    a.tracking = e.param("animTracking", time);
    a.blur = std::max(0.0, e.param("animBlur", time));
    a.scramble = e.param("animScramble", time) >= 0.5;
    a.frame = int(std::floor(time));
    a.fillOn = e.param("animFillOn", time) >= 0.5;
    a.fill = QColor(e.strings.value("animFillColor", "#ffcc00").toString());
    return a;
}

double Animator::selection(int index, int count) const
{
    if (count <= 0)
        return 0;
    double lo = std::min(start, end) + offset, hi = std::max(start, end) + offset;
    const double a = double(index) / count, b = double(index + 1) / count;
    double s = 0;
    if (shape == 0) {
        // Square: how much of the unit the range covers, so a range edge
        // moving through a unit fades it in rather than snapping.
        s = std::max(0.0, std::min(b, hi) - std::max(a, lo)) * count;
    } else {
        // Ramps hold past the range as After Effects' do: Ramp Up stays
        // fully selected after the end, Ramp Down before the start. That is
        // what lets a soft edge sweep through and leave the text done.
        const double c = (a + b) / 2;
        if (c < lo)
            s = shape == 2 ? 1 : 0;
        else if (c > hi)
            s = shape == 1 ? 1 : 0;
        else
            s = hi - lo > 1e-9 ? shaped(shape, (c - lo) / (hi - lo)) : (shape == 2 ? 0 : 1);
    }
    return std::clamp(s, 0.0, 1.0) * std::clamp(amount, -1.0, 1.0);
}

QPainterPath compose(const QVector<Glyph> &glyphs, const Animator &animator, bool fauxItalic, const QColor &baseFill,
                     QVector<Part> *parts)
{
    QPainterPath all;
    const QTransform slant = fauxItalic ? QTransform().shear(-0.21, 0) : QTransform();
    if (!animator.on) {
        for (const Glyph &g : glyphs)
            if (!g.outline.isEmpty())
                all.addPath((slant * g.place).map(g.outline));
        if (parts)
            *parts = {Part{all, 1, QColor()}};
        return all;
    }
    // The units, in reading order; their order shuffled when asked (a fixed
    // seed, so every frame agrees).
    QVector<int> unitOf(glyphs.size(), 0);
    int count = 0;
    {
        int last = INT_MIN;
        for (int i = 0; i < glyphs.size(); ++i) {
            const Glyph &g = glyphs[i];
            const int key = animator.by == 3 ? g.line : animator.by == 2 ? g.word : g.character;
            if (animator.by == 1 && g.space) {
                unitOf[i] = -1;
                continue;
            }
            if (key != last) {
                ++count;
                last = key;
            }
            unitOf[i] = count - 1;
        }
    }
    QVector<int> order(count);
    std::iota(order.begin(), order.end(), 0);
    if (animator.random) {
        std::mt19937 rng(uint32_t(animator.seed) * 2654435761u + 17);
        std::shuffle(order.begin(), order.end(), rng);
    }
    QVector<double> selected(count);
    for (int u = 0; u < count; ++u)
        selected[u] = animator.selection(order[u], count);
    // Each unit turns and scales about its own middle: the middle of its
    // glyphs' advances, a third of an em above the baseline.
    QVector<QPointF> middle(count);
    {
        QVector<QPointF> sum(count);
        QVector<int> n(count, 0);
        for (int i = 0; i < glyphs.size(); ++i) {
            if (unitOf[i] < 0)
                continue;
            const Glyph &g = glyphs[i];
            const double em = g.outline.isEmpty() ? 0 : std::max(1.0, -g.outline.boundingRect().top());
            sum[unitOf[i]] += g.place.map(QPointF(g.advance / 2, -em * 0.4));
            ++n[unitOf[i]];
        }
        for (int u = 0; u < count; ++u)
            middle[u] = n[u] ? sum[u] / n[u] : QPointF();
    }
    // The letters a scramble draws from.
    QVector<int> letters;
    if (animator.scramble)
        for (int i = 0; i < glyphs.size(); ++i)
            if (!glyphs[i].space && !glyphs[i].outline.isEmpty())
                letters.append(i);
    // Tracking pushes every glyph after a selected one along its line.
    // Groups: (opacity step, fill mix step, blur step) -> outline.
    std::map<std::tuple<int, int, int>, QPainterPath> groups;
    double pushed = 0;
    int line = -1;
    for (int i = 0; i < glyphs.size(); ++i) {
        const Glyph &g = glyphs[i];
        if (g.line != line) {
            line = g.line;
            pushed = 0;
        }
        const double s = unitOf[i] < 0 ? 0 : selected[unitOf[i]];
        const QPointF along = g.place.map(QPointF(1, 0)) - g.place.map(QPointF(0, 0));
        const QPointF shift = along * pushed;
        pushed += animator.tracking * s;
        if (g.outline.isEmpty())
            continue;
        const QPointF m = middle[std::max(0, unitOf[i])] + shift;
        const double scale = 1 + (animator.scale - 1) * s;
        QTransform turn;
        turn.translate(m.x() + animator.x * s, m.y() + animator.y * s);
        turn.rotate(animator.rotation * s);
        turn.scale(scale, scale);
        turn.translate(-m.x(), -m.y());
        const QTransform full = slant * g.place * QTransform::fromTranslate(shift.x(), shift.y()) * turn;
        QPainterPath outline = g.outline;
        if (animator.scramble && s >= 0.5 && !letters.isEmpty()) {
            // Another letter of the text, picked afresh each frame, set
            // in the middle of this one's room.
            uint32_t h = uint32_t(i) * 2654435761u ^ uint32_t(animator.frame) * 40503u ^ uint32_t(animator.seed) * 97u;
            h ^= h >> 13;
            h *= 0x5bd1e995u;
            h ^= h >> 15;
            const Glyph &other = glyphs[letters[int(h % uint32_t(letters.size()))]];
            outline = other.outline.translated((g.advance - other.advance) / 2, 0);
        }
        const QPainterPath placed = full.map(outline);
        all.addPath(placed);
        if (parts) {
            const double opacity = std::clamp(1 + (animator.opacity - 1) * s, 0.0, 1.0);
            const int fillStep = animator.fillOn ? int(std::lround(std::clamp(std::abs(s), 0.0, 1.0) * 100)) : 0;
            // Blur in at most 8 levels: the renderer blurs one image per
            // level. Steps that coarse don't show while the edge moves.
            const double blurUnit = std::max(1.0, animator.blur / 8);
            const int blurLevel = int(std::lround(animator.blur * std::abs(s) / blurUnit));
            const int blurStep = int(std::lround(blurLevel * blurUnit));
            const int opacityStep = int(std::lround(opacity * 100));
            groups[{opacityStep, fillStep, blurStep}].addPath(placed);
        }
    }
    if (parts) {
        parts->clear();
        for (const auto &[key, path] : groups) {
            const auto [opacityStep, fillStep, blurStep] = key;
            if (opacityStep == 0)
                continue; // fully transparent: nothing to draw
            Part part{path, opacityStep / 100.0, QColor(), double(blurStep)};
            if (fillStep > 0) {
                const double t = fillStep / 100.0;
                const QColor a = baseFill, b = animator.fill;
                part.fill = QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                                             float(a.blueF() + (b.blueF() - a.blueF()) * t));
            }
            parts->append(part);
        }
    }
    return all;
}

QPainterPath place(const QPainterPath &guidePath, const QStringList &lines, const QFont &font, const Options &o, QRectF *box)
{
    const QPainterPath out = compose(onPath(guidePath, lines, font, o), Animator(), o.fauxItalic, QColor(), nullptr);
    if (box)
        *box = out.boundingRect();
    return out;
}

namespace {

struct Preset {
    const char *id;
    const char *name;
    const char *description;
    // Animator values (keys as in effects), and the range key: which
    // parameter is keyed, from what to what.
    std::vector<std::pair<const char *, double>> values;
    const char *keyed;
    double from, to;
};

const std::vector<Preset> &presetList()
{
    static const std::vector<Preset> list{
        {"typewriter", QT_TRANSLATE_NOOP("TextAnimator", "Typewriter"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters appear one at a time, left to right."),
         {{"animBy", 0}, {"animShape", 0}, {"animOpacity", 0}, {"animEnd", 100}, {"animOffset", 0}}, "animStart", 0, 100},
        {"fadeCharacters", QT_TRANSLATE_NOOP("TextAnimator", "Fade In by Character"),
         QT_TRANSLATE_NOOP("TextAnimator", "A soft fade sweeps across the characters."),
         {{"animBy", 0}, {"animShape", 1}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 40}}, "animOffset", -40, 100},
        {"fadeUpWords", QT_TRANSLATE_NOOP("TextAnimator", "Fade Up by Word"),
         QT_TRANSLATE_NOOP("TextAnimator", "Each word rises a little as it fades in."),
         {{"animBy", 2}, {"animShape", 1}, {"animOpacity", 0}, {"animY", 40}, {"animStart", 0}, {"animEnd", 50}}, "animOffset", -50, 100},
        {"popCharacters", QT_TRANSLATE_NOOP("TextAnimator", "Pop In"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters grow from nothing, one after another."),
         {{"animBy", 1}, {"animShape", 1}, {"animScale", 0}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 30}}, "animOffset", -30, 100},
        {"slideLeft", QT_TRANSLATE_NOOP("TextAnimator", "Slide In from Left"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters slide in from the left and fade up."),
         {{"animBy", 0}, {"animShape", 1}, {"animX", -120}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 50}}, "animOffset", -50, 100},
        {"dropLines", QT_TRANSLATE_NOOP("TextAnimator", "Drop In by Line"),
         QT_TRANSLATE_NOOP("TextAnimator", "Each line drops into place from above."),
         {{"animBy", 3}, {"animShape", 0}, {"animY", -80}, {"animOpacity", 0}, {"animEnd", 100}, {"animOffset", 0}}, "animStart", 0, 100},
        {"trackingIn", QT_TRANSLATE_NOOP("TextAnimator", "Tracking In"),
         QT_TRANSLATE_NOOP("TextAnimator", "Wide letter spacing closes up as the text fades in."),
         {{"animBy", 0}, {"animShape", 0}, {"animTracking", 40}, {"animOpacity", 0}, {"animStart", 0}, {"animOffset", 0}}, "animEnd", 100, 0},
        {"spinIn", QT_TRANSLATE_NOOP("TextAnimator", "Spin In"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters turn upright and fade in, one after another."),
         {{"animBy", 1}, {"animShape", 1}, {"animRotation", -90}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 40}}, "animOffset", -40, 100},
        {"randomFade", QT_TRANSLATE_NOOP("TextAnimator", "Random Fade"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters fade in in random order."),
         {{"animBy", 1}, {"animShape", 0}, {"animOpacity", 0}, {"animRandom", 1}, {"animEnd", 100}, {"animOffset", 0}}, "animStart", 0, 100},
        {"wave", QT_TRANSLATE_NOOP("TextAnimator", "Wave"),
         QT_TRANSLATE_NOOP("TextAnimator", "A hump runs through the text and lifts the characters as it passes."),
         {{"animBy", 0}, {"animShape", 5}, {"animY", -30}, {"animStart", 0}, {"animEnd", 30}}, "animOffset", -30, 100},
        {"cascade", QT_TRANSLATE_NOOP("TextAnimator", "Cascade"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters fall into place from above, one after another, tilting as they land."),
         {{"animBy", 1}, {"animShape", 1}, {"animY", -90}, {"animRotation", 25}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 25}},
         "animOffset", -25, 100},
        {"scramble", QT_TRANSLATE_NOOP("TextAnimator", "Scramble"),
         QT_TRANSLATE_NOOP("TextAnimator", "Letters flicker through the text's own characters, then settle, left to right."),
         {{"animBy", 1}, {"animShape", 0}, {"animScramble", 1}, {"animEnd", 100}, {"animOffset", 0}}, "animStart", 0, 100},
        {"blurIn", QT_TRANSLATE_NOOP("TextAnimator", "Blur In"),
         QT_TRANSLATE_NOOP("TextAnimator", "Characters come into focus as a soft edge sweeps across."),
         {{"animBy", 0}, {"animShape", 1}, {"animBlur", 24}, {"animOpacity", 0}, {"animStart", 0}, {"animEnd", 40}}, "animOffset", -40, 100},
        {"highlight", QT_TRANSLATE_NOOP("TextAnimator", "Highlight Sweep"),
         QT_TRANSLATE_NOOP("TextAnimator", "A color sweeps across the words and leaves them highlighted."),
         {{"animBy", 2}, {"animShape", 0}, {"animFillOn", 1}, {"animStart", 0}, {"animOffset", 0}}, "animEnd", 0, 100},
    };
    return list;
}

}

QVariantList presets()
{
    QVariantList out;
    for (const Preset &p : presetList())
        out.append(QVariantMap{{"id", QString::fromLatin1(p.id)},
                               {"name", QCoreApplication::translate("TextAnimator", p.name)},
                               {"description", QCoreApplication::translate("TextAnimator", p.description)}});
    return out;
}

bool applyPreset(Effect &e, const QString &id, double start, double duration)
{
    if (e.type != "text")
        return false;
    const auto it = std::find_if(presetList().begin(), presetList().end(), [&](const Preset &p) { return id == QLatin1String(p.id); });
    if (it == presetList().end())
        return false;
    // A clean animator: every value back to its default, then the preset's.
    if (const EffectDef *def = effects::find("text"))
        for (const ParamDef &p : def->params)
            if (QString(p.key).startsWith("anim"))
                e.params[p.key] = Param{p.defaultValue, {}};
    e.params["animOn"] = Param{1, {}};
    for (const auto &[key, value] : it->values)
        e.params[QString::fromLatin1(key)] = Param{value, {}};
    Param keyed{it->from, {}};
    Keyframe a, b;
    a.time = start;
    a.value = it->from;
    b.time = start + std::max(1.0, duration);
    b.value = it->to;
    a.interpolation = b.interpolation = 0;
    keyed.keys = {a, b};
    e.params[QString::fromLatin1(it->keyed)] = keyed;
    return true;
}

}

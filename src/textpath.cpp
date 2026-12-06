#include "textpath.h"

#include "shapelayer.h"

#include <QGlyphRun>
#include <QHash>
#include <QRawFont>
#include <QTextLayout>
#include <QTransform>

#include <cmath>

namespace textpath {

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

QPainterPath place(const QPainterPath &guidePath, const QStringList &lines, const QFont &font, const Options &o, QRectF *box)
{
    QPainterPath out;
    const shapelayer::Walker walk(o.flip ? guidePath.toReversed() : guidePath);
    if (walk.length <= 1e-6) {
        if (box)
            *box = QRectF();
        return out;
    }
    const QTransform slant = o.fauxItalic ? QTransform().shear(-0.21, 0) : QTransform();
    for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        const QString &line = lines[lineIndex];
        if (line.isEmpty())
            continue;
        QTextLayout layout(line, font);
        layout.beginLayout();
        QTextLine tl = layout.createLine();
        if (!tl.isValid()) {
            layout.endLayout();
            continue;
        }
        tl.setLineWidth(1e7);
        layout.endLayout();
        const double width = tl.naturalTextWidth(), ascent = tl.ascent();
        const double anchor = o.offset * walk.length;
        const bool right = o.align == "Right" || o.align == "Justify Right";
        const bool center = o.align == "Center" || o.align == "Justify Center";
        const double start = anchor - (right ? width : center ? width / 2 : 0);
        // Above the guide by the shift; each later line a line lower.
        const double rise = o.shift - lineIndex * o.lineHeight;
        for (const QGlyphRun &run : layout.glyphRuns()) {
            const QRawFont raw = run.rawFont();
            const QVector<quint32> indexes = run.glyphIndexes();
            const QVector<QPointF> positions = run.positions();
            const QVector<QPointF> advances = raw.advancesForGlyphIndexes(indexes);
            // Each glyph's outline fetched once per run: the font engine
            // builds it again on every call, and a line repeats its letters.
            QHash<quint32, QPainterPath> outlines;
            for (int k = 0; k < indexes.size(); ++k) {
                auto found = outlines.find(indexes[k]);
                if (found == outlines.end())
                    found = outlines.insert(indexes[k], raw.pathForGlyph(indexes[k]));
                const QPainterPath &glyph = *found;
                if (glyph.isEmpty())
                    continue; // a space: its room is in the positions
                const double advance = k < advances.size() ? advances[k].x() : 0;
                double d = start + positions[k].x() + advance / 2;
                if (walk.closed)
                    d -= std::floor(d / walk.length) * walk.length;
                const QPointF at = walk.pointAtDistance(d);
                const QPointF t = o.perpendicular ? walk.tangentAtDistance(d) : QPointF(1, 0);
                const QPointF up(t.y(), -t.x());
                // Glyph space: its baseline origin, x along the guide.
                const QTransform place(t.x(), t.y(), -t.y(), t.x(), at.x() + up.x() * rise, at.y() + up.y() * rise);
                const QTransform local = QTransform::fromTranslate(-advance / 2, positions[k].y() - ascent);
                out.addPath((slant * local * place).map(glyph));
            }
        }
    }
    if (box)
        *box = out.boundingRect();
    return out;
}

}

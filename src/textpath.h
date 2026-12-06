#pragma once

#include <QFont>
#include <QPainterPath>
#include <QStringList>

// Text on a path (A1 81): a text layer's characters set along a guide
// instead of a straight baseline, as After Effects' Path Options do.
//
// The guide is a Circle, an Arc or a Wave the size of the layer's Path
// Width x Height, or the outline of another Shape layer in the graphic (a
// Pen path drawn there). Each glyph sits on the guide at its own distance
// along it, turned to follow it (Perpendicular), and the line is placed by
// the layer's alignment around Path Offset (0..100 % of the guide). Lines
// after the first stack inward, a line height apart. Flip runs the guide
// backwards, which puts the text on its other side.
//
// The glyphs come from the text's shaped layout (QTextLayout), so kerning,
// ligatures, letter spacing and right-to-left runs are what a straight line
// would show.
namespace textpath {

// The built-in guides, centered on 0,0. Circle starts at the bottom and
// runs clockwise (50 % is the top); Arc spans the top half of the box from
// left to right; Wave is one period of a sine across the width.
QPainterPath guide(const QString &kind, double width, double height);

struct Options {
    QString align = "Center";  // Left, Center, Right (Justify* as Left)
    double offset = 0.5;       // where the alignment point sits, 0..1 of the guide
    bool flip = false;
    bool perpendicular = true; // turn each glyph with the guide
    double shift = 0;          // baseline distance above the guide
    double lineHeight = 0;     // between stacked lines
    bool fauxItalic = false;
};

// The text's outline set along `guide`. `box` (when given) gets the area
// the glyphs cover.
QPainterPath place(const QPainterPath &guide, const QStringList &lines, const QFont &font, const Options &options,
                   QRectF *box = nullptr);

}

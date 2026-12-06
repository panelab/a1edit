#pragma once

#include <QColor>
#include <QFont>
#include <QPainterPath>
#include <QStringList>
#include <QTransform>
#include <QVariantList>
#include <QVector>

struct Effect;

// Text set glyph by glyph: on a path (A1 81) and under text animators (A1
// 79/80). Both start from the text's shaped layout (QTextLayout), so
// kerning, ligatures, tracking and right-to-left runs are what a plain line
// shows, and both end in compose(), which turns each glyph by its animator
// and groups the result by opacity and fill for the renderer.
//
// Text on a path: the guide is a Circle, an Arc or a Wave the size of the
// layer's Path Width x Height, or the outline of another Shape layer in the
// graphic (a Pen path drawn there). Each glyph sits on the guide at its own
// distance along it, turned to follow it (Perpendicular), and the line is
// placed by the layer's alignment around Path Offset (0..100 % of the
// guide). Lines after the first stack inward, a line height apart. Flip
// runs the guide backwards, which puts the text on its other side.
//
// Text animator (After Effects' Range Selector): the text is cut into units
// (characters, characters without spaces, words or lines). Start, End and
// Offset pick a range of them, its Shape (Square, Ramp Up, Ramp Down,
// Triangle, Round, Smooth) says how strongly each unit inside is selected,
// and every selected unit takes the animator's Position, Scale, Rotation,
// Opacity, Blur, Tracking and Fill Color in proportion, or shows scrambled
// letters (Scramble). Animating the range (the
// presets key Start or Offset) makes text type on, fade up word by word,
// pop in, wave...
namespace textpath {

// The built-in guides, centered on 0,0. Circle starts at the bottom and
// runs clockwise (50 % is the top); Arc spans the top half of the box from
// left to right; Wave is one period of a sine across the width.
QPainterPath guide(const QString &kind, double width, double height);

// One glyph of the laid-out text.
struct Glyph {
    QPainterPath outline; // glyph space: origin on the baseline, at its left
    double advance = 0;
    QTransform place;     // glyph space -> layer space, before any animator
    int character = 0;    // index in the whole text (lines joined by '\n')
    int word = 0;         // index of its word in the whole text
    int line = 0;
    bool space = false;
};

struct Options {
    QString align = "Center";  // Left, Center, Right (Justify* as Left)
    double offset = 0.5;       // where the alignment point sits, 0..1 of the guide
    bool flip = false;
    bool perpendicular = true; // turn each glyph with the guide
    double shift = 0;          // baseline distance above the guide
    double lineHeight = 0;     // between stacked lines
    bool fauxItalic = false;
};

// The glyphs set along `guide`.
QVector<Glyph> onPath(const QPainterPath &guide, const QStringList &lines, const QFont &font, const Options &options);

// The glyphs on straight lines, laid out as the plain text layer lays them:
// the block `width` wide centered on 0,0, lines `lineHeight` apart, the
// first baseline at `firstBaseline`, aligned (justified lines spread their
// spaces to the width; the last line follows its own alignment unless
// Justify All).
QVector<Glyph> straight(const QStringList &lines, const QFont &font, const QString &align, double width, double lineHeight,
                        double firstBaseline);

// A text layer's animator, read at a moment; `on` false without one.
struct Animator {
    bool on = false;
    int by = 0;          // 0 characters, 1 characters excluding spaces, 2 words, 3 lines
    int shape = 0;       // 0 square, 1 ramp up, 2 ramp down, 3 triangle, 4 round, 5 smooth
    double start = 0, end = 1, offset = 0, amount = 1;
    bool random = false;
    int seed = 0;
    double x = 0, y = 0, scale = 1, rotation = 0, opacity = 1, tracking = 0, blur = 0;
    bool fillOn = false;
    bool scramble = false; // selected characters show other letters of the text, new ones each frame
    int frame = 0;         // the moment's whole frame, for the scramble
    QColor fill;
    static Animator read(const Effect &e, double time);
    // How strongly unit `index` of `count` is selected, 0..1.
    double selection(int index, int count) const;
};

// One piece of a layer for the renderer: glyphs that share an opacity and
// a fill. `fill` invalid: the layer's own fill.
struct Part {
    QPainterPath path;
    double opacity = 1;
    QColor fill;
    double blur = 0; // in layer units
};

// The glyphs drawn: each turned by the animator (when on) about its unit's
// middle, faux italic slanted, and grouped into parts. Returns all of it as
// one path (for boxes and hit tests).
QPainterPath compose(const QVector<Glyph> &glyphs, const Animator &animator, bool fauxItalic, const QColor &baseFill,
                     QVector<Part> *parts);

// The text's outline set along `guide` (onPath + compose, no animator).
// `box` (when given) gets the area the glyphs cover.
QPainterPath place(const QPainterPath &guide, const QStringList &lines, const QFont &font, const Options &options,
                   QRectF *box = nullptr);

// Text animator presets: {id, name, description}. applyPreset() writes the
// preset's animator values into the text layer `e` and keys its range from
// `start` over `duration`, both in key time (the clip's source frames).
// False for an unknown id or a layer that isn't text.
QVariantList presets();
bool applyPreset(Effect &e, const QString &id, double start, double duration);

}

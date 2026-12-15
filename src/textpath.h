#pragma once
#include <QColor>
#include <QFont>
#include <QPainterPath>
#include <QStringList>
#include <QTransform>
#include <QVariantList>
#include <QVector>
struct Effect;
namespace textpath {
QPainterPath guide(const QString &kind, double width, double height);
struct Glyph {
    QPainterPath outline;
    double advance = 0;
    QTransform place;
    int character = 0;
    int word = 0;
    int line = 0;
    bool space = false;
};
struct Options {
    QString align = "Center";
    double offset = 0.5;
    bool flip = false;
    bool perpendicular = true;
    double shift = 0;
    double lineHeight = 0;
    bool fauxItalic = false;
};
QVector<Glyph> onPath(const QPainterPath &guide, const QStringList &lines, const QFont &font, const Options &options);
QVector<Glyph> straight(const QStringList &lines, const QFont &font, const QString &align, double width, double lineHeight, double firstBaseline);
struct Animator {
    bool on = false;
    int by = 0;
    int shape = 0;
    double start = 0, end = 1, offset = 0, amount = 1;
    bool random = false;
    int seed = 0;
    double x = 0, y = 0, scale = 1, rotation = 0, opacity = 1, tracking = 0, blur = 0;
    bool fillOn = false;
    bool scramble = false;
    int frame = 0;
    QColor fill;
    static Animator read(const Effect &e, double time);
    double selection(int index, int count) const;
};
struct Part {
    QPainterPath path;
    double opacity = 1;
    QColor fill;
    double blur = 0;
};
QPainterPath compose(const QVector<Glyph> &glyphs, const Animator &animator, bool fauxItalic, const QColor &baseFill, QVector<Part> *parts);
QPainterPath place(const QPainterPath &guide, const QStringList &lines, const QFont &font, const Options &options, QRectF *box = nullptr);
QVariantList presets();
bool applyPreset(Effect &e, const QString &id, double start, double duration);
}

#pragma once

#include "effects.h"

#include <QImage>
#include <QRect>
#include <QVector>

// Typewriter (Video Effects > Transform): reveals a picture one character
// at a time, the characters found from its alpha alone, so it works on a
// title, a logo or any still with transparency, not only on text this app
// typed. Lines are rows of alpha with clear rows between them; characters
// are runs of alpha columns inside a line with a clear gap between them.
namespace typewriterfx {

QVector<EffectDef> effectDefs();
bool handles(const QString &type);

// The characters of `image` in reading order (lines top to bottom, each
// left to right), in its pixels. `join`: gaps narrower than this many
// pixels don't split (so a kerned pair can stay one character).
QVector<QRect> characters(const QImage &image, int join = 1);

// How many characters show `seconds` into the clip (`clipSeconds` long)
// of `total`.
int shownCount(const Effect &effect, double time, double seconds, double clipSeconds, int total);

// `image` with only the first `count` characters left (and, with the
// cursor on, a bar after the last one). Cached: the characters per
// picture and the last few revealed images, so a still picture costs a
// lookup per frame and a mask only when the count changes.
QImage reveal(const QImage &image, const Effect &effect, double time, double seconds, double clipSeconds);

}

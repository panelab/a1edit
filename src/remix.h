#pragma once

#include <QString>
#include <QVector>

// Essential Sound's Remix: a piece of music made shorter or longer by
// jumping, once, from one moment to another that sounds like it, so the
// music carries on without a seam. The search compares the sound around
// every pair of moments the right distance apart (a coarse spectrum and
// loudness every 50 ms over a few seconds) and favors jumps on a beat.
namespace remix {

struct Jump {
    double from = -1; // seconds into the media where the first part ends
    double to = -1;   // where the second part picks up
    double score = 0; // how alike the two sides sound, 0..1
    bool valid() const { return from >= 0; }
};

// The best jump in the media between `in` and `in + duration` seconds that
// makes it `target` seconds long: `to - from` is `duration - target`, so a
// shorter target skips ahead and a longer one jumps back.
Jump find(const QString &path, double in, double duration, double target);

// Essential Sound > Duration > Customize: `segments` (1-4) is how many
// jumps share the change, so more segments means shorter pieces between
// cuts; `variation` (0 the best) picks a different first jump among the
// ranked ones, as Premiere offers alternative remixes.
struct Options {
    int segments = 1;
    int variation = 0;
};
// The jumps, in playing order, that make the music `target` seconds long:
// play from `in` to jumps[0].from, then from jumps[0].to to jumps[1].from,
// and so on to the end. Empty when no plan fits. `variations` gets how many
// distinct first jumps there were to choose from (at most 5).
QVector<Jump> plan(const QString &path, double in, double duration, double target, const Options &options, int *variations = nullptr);

}

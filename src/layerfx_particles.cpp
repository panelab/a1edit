#include "layerfx.h"

#include "effects.h"
#include "expressions.h"
#include "timelinestate.h"
#include "parallel.h"

#include <QColor>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

// Particles (Video Effects > Generate). Nothing carries over from one frame
// to the next: every particle is a slot that is born again and again, once
// per lifetime, at a phase of its own (or all together, in a burst). Where
// it was born, how it moves and how it looks come from a hash of the seed,
// the slot and which birth it is on, so any frame can be drawn on its own
// (scrubbing, export, both renderers) and always comes out the same.
// Positions are in frame heights with the origin top-left; the picture is
// drawn here on the CPU, and the GPU only lays it over the layer
// (layerfx.frag, kind 33). Shapes and sprites are drawn from pictures made
// once (a stamp per shape and size, a set of halvings per sprite file) and
// shared by every frame, never worked out per particle.

namespace layerfx {

namespace {

enum Type { Snow, Rain, Sparks, Dust, Bokeh, Custom };

// How each type moves and looks at the effect's defaults.
struct Nature {
    float density;        // particles per frame height squared at Birth Rate 100%
    float radius;         // frame heights
    float speed;          // frame heights per second
    float heading;        // degrees clockwise from straight up
    float spread;         // degrees across
    float gravity;        // frame heights per second squared, down
    float wind;           // how much of the wind it follows
    float drag;           // per second: how fast a spark's burst slows
    float life;           // seconds
    float softness;       // 0 a hard edge, 1 soft all the way to the middle
    float sway, swayY;    // side to side drift (frame heights), and how much of it is up and down
    float swayRate;       // cycles per second
    float twinkle;        // how much its brightness flickers
    float streak;         // seconds of travel smeared into one frame
    int group;            // particles born together at one point (a burst of sparks)
    float opacity;
    float r, g, b;
    bool light;           // adds like light (sparks, bokeh) instead of covering (snow, rain, dust)
};

constexpr Nature kNature[6] = {
    // Snow: soft flakes falling slowly, swaying side to side; the bigger
    // (nearer) ones fall faster.
    {150, 0.0045f, 0.10f, 180, 20, 0, 1.0f, 0, 16, 0.55f, 0.02f, 0.25f, 0.3f, 0, 0.015f, 1, 0.95f, 1, 1, 1, false},
    // Rain: thin fast streaks, slightly slanted.
    {130, 0.0007f, 2.4f, 188, 3, 0, 0.35f, 0, 1.4f, 0.25f, 0, 0, 0, 0, 0.03f, 1, 0.55f, 0.80f, 0.86f, 0.96f, false},
    // Sparks: bursts thrown up and out, pulled back down, cooling from white
    // through orange to red as they die.
    {140, 0.0013f, 0.85f, 0, 80, 1.0f, 0.4f, 1.4f, 1.3f, 0.1f, 0, 0, 0, 0.35f, 0.04f, 20, 1, 1, 0.55f, 0.16f, true},
    // Dust: tiny motes floating and wandering, catching the light (so they
    // add like light, with a little halo).
    {90, 0.0022f, 0.012f, 0, 360, -0.002f, 1.0f, 0, 7, 0.6f, 0.02f, 1, 0.12f, 0.5f, 0, 1, 0.9f, 1, 0.93f, 0.8f, true},
    // Bokeh: big soft out-of-focus discs of light, drifting.
    {6, 0.05f, 0.012f, 0, 360, 0, 0.3f, 0, 9, 0.25f, 0.012f, 1, 0.06f, 0.15f, 0, 1, 0.5f, 1, 0.82f, 0.55f, true},
    // Custom: plain soft dots falling, to shape with the controls.
    {80, 0.004f, 0.2f, 180, 30, 0, 1.0f, 0, 5, 0.3f, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, false},
};

constexpr float kTau = 6.28318530718f;

struct P2 {
    float x = 0, y = 0;
};
inline P2 operator+(P2 a, P2 b) { return {a.x + b.x, a.y + b.y}; }
inline P2 operator-(P2 a, P2 b) { return {a.x - b.x, a.y - b.y}; }
inline P2 operator*(P2 a, float s) { return {a.x * s, a.y * s}; }

inline float clamp01(float x) { return std::min(std::max(x, 0.0f), 1.0f); }
inline float smooth(float a, float b, float x)
{
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}

// A 32-bit integer mix (lowbias32): the same numbers on every machine.
inline quint32 mix32(quint32 h)
{
    h ^= h >> 16;
    h *= 0x7feb352dU;
    h ^= h >> 15;
    h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

// A stream of numbers in [0, 1) for one particle's birth.
struct Dice {
    quint32 state;
    Dice(quint32 seed, quint32 slot, quint32 birth, quint32 salt)
        : state(mix32(seed * 0x9e3779b1U ^ mix32(slot * 0x85ebca77U ^ mix32(birth * 0xc2b2ae3dU ^ salt))))
    {
    }
    float operator()()
    {
        state = mix32(state + 0x9e3779b9U);
        return float(state >> 8) * (1.0f / 16777216.0f);
    }
};

// A saturated color around the hue wheel, for Color Random.
void hue(float h, float rgb[3])
{
    for (int i = 0; i < 3; ++i) {
        const float k = std::fmod(h * 6 + (i == 0 ? 0.0f : i == 1 ? 4.0f : 2.0f), 6.0f);
        rgb[i] = 1 - clamp01(std::min(k, 4 - k));
    }
}


// One particle as it will be drawn: a round dot or streak, a shape from its
// stamp or a picture, with the box of pixels it may touch. A frame's
// particles are noted first, in the order they are born, then drawn.
struct Mark {
    enum Kind : quint8 { Round, Shaped, Picture } kind = Round;
    bool light = false, tinted = false;
    int x0 = 0, x1 = -1, y0 = 0, y1 = -1; // the box, inclusive, inside the frame
    P2 a, b;                              // a streak's tail and head; anything else is at b
    float radius = 0, soft = 0, alpha = 0, rim = 0, halo = 0, haloRadius = 0, cosA = 1, sinA = 0;
    float rgb[3] = {0, 0, 0};
    const void *picture = nullptr; // the Stamp or SpriteSet
};

// Accumulates particles in floats, premultiplied, in 32 x 32 tiles made
// only where something is drawn: a 4K frame of floats is 133 MB to clear
// and convert, and most of a frame of snow or sparks is empty. The tiles
// live in a buffer the thread keeps from frame to frame, so drawing
// allocates nothing once it has warmed up. Each pixel sees the same sums
// in the same order as on a whole-frame canvas, so the picture is the same
// to the bit.
struct Canvas {
    static constexpr int kTile = 32, kTileFloats = kTile * kTile * 4;
    struct Scratch {
        std::vector<int> tileAt;   // per tile, where it is in the store (in tiles), or -1
        std::vector<float> store;  // the tiles drawn on
        std::vector<Mark> marks;   // the frame's particles, in the order they are born
        std::vector<int> binEnd;   // per tile, where its marks end in `binned`
        std::vector<int> binned;   // mark numbers tile by tile, each tile's in the order they are born
        std::vector<int> busy;     // the tiles with marks
    };
    int w, h, tilesX, tilesY, used = 0;
    Scratch &scratch;

    static Scratch &threadScratch()
    {
        thread_local Scratch s;
        return s;
    }

    Canvas(int width, int height)
        : w(width), h(height), tilesX((width + kTile - 1) / kTile), tilesY((height + kTile - 1) / kTile),
          scratch(threadScratch())
    {
        scratch.tileAt.assign(size_t(tilesX) * tilesY, -1);
        scratch.marks.clear();
    }
    ~Canvas()
    {
        // A huge frame full of particles once shouldn't keep its tiles (or
        // its lists of what lands on them) for good: past 64 MB a buffer
        // goes back.
        auto giveBack = [](auto &buffer) {
            if (buffer.capacity() * sizeof(buffer[0]) > (64u << 20)) {
                buffer.clear();
                buffer.shrink_to_fit();
            }
        };
        giveBack(scratch.store);
        giveBack(scratch.binned);
        giveBack(scratch.marks);
    }

    // A tile, made (and cleared, unless whoever draws it clears it) the
    // first time it is drawn on.
    float *tile(int tx, int ty, bool clear = true)
    {
        int &slot = scratch.tileAt[size_t(ty) * tilesX + tx];
        if (slot < 0) {
            slot = used++;
            const size_t need = size_t(used) * kTileFloats;
            if (scratch.store.size() < need)
                scratch.store.resize(std::max(need, scratch.store.size() * 3 / 2));
            if (clear)
                std::fill_n(scratch.store.data() + size_t(slot) * kTileFloats, kTileFloats, 0.0f);
        }
        return scratch.store.data() + size_t(slot) * kTileFloats;
    }

    // Calls f(x, y, pixel) for every pixel of the mark's box inside one tile.
    template <class F> static void each(const Mark &m, float *t, int tx, int ty, F &&f)
    {
        const int ya = std::max(m.y0, ty * kTile), yb = std::min(m.y1, ty * kTile + kTile - 1);
        const int xa = std::max(m.x0, tx * kTile), xb = std::min(m.x1, tx * kTile + kTile - 1);
        for (int y = ya; y <= yb; ++y) {
            float *row = t + size_t(y - ty * kTile) * kTile * 4;
            for (int x = xa; x <= xb; ++x)
                f(x, y, row + (x - tx * kTile) * 4);
        }
    }

    // Lays one premultiplied color (rgb already times its coverage `a`)
    // over a pixel, scaled by k: added like light, or covering.
    static void put(float *p, float r, float g, float b, float a, bool light)
    {
        if (light) {
            p[0] += r;
            p[1] += g;
            p[2] += b;
            p[3] += a - p[3] * a;
        } else {
            p[0] = r + p[0] * (1 - a);
            p[1] = g + p[1] * (1 - a);
            p[2] = b + p[2] * (1 - a);
            p[3] = a + p[3] * (1 - a);
        }
    }

    // A round dot (a == b) or a streak from a (faint tail) to b (bright
    // head), `radius` pixels thick, its edge soft over `soft` of the
    // radius. `rim` brightens the edge (bokeh); `halo` adds a wide faint
    // glow `haloRadius` pixels across (sparks).
    void round(P2 a, P2 b, float radius, float soft, const float rgb[3], float alpha, bool light, float rim, float halo,
               float haloRadius)
    {
        const float reach = std::max(radius + 1, halo > 0 ? haloRadius * 3 : 0.0f);
        Mark m;
        m.x0 = std::max(0, int(std::floor(std::min(a.x, b.x) - reach)));
        m.x1 = std::min(w - 1, int(std::ceil(std::max(a.x, b.x) + reach)));
        m.y0 = std::max(0, int(std::floor(std::min(a.y, b.y) - reach)));
        m.y1 = std::min(h - 1, int(std::ceil(std::max(a.y, b.y) + reach)));
        if (m.x0 > m.x1 || m.y0 > m.y1)
            return;
        m.a = a;
        m.b = b;
        m.radius = radius;
        m.soft = soft;
        std::copy_n(rgb, 3, m.rgb);
        m.alpha = alpha;
        m.light = light;
        m.rim = rim;
        m.halo = halo;
        m.haloRadius = haloRadius;
        scratch.marks.push_back(m);
    }

    // The box a particle `radius` pixels round covers at `at`, inside the
    // frame; false when it is all outside (the particle is skipped).
    bool box(P2 at, float rx, float ry, Mark *m) const
    {
        m->x0 = std::max(0, int(std::floor(at.x - rx - 1)));
        m->x1 = std::min(w - 1, int(std::ceil(at.x + rx + 1)));
        m->y0 = std::max(0, int(std::floor(at.y - ry - 1)));
        m->y1 = std::min(h - 1, int(std::ceil(at.y + ry + 1)));
        return m->x0 <= m->x1 && m->y0 <= m->y1;
    }

    // Draws the marks: one after another over all their tiles when there is
    // little to draw, else sorted onto the tiles they touch and the tiles
    // drawn across the cores. Either way every pixel takes its particles in
    // the order they were born, so the sums (and the picture) are the same
    // to the bit.
    template <class Draw> void drawMarks(Draw &&draw)
    {
        const std::vector<Mark> &marks = scratch.marks;
        qint64 work = 0, refs = 0;
        for (const Mark &m : marks) {
            work += qint64(m.x1 - m.x0 + 1) * (m.y1 - m.y0 + 1);
            refs += qint64(m.x1 / kTile - m.x0 / kTile + 1) * (m.y1 / kTile - m.y0 / kTile + 1);
        }
        // Past 16 million tile entries (64 MB of lists) the lists would cost
        // more than they save.
        if (work < 200000 || refs > (16 << 20) || QThread::idealThreadCount() <= 1) {
            for (const Mark &m : marks)
                for (int ty = m.y0 / kTile; ty <= m.y1 / kTile; ++ty)
                    for (int tx = m.x0 / kTile; tx <= m.x1 / kTile; ++tx)
                        draw(m, tile(tx, ty), tx, ty);
            return;
        }
        std::vector<int> &end = scratch.binEnd, &binned = scratch.binned, &busy = scratch.busy;
        const int tiles = tilesX * tilesY;
        end.assign(size_t(tiles), 0);
        for (const Mark &m : marks)
            for (int ty = m.y0 / kTile; ty <= m.y1 / kTile; ++ty)
                for (int tx = m.x0 / kTile; tx <= m.x1 / kTile; ++tx)
                    ++end[size_t(ty) * tilesX + tx];
        // Each tile's count becomes where its list starts; filling the lists
        // moves it on to where the list ends.
        busy.clear();
        int at = 0;
        for (int i = 0; i < tiles; ++i) {
            const int n = end[size_t(i)];
            end[size_t(i)] = at;
            at += n;
            if (n > 0) {
                busy.push_back(i);
                // Made here, so the store stays put while the threads draw;
                // each is cleared by the thread drawing it.
                tile(i % tilesX, i / tilesX, false);
            }
        }
        binned.resize(size_t(refs));
        for (int k = 0; k < int(marks.size()); ++k) {
            const Mark &m = marks[size_t(k)];
            for (int ty = m.y0 / kTile; ty <= m.y1 / kTile; ++ty)
                for (int tx = m.x0 / kTile; tx <= m.x1 / kTile; ++tx)
                    binned[size_t(end[size_t(ty) * tilesX + tx]++)] = k;
        }
        parallelFor(int(busy.size()), work, [&](int first, int last) {
            for (int k = first; k < last; ++k) {
                const int i = busy[size_t(k)], tx = i % tilesX, ty = i / tilesX;
                float *t = scratch.store.data() + size_t(scratch.tileAt[size_t(i)]) * kTileFloats;
                std::fill_n(t, kTileFloats, 0.0f);
                for (int j = i > 0 ? end[size_t(i) - 1] : 0; j < end[size_t(i)]; ++j)
                    draw(marks[size_t(binned[size_t(j)])], t, tx, ty);
            }
        });
    }

    // A round mark's pixels inside one tile.
    static void drawRound(const Mark &m, float *pixels, int tx, int ty)
    {
        const P2 a = m.a, b = m.b;
        const float radius = m.radius, soft = m.soft, alpha = m.alpha, rim = m.rim, halo = m.halo, haloRadius = m.haloRadius;
        const float *rgb = m.rgb;
        const bool light = m.light;
        const P2 ab = b - a;
        const float length2 = ab.x * ab.x + ab.y * ab.y;
        const bool streak = length2 > 0.25f;
        const float inner = radius * (1 - soft) - 0.5f, outer = radius + 0.5f;
        const int ya = std::max(m.y0, ty * kTile), yb = std::min(m.y1, ty * kTile + kTile - 1);
        const int xa = std::max(m.x0, tx * kTile), xb = std::min(m.x1, tx * kTile + kTile - 1);
        // Without a halo nothing is drawn `outer` or further from the line
        // (its cover there is exactly 0), so a streak's rows are walked only
        // near the line, a pixel to spare each side: a long slanted streak
        // of rain otherwise walks a box mostly empty.
        const bool narrow = streak && halo <= 0;
        const float near = outer + 1;
        for (int y = ya; y <= yb; ++y) {
            int x0 = xa, x1 = xb;
            if (narrow) {
                // The part of the line within `near` of this row, widened by `near`.
                const float qy = y + 0.5f;
                float lo, hi;
                if (std::abs(ab.y) < 1e-6f) {
                    if (std::abs(qy - a.y) > near)
                        continue;
                    lo = std::min(a.x, b.x);
                    hi = std::max(a.x, b.x);
                } else {
                    float s0 = (qy - near - a.y) / ab.y, s1 = (qy + near - a.y) / ab.y;
                    if (s0 > s1)
                        std::swap(s0, s1);
                    s0 = std::max(s0, 0.0f);
                    s1 = std::min(s1, 1.0f);
                    if (s0 > s1)
                        continue;
                    lo = std::min(a.x + ab.x * s0, a.x + ab.x * s1);
                    hi = std::max(a.x + ab.x * s0, a.x + ab.x * s1);
                }
                x0 = std::max(x0, int(std::floor(lo - near)));
                x1 = std::min(x1, int(std::ceil(hi + near)));
            }
            if (x0 > x1)
                continue;
            // A row in three passes, each pixel's arithmetic written as it
            // always was (so the same bits): where it falls along the line
            // and how far off it is, the halo's glow, then the coverage laid
            // on. The first two have no branches and run several pixels at
            // a time.
            const int n = x1 - x0 + 1;
            float along[kTile], dist[kTile], glow[kTile];
            for (int i = 0; i < n; ++i) {
                const P2 q{(x0 + i) + 0.5f, y + 0.5f};
                const P2 aq = q - a;
                const float t = streak ? clamp01((aq.x * ab.x + aq.y * ab.y) / length2) : 1.0f;
                const P2 d = aq - ab * t;
                along[i] = t;
                dist[i] = std::sqrt(d.x * d.x + d.y * d.y);
            }
            if (halo > 0)
                for (int i = 0; i < n; ++i)
                    glow[i] = std::exp(-0.5f * dist[i] * dist[i] / (haloRadius * haloRadius));
            float *p = pixels + size_t(y - ty * kTile) * kTile * 4 + (x0 - tx * kTile) * 4;
            for (int i = 0; i < n; ++i, p += 4) {
                // At `outer` or further the edge's smoothstep is exactly 1.
                float cover = dist[i] >= outer ? 0.0f : 1 - smooth(inner, outer, dist[i]);
                if (rim > 0)
                    cover *= 1 - rim + rim * smooth(radius * 0.5f, radius * 0.95f, dist[i]);
                if (streak)
                    cover *= 0.2f + 0.8f * along[i];
                if (halo > 0)
                    cover += halo * glow[i];
                const float k = clamp01(cover * alpha);
                if (k <= 0)
                    continue;
                if (light) {
                    p[0] += rgb[0] * k;
                    p[1] += rgb[1] * k;
                    p[2] += rgb[2] * k;
                    p[3] += k - p[3] * k;
                } else {
                    p[0] = rgb[0] * k + p[0] * (1 - k);
                    p[1] = rgb[1] * k + p[1] * (1 - k);
                    p[2] = rgb[2] * k + p[2] * (1 - k);
                    p[3] = k + p[3] * (1 - k);
                }
            }
        }
    }

    QImage image()
    {
        QImage out(w, h, QImage::Format_RGBA8888_Premultiplied);
        if (out.isNull())
            return out;
        // Rows apart across the cores: a 4K frame is 8 million pixels to
        // convert (and the new picture's memory to touch for the first time).
        uchar *bits = out.bits();
        const qsizetype stride = out.bytesPerLine();
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                uchar *line = bits + y * stride;
                const int ty = y / kTile;
                for (int tx = 0; tx < tilesX; ++tx) {
                    const int xa = tx * kTile, n = std::min(kTile, w - xa);
                    uchar *d = line + xa * 4;
                    const int slot = scratch.tileAt[size_t(ty) * tilesX + tx];
                    if (slot < 0) {
                        std::memset(d, 0, size_t(n) * 4);
                        continue;
                    }
                    const float *s = scratch.store.data() + size_t(slot) * kTileFloats + size_t(y - ty * kTile) * kTile * 4;
                    for (int x = 0; x < n; ++x, d += 4, s += 4) {
                        const float r = clamp01(s[0]), g = clamp01(s[1]), b = clamp01(s[2]);
                        // Added light can outshine its coverage; it stays a valid
                        // premultiplied pixel by taking at least its brightest channel.
                        const float a = std::max({clamp01(s[3]), r, g, b});
                        d[0] = uchar(r * 255 + 0.5f);
                        d[1] = uchar(g * 255 + 0.5f);
                        d[2] = uchar(b * 255 + 0.5f);
                        d[3] = uchar(a * 255 + 0.5f);
                    }
                }
            }
        });
        return out;
    }
};

// ---- Shapes ------------------------------------------------------------------------

enum Emitter { WholeFrame, PointEmitter, LineEmitter, BoxEmitter, CircleEmitter, RingEmitter };
enum Shape { Dot, Square, Star, Ring, Triangle, Streak, Sprite };

// Signed distance (pixels, negative inside) to a shape `r` pixels round,
// pointing up, and how wide its soft edge may grow (the shape's own
// thickness, so a soft ring fades instead of filling in).
float shapeDistance(int shape, float x, float y, float r, float *softSpan)
{
    y = -y; // the formulas are written with y up
    switch (shape) {
    case Square: {
        const float s = 0.8f * r;
        const float qx = std::abs(x) - s, qy = std::abs(y) - s;
        *softSpan = s;
        return std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f))
               + std::min(std::max(qx, qy), 0.0f);
    }
    case Star: {
        // Five points, the inner corners at 45% of the outer.
        const float k1x = 0.809016994375f, k1y = -0.587785252292f, k2x = -k1x, k2y = k1y;
        x = std::abs(x);
        float d = std::max(k1x * x + k1y * y, 0.0f) * 2;
        x -= d * k1x;
        y -= d * k1y;
        d = std::max(k2x * x + k2y * y, 0.0f) * 2;
        x -= d * k2x;
        y -= d * k2y;
        x = std::abs(x);
        y -= r;
        const float bax = 0.45f * -k1y, bay = 0.45f * k1x - 1;
        const float t = std::clamp((x * bax + y * bay) / (bax * bax + bay * bay), 0.0f, r);
        const float ex = x - bax * t, ey = y - bay * t;
        *softSpan = 0.35f * r;
        return std::sqrt(ex * ex + ey * ey) * (y * bax - x * bay > 0 ? 1.0f : -1.0f);
    }
    case Ring:
        *softSpan = 0.2f * r;
        return std::abs(std::sqrt(x * x + y * y) - 0.78f * r) - 0.2f * r;
    case Triangle: {
        // Equilateral, its corners on the circle.
        const float k = std::sqrt(3.0f), s = 0.85f * r;
        x = std::abs(x) - s;
        y = y + s / k;
        if (x + k * y > 0) {
            const float nx = (x - k * y) / 2, ny = (-k * x - y) / 2;
            x = nx;
            y = ny;
        }
        x -= std::clamp(x, -2 * s, 0.0f);
        *softSpan = 0.4f * r;
        return -std::sqrt(x * x + y * y) * (y < 0 ? -1.0f : 1.0f);
    }
    default:
        *softSpan = r;
        return std::sqrt(x * x + y * y) - r;
    }
}

// A shape drawn once as a coverage picture, then stamped for every particle
// of about its size and softness (sampled between its pixels, scaled and
// turned), so the shape's geometry is worked out per stamp pixel, not per
// particle per pixel.
struct Stamp {
    int size = 0;       // pixels square
    float radius = 0;   // the shape's radius in stamp pixels
    std::vector<float> cover;

    float at(float u, float v) const
    {
        // u, v in stamp pixels, centers at whole numbers; nothing outside.
        if (!(u >= 0 && v >= 0 && u < size - 1 && v < size - 1))
            return 0;
        const int i = int(u), j = int(v);
        const float fu = u - i, fv = v - j;
        const float *p = cover.data() + size_t(j) * size + i;
        const float top = p[0] + (p[1] - p[0]) * fu, bottom = p[size] + (p[size + 1] - p[size]) * fu;
        return top + (bottom - top) * fv;
    }
};

// Sizes go in quarter-octave steps from half a pixel up to 256 pixels round
// (bigger particles stretch the largest), softness in sixteenths.
constexpr int kSizeSteps = 37, kSoftSteps = 17, kStampShapes = 4; // Square, Star, Ring, Triangle
constexpr int kStampKeys = kStampShapes * kSizeSteps * kSoftSteps;

int sizeStep(float radius)
{
    return std::clamp(int(std::lround(4 * std::log2(std::max(radius, 0.5f)))) + 4, 0, kSizeSteps - 1);
}

std::shared_ptr<const Stamp> makeStamp(int shape, int step, int softStep)
{
    auto stamp = std::make_shared<Stamp>();
    stamp->radius = std::exp2((step - 4) / 4.0f);
    stamp->size = 2 * int(std::ceil(stamp->radius)) + 4;
    stamp->cover.resize(size_t(stamp->size) * stamp->size);
    const float soft = softStep / float(kSoftSteps - 1), middle = (stamp->size - 1) / 2.0f;
    for (int j = 0; j < stamp->size; ++j)
        for (int i = 0; i < stamp->size; ++i) {
            float span = 0;
            const float d = shapeDistance(shape, i - middle, j - middle, stamp->radius, &span);
            stamp->cover[size_t(j) * stamp->size + i] = 1 - smooth(-soft * span - 0.5f, 0.5f, d);
        }
    return stamp;
}

// Stamps made by any frame, kept for the next ones: small (a 256-pixel one
// is a quarter of a megabyte), and dropped together past 16 MB.
std::shared_ptr<const Stamp> sharedStamp(int key)
{
    static std::mutex lock;
    static std::unordered_map<int, std::shared_ptr<const Stamp>> stamps;
    static size_t bytes = 0;
    std::lock_guard guard(lock);
    auto it = stamps.find(key);
    if (it != stamps.end())
        return it->second;
    const int softStep = key % kSoftSteps, step = key / kSoftSteps % kSizeSteps, shape = Square + key / kSoftSteps / kSizeSteps;
    auto stamp = makeStamp(shape, step, softStep);
    const size_t size = stamp->cover.size() * sizeof(float);
    if (bytes + size > (16u << 20)) {
        stamps.clear();
        bytes = 0;
    }
    bytes += size;
    stamps.emplace(key, stamp);
    return stamp;
}

// ---- Sprites -----------------------------------------------------------------------

// A picture as particles: decoded once, cut down to at most 512 pixels on
// its longer side, and halved again and again (each half the size of the
// one before), so a particle of any size reads a picture within twice its
// own size and never looks blocky or shimmers.
struct SpriteSet {
    std::vector<QImage> mips; // premultiplied RGBA8888 with a clear border, biggest first; none when unreadable
    size_t bytes = 0;
};

std::atomic<int> g_spriteDecodes{0};

std::shared_ptr<const SpriteSet> loadSprite(const QString &path)
{
    g_spriteDecodes.fetch_add(1, std::memory_order_relaxed);
    auto set = std::make_shared<SpriteSet>();
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        return set;
    if (std::max(image.width(), image.height()) > 512)
        image = image.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    while (!image.isNull()) {
        // Each kept with a clear pixel all round, so sampling across its
        // edge needs no checks and fades it out.
        QImage framed(image.width() + 2, image.height() + 2, QImage::Format_RGBA8888_Premultiplied);
        framed.fill(Qt::transparent);
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(framed.scanLine(y + 1) + 4, image.constScanLine(y), size_t(image.width()) * 4);
        set->bytes += size_t(framed.sizeInBytes());
        set->mips.push_back(framed);
        if (std::max(image.width(), image.height()) <= 2)
            break;
        image = image.scaled(std::max(1, image.width() / 2), std::max(1, image.height() / 2), Qt::IgnoreAspectRatio,
                             Qt::SmoothTransformation);
    }
    return set;
}

// Sprites by file, its size and when it last changed (an edited picture is
// read again), the least recently used dropped past 64 MB.
std::shared_ptr<const SpriteSet> sharedSprite(const QString &path)
{
    const QFileInfo info(path);
    const QString key = info.absoluteFilePath() + '|' + QString::number(info.size()) + '|'
                        + QString::number(info.lastModified().toMSecsSinceEpoch());
    struct Entry {
        std::shared_ptr<const SpriteSet> set;
        quint64 used = 0;
    };
    static std::mutex lock;
    static QHash<QString, Entry> sprites;
    static quint64 clock = 0;
    {
        std::lock_guard guard(lock);
        auto it = sprites.find(key);
        if (it != sprites.end()) {
            it->used = ++clock;
            return it->set;
        }
    }
    // Decoded outside the lock: another sprite (or the same one, twice at
    // worst) can be found meanwhile.
    auto set = loadSprite(path);
    std::lock_guard guard(lock);
    size_t bytes = set->bytes;
    for (const Entry &e : sprites)
        bytes += e.set->bytes;
    while (bytes > (64u << 20) && !sprites.isEmpty()) {
        auto oldest = sprites.begin();
        for (auto it = sprites.begin(); it != sprites.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        bytes -= oldest->set->bytes;
        sprites.erase(oldest);
    }
    sprites.insert(key, Entry{set, ++clock});
    return set;
}

// The smallest picture of a sprite at least as big as a particle `radius`
// pixels round, and how many of its pixels make one of the frame's.
struct SpriteFit {
    const QImage *mip;
    int mw, mh; // inside the clear border
    float scale;
};
SpriteFit fitSprite(const SpriteSet &set, float radius)
{
    const float want = 2 * radius;
    size_t level = 0;
    while (level + 1 < set.mips.size()
           && std::max(set.mips[level + 1].width(), set.mips[level + 1].height()) - 2 >= want)
        ++level;
    const QImage &mip = set.mips[level];
    const int mw = mip.width() - 2, mh = mip.height() - 2;
    return {&mip, mw, mh, std::max(mw, mh) / want};
}

// One sprite particle: the picture's longer side 2 x `radius` pixels, turned
// by the angle (its cosine and sine), its colors times `tint` when tinting,
// at `alpha`.
void markSprite(Canvas &canvas, const SpriteSet &set, P2 at, float radius, float cosA, float sinA, const float *tint,
                float alpha, bool light)
{
    const SpriteFit fit = fitSprite(set, radius);
    // Only the box the turned picture covers.
    const float hw = fit.mw / fit.scale / 2, hh = fit.mh / fit.scale / 2;
    const float ac = std::abs(cosA), as = std::abs(sinA);
    Mark m;
    if (!canvas.box(at, ac * hw + as * hh, as * hw + ac * hh, &m))
        return;
    m.kind = Mark::Picture;
    m.picture = &set;
    m.b = at;
    m.radius = radius;
    m.cosA = cosA;
    m.sinA = sinA;
    m.tinted = tint != nullptr;
    if (tint)
        std::copy_n(tint, 3, m.rgb);
    m.alpha = alpha;
    m.light = light;
    canvas.scratch.marks.push_back(m);
}

void drawSprite(const Mark &m, float *t, int tx, int ty)
{
    const SpriteFit fit = fitSprite(*static_cast<const SpriteSet *>(m.picture), m.radius);
    const P2 at = m.b;
    const float cosA = m.cosA, sinA = m.sinA, scale = fit.scale, alpha = m.alpha;
    const float *tint = m.tinted ? m.rgb : nullptr;
    const bool light = m.light;
    const int mw = fit.mw, mh = fit.mh;
    const uchar *bits = fit.mip->constBits();
    const qsizetype stride = fit.mip->bytesPerLine();
    // Picture coordinates with the border: its first real pixel's middle at 1.
    const float cx = (mw - 1) / 2.0f + 1, cy = (mh - 1) / 2.0f + 1;
    const float k = alpha / 255.0f;
    const float kr = k * (tint ? tint[0] : 1), kg = k * (tint ? tint[1] : 1), kb = k * (tint ? tint[2] : 1);
    const float ux = cosA * scale, vx = -sinA * scale, uy = sinA * scale, vy = cosA * scale;
    Canvas::each(m, t, tx, ty, [&](int x, int y, float *p) {
        const float dx = x + 0.5f - at.x, dy = y + 0.5f - at.y;
        const float u = ux * dx + uy * dy + cx, v = vx * dx + vy * dy + cy;
        if (!(u >= 0 && v >= 0 && u < mw + 1 && v < mh + 1))
            return;
        const int i = int(u), j = int(v);
        const float fu = u - i, fv = v - j;
        const uchar *s0 = bits + j * stride + i * 4, *s1 = s0 + stride;
        const float w00 = (1 - fu) * (1 - fv), w10 = fu * (1 - fv), w01 = (1 - fu) * fv, w11 = fu * fv;
        const float a = (s0[3] * w00 + s0[7] * w10 + s1[3] * w01 + s1[7] * w11) * k;
        if (a <= 0)
            return;
        Canvas::put(p, (s0[0] * w00 + s0[4] * w10 + s1[0] * w01 + s1[4] * w11) * kr,
                    (s0[1] * w00 + s0[5] * w10 + s1[1] * w01 + s1[5] * w11) * kg,
                    (s0[2] * w00 + s0[6] * w10 + s1[2] * w01 + s1[6] * w11) * kb, a, light);
    });
}

// One shape particle from its stamp, `radius` pixels round, turned.
void markShape(Canvas &canvas, const Stamp &stamp, P2 at, float radius, float cosA, float sinA, const float rgb[3],
               float alpha, bool light)
{
    Mark m;
    if (!canvas.box(at, radius, radius, &m))
        return;
    m.kind = Mark::Shaped;
    m.picture = &stamp;
    m.b = at;
    m.radius = radius;
    m.cosA = cosA;
    m.sinA = sinA;
    std::copy_n(rgb, 3, m.rgb);
    m.alpha = alpha;
    m.light = light;
    canvas.scratch.marks.push_back(m);
}

void drawShape(const Mark &m, float *t, int tx, int ty)
{
    const Stamp &stamp = *static_cast<const Stamp *>(m.picture);
    const P2 at = m.b;
    const float cosA = m.cosA, sinA = m.sinA, alpha = m.alpha;
    const float *rgb = m.rgb;
    const bool light = m.light;
    const float scale = stamp.radius / m.radius, middle = (stamp.size - 1) / 2.0f;
    Canvas::each(m, t, tx, ty, [&](int x, int y, float *p) {
        const float dx = x + 0.5f - at.x, dy = y + 0.5f - at.y;
        const float cover = stamp.at((cosA * dx + sinA * dy) * scale + middle, (-sinA * dx + cosA * dy) * scale + middle);
        const float k = clamp01(cover * alpha);
        if (k <= 0)
            return;
        Canvas::put(p, rgb[0] * k, rgb[1] * k, rgb[2] * k, k, light);
    });
}

void drawMark(const Mark &m, float *t, int tx, int ty)
{
    switch (m.kind) {
    case Mark::Round:
        Canvas::drawRound(m, t, tx, ty);
        break;
    case Mark::Shaped:
        drawShape(m, t, tx, ty);
        break;
    case Mark::Picture:
        drawSprite(m, t, tx, ty);
        break;
    }
}

} // namespace

int particleSpriteDecodes()
{
    return g_spriteDecodes.load(std::memory_order_relaxed);
}

QImage drawParticles(const Effect &e, const Context &c, QSize pixels)
{
    const double time = c.time;
    auto p = [&](const char *key) { return float(e.param(key, time)); };
    const int type = std::clamp(int(p("type")), 0, 5);
    const Nature &n = kNature[type];
    Canvas canvas(std::max(1, pixels.width()), std::max(1, pixels.height()));
    const float unit = float(canvas.h);           // pixels per frame height
    const float aspect = float(canvas.w) / unit;  // the frame's width in frame heights

    const float rate = std::max(0.0f, p("birthRate") / 100);
    const float sizeK = std::max(0.0f, p("size") / 100), sizeRandom = clamp01(p("sizeRandom") / 100);
    const float speedK = std::max(0.0f, p("speed") / 100);
    const float heading = n.heading + p("direction");
    const float spread = std::min(360.0f, n.spread * std::max(0.0f, p("spread") / 100));
    const float gravity = n.gravity + p("gravity") / 100;
    const float wind = p("wind") / 100 * n.wind;
    const float life = n.life * std::max(0.01f, p("lifetime") / 100);
    const float opacity = clamp01(p("opacity") / 100) * n.opacity;
    const float fadeIn = clamp01(p("fadeIn") / 100), fadeOut = clamp01(p("fadeOut") / 100);
    const float colorRandom = clamp01(p("colorRandom") / 100);
    const float soft = clamp01(n.softness + p("softness") / 100);
    const quint32 seed = quint32(std::max(0.0f, p("seed")));
    const QColor tint(e.strings.value("color", "#ffffff").toString());
    const float tr = float(tint.redF()), tg = float(tint.greenF()), tb = float(tint.blueF());
    const float seconds = float(c.seconds);
    if (rate <= 0 || opacity <= 0 || sizeK <= 0)
        return canvas.image();

    // Where particles are born: over the whole frame (as before there was a
    // choice), or from an emitter on the picture, in the clip's frame pixels
    // like the other effects' points, turned by its angle.
    const int emitter = std::clamp(int(p("emitter")), 0, 5);
    const float frameH = c.frame.height() > 0 ? float(c.frame.height()) : float(canvas.h);
    // The emitter as it stood at a moment (key time): a particle leaves
    // from where the emitter was when it was born, and a moving emitter
    // leaves a trail rather than dragging what it already let go.
    struct Emitter {
        P2 at;
        float w = 0, h = 0, cos = 1, sin = 0;
    };
    // Its keys found once: read at many moments when it moves.
    const bool scripted = !e.strings.isEmpty() && expressions::any(e.strings);
    static const QString emitterKeys[5] = {"emitterX", "emitterY", "emitterWidth", "emitterHeight", "emitterAngle"};
    const Param *emitterParams[5] = {};
    bool emitterMoves = emitter != WholeFrame && scripted;
    for (int k = 0; k < 5; ++k) {
        const auto it = e.params.find(emitterKeys[k]);
        emitterParams[k] = it != e.params.end() ? &*it : nullptr;
        emitterMoves = emitterMoves || (emitter != WholeFrame && emitterParams[k] && emitterParams[k]->animated());
    }
    const auto emitterAt = [&](double keyTime) {
        auto q = [&](int k) {
            return float(scripted || !emitterParams[k] ? e.param(emitterKeys[k], keyTime) : emitterParams[k]->at(keyTime));
        };
        Emitter m;
        m.at = P2{q(0) / frameH, q(1) / frameH};
        m.w = std::max(0.0f, q(2)) / frameH;
        m.h = std::max(0.0f, q(3)) / frameH;
        const float turn = q(4) * kTau / 360;
        m.cos = std::cos(turn);
        m.sin = std::sin(turn);
        return m;
    };
    const Emitter now = emitterAt(time);
    // Key frames per second of age (the clip's speed, backwards reversed).
    const double keyRate = c.fps * (c.clip ? (c.clip->reverse ? -1 : 1) * std::abs(c.clip->speed) : 1);
    // Read once per whole key frame either side and mixed in between (not
    // five keyed values per particle), kept by how many key frames back
    // from now.
    const qint64 base = qint64(std::floor(time));
    std::vector<Emitter> emitters;
    std::vector<char> read;
    const auto emitterBorn = [&](float age) {
        if (!emitterMoves)
            return now;
        const double at = time - age * keyRate;
        const double whole = std::floor(at);
        const auto keyed = [&](qint64 k) {
            const qint64 back = keyRate >= 0 ? base + 1 - k : k - base + 1;
            if (back < 0 || back >= (1 << 16))
                return emitterAt(double(k));
            if (size_t(back) >= read.size()) {
                read.resize(size_t(back) + 1, 0);
                emitters.resize(size_t(back) + 1);
            }
            if (!read[size_t(back)]) {
                emitters[size_t(back)] = emitterAt(double(k));
                read[size_t(back)] = 1;
            }
            return emitters[size_t(back)];
        };
        const Emitter a = keyed(qint64(whole)), b = keyed(qint64(whole) + 1);
        const float f = float(at - whole);
        Emitter m;
        m.at = a.at + (b.at - a.at) * f;
        m.w = a.w + (b.w - a.w) * f;
        m.h = a.h + (b.h - a.h) * f;
        m.cos = a.cos + (b.cos - a.cos) * f;
        m.sin = a.sin + (b.sin - a.sin) * f;
        return m;
    };
    // Born all at once (a burst) at Burst Time, again every Repeat seconds
    // when it has one, instead of one by one all along.
    const bool burstBirth = p("birthMode") >= 0.5f;
    const float burstTime = p("burstTime"), burstRepeat = std::max(0.0f, p("burstRepeat"));
    int burstCount = 0;
    if (burstBirth) {
        if (seconds < burstTime)
            return canvas.image();
        burstCount = burstRepeat > 0 ? int(std::floor((seconds - burstTime) / burstRepeat)) : 0;
    }
    const float burstAge = burstBirth ? seconds - (burstTime + burstCount * burstRepeat) : 0;

    // What each particle looks like: the type's own dot (or streak), a
    // shape, or a picture, turned by Rotation.
    const int shape = std::clamp(int(p("shape")), 0, 6);
    const float rotation = p("rotation"), rotationSpeed = p("rotationSpeed");
    const float rotationRandom = clamp01(p("rotationRandom") / 100);
    const bool spriteTint = p("spriteTint") >= 0.5f;
    std::shared_ptr<const SpriteSet> sprite;
    if (shape == Sprite) {
        const QString path = e.strings.value("sprite").toString();
        if (!path.isEmpty())
            sprite = sharedSprite(path);
        if (sprite && sprite->mips.empty())
            sprite.reset();
    }
    // The stamps this frame uses, found in the shared set once each.
    std::vector<std::shared_ptr<const Stamp>> stamps;
    if (shape >= Square && shape <= Triangle)
        stamps.resize(kStampKeys);

    // How far a particle can stray from the middle of its life, each way, so
    // the field it is born over covers the frame at every moment. A burst
    // (sparks) is born inside the frame, upstream of where it heads.
    const float fastest = n.speed * speedK * 1.6f;
    float acrossX = 0, acrossY = 0;
    for (int i = 0; i <= 12; ++i) {
        const float a = (heading + (i / 12.0f - 0.5f) * spread) * kTau / 360;
        acrossX = std::max(acrossX, std::abs(std::sin(a)));
        acrossY = std::max(acrossY, std::abs(std::cos(a)));
    }
    const float maxRadius = n.radius * sizeK * 2.6f * (n.light ? 3 : 1);
    const float reachX = fastest * acrossX * life / 2 + std::abs(wind) * life / 2 + n.sway * 1.8f + maxRadius;
    const float reachY = fastest * acrossY * life / 2 + 0.375f * std::abs(gravity) * life * life + n.sway * 1.8f + maxRadius
                         + n.speed * speedK * 1.6f * n.streak;
    const bool grouped = n.group > 1;
    // The whole frame born over all along needs a margin round it; anything
    // else is born where it is seen, as many at once as a frame's worth.
    const bool field = emitter == WholeFrame && !burstBirth;
    const float fieldW = grouped ? aspect + 0.2f : field ? aspect + 2 * reachX : aspect;
    const float fieldH = grouped ? 1.2f : field ? 1 + 2 * reachY : 1;
    const int count = int(std::min(30000.0f, std::round(n.density * rate * fieldW * fieldH)));
    const float up = heading * kTau / 360;
    const P2 ahead{std::sin(up), -std::cos(up)};

    // A point inside the emitter `m` for two numbers in [0, 1).
    auto emitted = [&](const Emitter &m, float u, float v) {
        P2 at;
        switch (emitter) {
        case LineEmitter:
            at = {(u - 0.5f) * m.w, 0};
            break;
        case BoxEmitter:
            at = {(u - 0.5f) * m.w, (v - 0.5f) * m.h};
            break;
        case CircleEmitter: {
            // Even over the disc: the square root keeps the middle from crowding.
            const float r = std::sqrt(u), a = v * kTau;
            at = {std::cos(a) * r * m.w / 2, std::sin(a) * r * m.h / 2};
            break;
        }
        case RingEmitter:
            at = {std::cos(u * kTau) * m.w / 2, std::sin(u * kTau) * m.h / 2};
            break;
        default:
            break;
        }
        return m.at + P2{at.x * m.cos - at.y * m.sin, at.x * m.sin + at.y * m.cos};
    };

    for (int slot = 0; slot < count; ++slot) {
        const int group = slot / n.group;
        // Which birth the slot is on, and how old it is.
        float age;
        quint32 b;
        if (burstBirth) {
            age = burstAge;
            b = quint32(burstCount);
        } else {
            const float phase = Dice(seed, quint32(group), 0, 1)();
            const float cycles = seconds / life + phase;
            const float birth = std::floor(cycles);
            age = (cycles - birth) * life;
            b = quint32(qint64(birth));
        }
        Dice roll(seed, quint32(slot), b, 2);

        // Snow and bokeh: mostly small (far) ones and a few big near ones;
        // the rest spread evenly around their size.
        const float sizeRoll = roll();
        const bool skewed = type == Snow || type == Bokeh;
        const float sizeF = skewed ? 1 + sizeRandom * (0.35f + 2.2f * sizeRoll * sizeRoll * sizeRoll - 1)
                                   : 1 + sizeRandom * (sizeRoll * 2 - 1) * 0.8f;
        // Near snow, rain and bokeh (bigger) move faster across the frame.
        const bool depth = type == Snow || type == Rain || type == Bokeh || type == Custom;
        const float speed = n.speed * speedK * (depth ? 0.5f + 0.5f * sizeF : 1.0f)
                            * (type == Sparks ? 0.3f + 0.9f * roll() : 0.85f + 0.3f * roll());
        const float angle = (heading + (roll() - 0.5f) * spread) * kTau / 360;
        const P2 v{std::sin(angle) * speed, -std::cos(angle) * speed};
        const float span = life * (type == Sparks ? 0.45f + 0.55f * roll() : 0.85f + 0.15f * roll());
        const float swayPhase = roll() * kTau, swayRate = n.swayRate * (0.7f + 0.6f * roll());
        const float twinklePhase = roll();
        const float hueRoll = roll(), paletteRoll = roll();
        const float ox = roll(), oy = roll();
        if (age > span)
            continue;

        // Where it is `a` seconds after its birth, from where it was born.
        auto travel = [&](float a) {
            const float along = n.drag > 0 ? (1 - std::exp(-n.drag * a)) / n.drag : a;
            P2 at = v * along;
            at.x += wind * a + n.sway * sizeF * std::sin(kTau * swayRate * a + swayPhase);
            at.y += 0.5f * gravity * a * a + n.sway * n.swayY * sizeF * std::sin(kTau * swayRate * 0.73f * a + swayPhase * 1.3f);
            return at;
        };
        P2 origin;
        if (emitter != WholeFrame) {
            // From the emitter, a sparks burst's group all from one point of it.
            Dice place(seed, quint32(grouped ? group : slot), b, 5);
            const float u = place();
            origin = emitted(emitterBorn(age), u, place());
        } else if (grouped) {
            // A burst's point, shared by its group, a little upstream.
            Dice place(seed, quint32(group), b, 3);
            origin = P2{place() * fieldW - 0.1f, place() * fieldH - 0.1f} - ahead * 0.3f;
        } else if (field) {
            // Spread evenly over the field at the middle of its life.
            origin = P2{ox * fieldW - reachX, oy * fieldH - reachY} - travel(span / 2);
        } else {
            // A burst over the whole frame: born where it is seen.
            origin = P2{ox * aspect, oy};
        }
        const P2 head = origin + travel(age);
        const float streakTime = shape == Streak ? std::max(n.streak, 0.05f) : shape == Dot ? n.streak : 0.0f;
        const P2 tail = streakTime > 0 ? origin + travel(std::max(0.0f, age - streakTime)) : head;

        // Fading in after birth and out before it dies.
        float alpha = opacity;
        if (fadeIn > 0)
            alpha *= clamp01(age / (fadeIn * span));
        if (fadeOut > 0)
            alpha *= clamp01((span - age) / (fadeOut * span));
        if (n.twinkle > 0)
            alpha *= 1 - n.twinkle * (0.5f + 0.5f * std::sin(kTau * (twinklePhase + age * (type == Sparks ? 9.0f : 0.6f))));
        if (type == Snow)
            alpha *= 0.55f + 0.45f * std::min(sizeF, 1.0f);
        if (alpha <= 0.001f)
            continue;

        float rgb[3] = {n.r, n.g, n.b};
        float radius = n.radius * sizeK * sizeF;
        if (type == Sparks) {
            // White hot at birth, orange, then dull red as it cools and shrinks.
            const float heat = age / std::max(span, 1e-4f);
            const float w = smooth(0, 0.3f, heat), red = smooth(0.55f, 1, heat);
            const float hot[3] = {1, 0.95f, 0.75f}, cold[3] = {0.75f, 0.12f, 0.03f};
            for (int i = 0; i < 3; ++i)
                rgb[i] = (hot[i] + (rgb[i] - hot[i]) * w) * (1 - red) + cold[i] * red;
            radius *= 1 - 0.45f * heat;
        } else if (type == Bokeh) {
            // Out-of-focus lights: mostly warm, some cooler.
            const float warm[3] = {1, 0.62f, 0.38f}, cool[3] = {0.55f, 0.78f, 1};
            const float *pick = paletteRoll < 0.3f ? cool : paletteRoll < 0.55f ? warm : nullptr;
            if (pick)
                for (int i = 0; i < 3; ++i)
                    rgb[i] = pick[i];
        }
        rgb[0] *= tr;
        rgb[1] *= tg;
        rgb[2] *= tb;
        if (colorRandom > 0) {
            float h[3];
            hue(hueRoll, h);
            const float bright = std::max({rgb[0], rgb[1], rgb[2]});
            for (int i = 0; i < 3; ++i)
                rgb[i] += (h[i] * bright - rgb[i]) * colorRandom;
        }

        // Thinner than a pixel: a pixel wide and fainter, so rain at small
        // sizes still reads.
        float px = radius * unit;
        if (px < 0.6f) {
            alpha *= px / 0.6f;
            px = 0.6f;
        }
        const float edge = type == Snow ? std::min(1.0f, soft + 0.25f * std::max(0.0f, sizeF - 1)) : soft;
        const P2 h{head.x * unit, head.y * unit};
        if (shape == Dot || shape == Streak || (shape == Sprite && !sprite)) {
            const P2 a{tail.x * unit, tail.y * unit};
            canvas.round(a, h, px, edge, rgb, alpha, n.light, type == Bokeh && shape == Dot ? 0.35f : 0.0f,
                        type == Sparks ? 0.4f : type == Dust ? 0.15f : 0.0f, px * 5 + 1);
            continue;
        }
        // Shapes and pictures turn: from Rotation, each its own way by
        // Random Rotation, spinning at Rotation Speed (faster or slower by
        // the same randomness).
        Dice spin(seed, quint32(slot), b, 4);
        const float turnRoll = spin(), spinRoll = spin();
        const float degrees = rotation + rotationRandom * (turnRoll - 0.5f) * 360
                              + rotationSpeed * age * (1 + rotationRandom * (spinRoll * 2 - 1));
        const float turn = degrees * kTau / 360, cosA = std::cos(turn), sinA = std::sin(turn);
        if (shape == Sprite) {
            // A picture has clear space round what it shows, so it is drawn
            // half again a dot's size to read about as big.
            markSprite(canvas, *sprite, h, px * 1.5f, cosA, sinA, spriteTint ? rgb : nullptr, alpha, n.light);
            continue;
        }
        const int key = ((shape - Square) * kSizeSteps + sizeStep(px)) * kSoftSteps + int(std::lround(edge * (kSoftSteps - 1)));
        std::shared_ptr<const Stamp> &stamp = stamps[size_t(key)];
        if (!stamp)
            stamp = sharedStamp(key);
        markShape(canvas, *stamp, h, px, cosA, sinA, rgb, alpha, n.light);
    }
    canvas.drawMarks(drawMark);
    return canvas.image();
}

} // namespace layerfx

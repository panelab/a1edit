#include "taprows.h"

#include "parallel.h"
#include "wideloop.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace taprows {

namespace {

// Between four texels: `top` and `bottom` are the two rows, already moved
// to the lookup's column; `k` takes what's stored to 0..1.
template <typename T>
Q_ALWAYS_INLINE void between(const T *__restrict top, const T *__restrict bottom, float fx, float fy, float k, float *__restrict out, int n)
{
    if (fx == 0 && fy == 0) {
        for (int i = 0; i < n; ++i)
            out[i] = float(top[i]) * k;
    } else if (fy == 0) {
        const float a = (1 - fx) * k, b = fx * k;
        for (int i = 0; i < n; ++i)
            out[i] = float(top[i]) * a + float(top[i + 1]) * b;
    } else if (fx == 0) {
        const float a = (1 - fy) * k, b = fy * k;
        for (int i = 0; i < n; ++i)
            out[i] = float(top[i]) * a + float(bottom[i]) * b;
    } else {
        const float a = (1 - fx) * (1 - fy) * k, b = fx * (1 - fy) * k, c = (1 - fx) * fy * k, d = fx * fy * k;
        for (int i = 0; i < n; ++i)
            out[i] = float(top[i]) * a + float(top[i + 1]) * b + float(bottom[i]) * c + float(bottom[i + 1]) * d;
    }
}
// A byte in 1/256 steps times a weight in 1/65536. Cut to 16 bits at once:
// compilers know that as one instruction for 16 pixels.
Q_ALWAYS_INLINE quint16 share(uchar value, quint16 weight)
{
    const quint16 high = quint16(value << 8);
    return quint16(quint32(high) * weight >> 16);
}
// From 8 bits, in whole numbers to 1/256 of a step: twice as many pixels at
// a time as in floats, turned into floats once at the end. A function of
// its own, or the compiler folds the weights' own sums into the products and
// no longer knows them as 16 bits.
A1_WIDE_LOOP void lookup(const uchar *__restrict top, const uchar *__restrict bottom, const quint16 *weights, float *__restrict out, int n)
{
    const quint16 a = weights[0], b = weights[1], c = weights[2], d = weights[3];
    quint16 sum[kSpan];
    for (int i = 0; i < n; ++i)
        sum[i] = quint16(share(top[i], a) + share(top[i + 1], b) + share(bottom[i], c) + share(bottom[i + 1], d));
    // By the most it can be: never over 1, or white would count as over a
    // threshold of 100 %.
    for (int i = 0; i < n; ++i)
        out[i] = float(int(sum[i])) * (1.0f / 65280);
}
// The same between two texels, for a lookup straight along or down.
A1_WIDE_LOOP void lookup(const uchar *__restrict one, const uchar *__restrict other, quint16 a, quint16 b, float *__restrict out, int n)
{
    quint16 sum[kSpan];
    for (int i = 0; i < n; ++i)
        sum[i] = quint16(share(one[i], a) + share(other[i], b));
    for (int i = 0; i < n; ++i)
        out[i] = float(int(sum[i])) * (1.0f / 65280);
}
A1_WIDE_LOOP void lookup(const uchar *top, const uchar *bottom, float *out, int n) { between(top, bottom, 0, 0, 1.0f / 255, out, n); }
void lookup(const uchar *top, const uchar *bottom, float fx, float fy, float *out, int n)
{
    if (fx == 0 && fy == 0)
        return lookup(top, bottom, out, n);
    const auto part = [](float weight) { return quint16(std::min(int(weight * 65536 + 0.5f), 65535)); };
    if (fy == 0)
        return lookup(top, top + 1, part(1 - fx), part(fx), out, n);
    if (fx == 0)
        return lookup(top, bottom, part(1 - fy), part(fy), out, n);
    const quint16 weights[4] = {part((1 - fx) * (1 - fy)), part(fx * (1 - fy)), part((1 - fx) * fy), part(fx * fy)};
    lookup(top, bottom, weights, out, n);
}
A1_WIDE_LOOP void lookup(const float *top, const float *bottom, float fx, float fy, float *out, int n)
{
    between(top, bottom, fx, fy, 1.0f, out, n);
}

// glowing() by color of two lookups along a row, half of each, summed: in
// whole numbers up to the sum, so what's under the threshold is cut off 16
// pixels at a time.
A1_WIDE_LOOP void addGlowing(const uchar *const rows[2][3], const quint16 weights[2][2], quint16 threshold, float k, Span &sum, int n)
{
    quint16 level[2][4][kSpan];
    for (int side = 0; side < 2; ++side) {
        const quint16 a = weights[side][0], b = weights[side][1];
        for (int ch = 0; ch < 3; ++ch) {
            const uchar *__restrict from = rows[side][ch];
            quint16 *__restrict to = level[side][ch];
            for (int i = 0; i < n; ++i) {
                const quint16 v = quint16(share(from[i], a) + share(from[i + 1], b));
                to[i] = quint16((v > threshold ? quint16(v - threshold) : quint16(0)) >> 1);
            }
        }
        const quint16 *__restrict r = level[side][0], *__restrict g = level[side][1], *__restrict bl = level[side][2];
        quint16 *__restrict most = level[side][3];
        for (int i = 0; i < n; ++i) {
            const quint16 top = r[i] > g[i] ? r[i] : g[i];
            most[i] = top > bl[i] ? top : bl[i];
        }
    }
    for (int ch = 0; ch < 4; ++ch) {
        const quint16 *__restrict one = level[0][ch], *__restrict other = level[1][ch];
        float *__restrict to = sum.c[ch];
        for (int i = 0; i < n; ++i)
            to[i] += float(int(quint16(one[i] + other[i]))) * k;
    }
}

// `count` texels of a row from column `start`, the edges repeated.
template <typename T>
void repeatEdges(const T *row, int w, int start, int count, T *out)
{
    const int left = std::clamp(-start, 0, count), right = std::clamp(start + count - w, 0, count);
    std::fill(out, out + left, row[0]);
    if (const int inside = count - left - right; inside > 0)
        std::memcpy(out + left, row + start + left, size_t(inside) * sizeof(T));
    std::fill(out + count - right, out + count, row[w - 1]);
}

// Whether every alpha of a picture, 4 bytes to a texel, is 255.
A1_WIDE_LOOP bool rowOpaque(const uchar *row, int w, int a)
{
    uchar all = 255;
    for (int x = 0; x < w; ++x)
        all &= row[x * 4 + a];
    return all == 255;
}
bool isOpaque(const uchar *bits, qsizetype stride, int w, int h, int a)
{
    // From the middle out would find a see-through border no sooner; most
    // pictures that aren't opaque show it in their first row.
    for (int y = 0; y < h; ++y)
        if (!rowOpaque(bits + y * stride, w, a))
            return false;
    return true;
}

// Kept from running off as an int. Past the far edge every lookup lands on
// the edge's own texel, so no farther away changes nothing.
float within(float offset, int reach) { return std::clamp(offset, float(-reach), float(reach)); }

}

Picture Picture::fromBytes(const uchar *bits, qsizetype stride, int w, int h, int r, int g, int b, int a)
{
    Picture picture;
    picture.w = w;
    picture.h = h;
    picture.opaque = isOpaque(bits, stride, w, h, a);
    picture.bytes.reset(new uchar[size_t(w) * h * 4]);
    uchar *to = picture.bytes.get();
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *__restrict from = bits + y * stride;
            uchar *__restrict row = to + size_t(y) * w * 4;
            for (int x = 0; x < w; ++x) {
                row[x] = from[x * 4 + r];
                row[x + w] = from[x * 4 + g];
                row[x + w * 2] = from[x * 4 + b];
                row[x + w * 3] = from[x * 4 + a];
            }
        }
    });
    return picture;
}

Picture Picture::fromFloats(const float *rgba, int w, int h)
{
    Picture picture;
    picture.w = w;
    picture.h = h;
    picture.floats.reset(new float[size_t(w) * h * 4]);
    picture.opaque = [&] {
        for (size_t i = 0; i < size_t(w) * h; ++i)
            if (rgba[i * 4 + 3] != 1.0f)
                return false;
        return true;
    }();
    float *to = picture.floats.get();
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const float *__restrict from = rgba + size_t(y) * w * 4;
            float *__restrict row = to + size_t(y) * w * 4;
            for (int x = 0; x < w; ++x) {
                row[x] = from[x * 4];
                row[x + w] = from[x * 4 + 1];
                row[x + w * 2] = from[x * 4 + 2];
                row[x + w * 3] = from[x * 4 + 3];
            }
        }
    });
    return picture;
}

template <typename T>
void Picture::tapOf(const T *data, int x0, int y, int n, float dx, float dy, Span &out, int channels) const
{
    dx = within(dx, w + kSpan);
    dy = within(dy, h + 1);
    const float left = std::floor(dx), up = std::floor(dy), fx = dx - left, fy = dy - up;
    const int x = x0 + int(left), y0 = std::clamp(y + int(up), 0, h - 1), y1 = std::clamp(y + int(up) + 1, 0, h - 1);
    const bool inside = x >= 0 && x + n + 1 <= w;
    out.opaque = opaque;
    for (int ch = 0; ch < 4; ++ch) {
        if (!(channels & 1 << ch))
            continue;
        if (ch == 3 && opaque) {
            std::fill(out.c[3], out.c[3] + n, 1.0f);
            continue;
        }
        const T *top = data + (size_t(y0) * 4 + ch) * w, *bottom = data + (size_t(y1) * 4 + ch) * w;
        if (inside) {
            lookup(top + x, bottom + x, fx, fy, out.c[ch], n);
        } else {
            T a[kSpan + 1], b[kSpan + 1];
            repeatEdges(top, w, x, n + 1, a);
            repeatEdges(bottom, w, x, n + 1, b);
            lookup(a, b, fx, fy, out.c[ch], n);
        }
    }
}

namespace {

// sum += the rows' values times their weights, four rows at a time.
template <typename T>
Q_ALWAYS_INLINE void addRowsOf(const T *const *rows, const float *weights, int count, float *__restrict sum, int n)
{
    int k = 0;
    for (; k + 4 <= count; k += 4) {
        const T *__restrict a = rows[k], *__restrict b = rows[k + 1], *__restrict c = rows[k + 2], *__restrict d = rows[k + 3];
        const float wa = weights[k], wb = weights[k + 1], wc = weights[k + 2], wd = weights[k + 3];
        for (int i = 0; i < n; ++i)
            sum[i] += float(a[i]) * wa + float(b[i]) * wb + float(c[i]) * wc + float(d[i]) * wd;
    }
    for (; k < count; ++k)
        for (int i = 0; i < n; ++i)
            sum[i] += float(rows[k][i]) * weights[k];
}
A1_WIDE_LOOP void addRows(const uchar *const *rows, const float *weights, int count, float *sum, int n) { addRowsOf(rows, weights, count, sum, n); }
// The same where the weights read the same from both ends (a blur): the two
// rows of a weight are added first, in whole numbers.
A1_WIDE_LOOP void addRowPairs(const uchar *const *rows, const float *weights, int count, float *__restrict sum, int n)
{
    int k = 0;
    for (; k + 2 <= count / 2; k += 2) {
        const uchar *__restrict a = rows[k], *__restrict b = rows[count - 1 - k], *__restrict c = rows[k + 1], *__restrict d = rows[count - 2 - k];
        const float one = weights[k], two = weights[k + 1];
        for (int i = 0; i < n; ++i)
            sum[i] += float(int(quint16(a[i] + b[i]))) * one + float(int(quint16(c[i] + d[i]))) * two;
    }
    for (int last = count - 1 - k; k <= last; ++k, --last)
        for (int i = 0; i < n; ++i)
            sum[i] += (k == last ? float(rows[k][i]) : float(int(rows[k][i] + rows[last][i]))) * weights[k];
}
A1_WIDE_LOOP void addRows(const float *const *rows, const float *weights, int count, float *sum, int n) { addRowsOf(rows, weights, count, sum, n); }

}

template <typename T>
void Picture::columnOf(const T *data, float k, int x0, int y, int n, int first, const float *weights, int count, Span &out) const
{
    const T *rows[kMostRows];
    float by[kMostRows];
    int used = 0;
    // Rows past an edge are the edge's own: their weights go to it.
    for (int i = 0; i < count; ++i) {
        const int at = std::clamp(y + first + i, 0, h - 1);
        const T *const row = data + size_t(at) * 4 * w + x0;
        if (used && rows[used - 1] == row) {
            by[used - 1] += weights[i] * k;
        } else {
            rows[used] = row;
            by[used++] = weights[i] * k;
        }
    }
    clear(out, n);
    out.opaque = false;
    bool paired = std::is_same_v<T, uchar>;
    for (int i = 0; paired && i < used / 2; ++i)
        paired = std::abs(by[i] - by[used - 1 - i]) <= 1e-6f * std::abs(by[i]) + 1e-12f;
    for (int ch = 0; ch < 4; ++ch) {
        if constexpr (std::is_same_v<T, uchar>) {
            if (paired)
                addRowPairs(rows, by, used, out.c[ch], n);
        }
        if (!paired)
            addRows(rows, by, used, out.c[ch], n);
        for (int i = 0; i < used; ++i)
            rows[i] += w;
    }
}

void Picture::column(int x0, int y, int n, int first, const float *weights, int count, Span &out) const
{
    if (bytes)
        columnOf(bytes.get(), 1.0f / 255, x0, y, n, first, weights, count, out);
    else
        columnOf(floats.get(), 1.0f, x0, y, n, first, weights, count, out);
}

void Picture::tap(int x0, int y, int n, float dx, float dy, Span &out, int channels) const
{
    if (bytes)
        tapOf(bytes.get(), x0, y, n, dx, dy, out, channels);
    else
        tapOf(floats.get(), x0, y, n, dx, dy, out, channels);
}

bool Picture::addGlow(int x0, int y, int n, float dx, float threshold, float weight, Span &sum) const
{
    if (!bytes || !opaque || threshold < 0 || threshold > 1)
        return false;
    uchar edge[2][3][kSpan + 1];
    const uchar *rows[2][3];
    quint16 weights[2][2];
    for (int side = 0; side < 2; ++side) {
        const float at = within(side ? dx : -dx, w + kSpan), left = std::floor(at), fx = at - left;
        const int x = x0 + int(left);
        const bool inside = x >= 0 && x + n + 1 <= w;
        for (int ch = 0; ch < 3; ++ch) {
            const uchar *const row = bytes.get() + (size_t(y) * 4 + ch) * w;
            if (!inside)
                repeatEdges(row, w, x, n + 1, edge[side][ch]);
            rows[side][ch] = inside ? row + x : edge[side][ch];
        }
        weights[side][0] = quint16(std::min(int((1 - fx) * 65536 + 0.5f), 65535));
        weights[side][1] = quint16(std::min(int(fx * 65536 + 0.5f), 65535));
    }
    constexpr float full = 65280; // 255, as lookup() has it
    addGlowing(rows, weights, quint16(threshold * full + 0.5f), weight * 2 / std::max(1 - threshold, 1e-3f) / full, sum, n);
    return true;
}

template <typename T>
void Picture::tapAroundOf(const T *data, int x0, int y, int n, float dx, float dy, int ex, int ey, int ew, int eh, Span &out) const
{
    // Down (or up) over a pole: back from it, half way around.
    float v = float(y - ey) + 0.5f + dy;
    if (v < 0) {
        v = -v;
        dx += ew * 0.5f;
    }
    if (v > eh) {
        v = 2.0f * eh - v;
        dx += ew * 0.5f;
    }
    v = std::clamp(v, 0.5f, eh - 0.5f) - 0.5f;
    dx = std::fmod(dx, float(ew));
    const float left = std::floor(dx), fx = dx - left, up = std::floor(v), fy = v - up;
    const int y0 = ey + int(up), y1 = ey + std::min(int(up) + 1, eh - 1);
    int at = ((x0 - ex + int(left)) % ew + ew) % ew;
    out.opaque = opaque;
    if (opaque)
        std::fill(out.c[3], out.c[3] + n, 1.0f);
    for (int i = 0; i < n;) {
        // Runs up to the seam; the column on it takes one edge or the other.
        const bool seam = at == ew - 1;
        const int run = seam ? 1 : std::min(n - i, ew - 1 - at);
        const int x = ex + (seam && fx >= 0.5f ? 0 : at);
        for (int ch = 0; ch < (opaque ? 3 : 4); ++ch)
            lookup(data + (size_t(y0) * 4 + ch) * w + x, data + (size_t(y1) * 4 + ch) * w + x, seam ? 0.0f : fx, fy, out.c[ch] + i, run);
        i += run;
        at = (at + run) % ew;
    }
}

void Picture::tapAround(int x0, int y, int n, float dx, float dy, int ex, int ey, int ew, int eh, Span &out) const
{
    if (bytes)
        tapAroundOf(bytes.get(), x0, y, n, dx, dy, ex, ey, ew, eh, out);
    else
        tapAroundOf(floats.get(), x0, y, n, dx, dy, ex, ey, ew, eh, out);
}

Texels Texels::fromBytes(const uchar *bits, qsizetype stride, int w, int h, int r, int g, int b, int a)
{
    Texels texels;
    texels.w = w;
    texels.h = h;
    texels.opaque = taprows::isOpaque(bits, stride, w, h, a);
    const size_t wide = size_t(w) + 2;
    texels.words.reset(new quint32[wide * (size_t(h) + 2)]);
    quint32 *const to = texels.words.get();
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *__restrict from = bits + y * stride;
            quint32 *__restrict row = to + (size_t(y) + 1) * wide + 1;
            for (int x = 0; x < w; ++x)
                row[x] = quint32(from[x * 4 + r]) | quint32(from[x * 4 + g]) << 8 | quint32(from[x * 4 + b]) << 16 | quint32(from[x * 4 + a]) << 24;
            row[-1] = row[0];
            row[w] = row[w - 1];
        }
    });
    std::copy(to + wide, to + wide * 2, to);
    std::copy(to + wide * h, to + wide * (size_t(h) + 1), to + wide * (size_t(h) + 1));
    return texels;
}

void clear(Span &span, int n)
{
    for (float *c : span.c)
        std::fill(c, c + n, 0.0f);
}

A1_PIXEL_MATH_BEGIN

namespace {

constexpr float kRed = 0.2126f, kGreen = 0.7152f, kBlue = 0.0722f;

Q_ALWAYS_INLINE float root(float x) { return A1_SQRT(x); }
Q_ALWAYS_INLINE float down(float x) { return A1_FLOOR(x); }

// The two halves of noise() that repeat, functions for the same reason.
Q_ALWAYS_INLINE float part(float x) { return x - down(x); }
Q_ALWAYS_INLINE float corner(float x, float y)
{
    const float e = x * (y + 33.33f) + y * (x + 33.33f) + x * (x + 33.33f);
    return part(((x + e) + (y + e)) * (x + e));
}

// exp() for -87..0 (what a falloff asks), to within two of a float's last
// digits, in steps a compiler does several of at a time.
Q_ALWAYS_INLINE float fade(float x)
{
    x = x < -87.0f ? -87.0f : x;
    const int whole = int(x * 1.44269504f - 0.5f); // toward zero, x being negative: the nearest
    const float r = x - whole * 0.693359375f + whole * 2.12194440e-4f;
    const float e = 1 + r * (1 + r * (0.5f + r * (1.6666666e-1f + r * (4.1665795e-2f + r * (8.3334519e-3f + r * 1.3981999e-3f)))));
    const int bits = (whole + 127) << 23;
    float power;
    std::memcpy(&power, &bits, 4);
    return e * power;
}

}

namespace {

// Where n places fall: the first of the four texels around each, and how
// far on from it.
A1_WIDE_LOOP void placesOf(const float *__restrict x, const float *__restrict y, int w, int h, int *__restrict index, float *__restrict fx,
                           float *__restrict fy, int n)
{
    const float farX = float(w), farY = float(h);
    const int wide = w + 2;
    for (int i = 0; i < n; ++i) {
        // Off the edge by a texel is as far as it goes: the edge's own color.
        // Moved up by one, so that dropping the fraction rounds down.
        float px = x[i] + 1, py = y[i] + 1;
        px = px < 0 ? 0.0f : px;
        px = px > farX ? farX : px;
        py = py < 0 ? 0.0f : py;
        py = py > farY ? farY : py;
        const int ix = int(px), iy = int(py);
        fx[i] = px - float(ix);
        fy[i] = py - float(iy);
        index[i] = iy * wide + ix;
    }
}
// Two channels at once, 8 bits apart from each other's: across in whole
// numbers (a 256th of a texel, as GPUs do), then down.
A1_WIDE_LOOP void channelsOf(const quint32 *__restrict a, const quint32 *__restrict b, const quint32 *__restrict c, const quint32 *__restrict d,
                             const float *__restrict fx, const float *__restrict fy, int shift, float *__restrict low, float *__restrict high, int n)
{
    constexpr quint32 both = 0x00ff00ff;
    for (int i = 0; i < n; ++i) {
        const quint32 right = quint32(int(fx[i] * 256 + 0.5f)), left = 256 - right;
        const quint32 top = (a[i] >> shift & both) * left + (b[i] >> shift & both) * right;
        const quint32 bottom = (c[i] >> shift & both) * left + (d[i] >> shift & both) * right;
        const float lt = float(int(top & 0xffff)), lb = float(int(bottom & 0xffff));
        const float ht = float(int(top >> 16)), hb = float(int(bottom >> 16));
        low[i] = (lt + (lb - lt) * fy[i]) * (1.0f / 65280);
        high[i] = (ht + (hb - ht) * fy[i]) * (1.0f / 65280);
    }
}

}

void Texels::at(const float *x, const float *y, int n, Span &out, int channels) const
{
    int index[kSpan];
    float fx[kSpan], fy[kSpan];
    quint32 a[kSpan], b[kSpan], c[kSpan], d[kSpan];
    placesOf(x, y, w, h, index, fx, fy, n);
    const quint32 *const top = words.get(), *const bottom = top + w + 2;
    for (int i = 0; i < n; ++i) {
        const int at = index[i];
        a[i] = top[at];
        b[i] = top[at + 1];
        c[i] = bottom[at];
        d[i] = bottom[at + 1];
    }
    out.opaque = opaque;
    if (channels & (1 | 4))
        channelsOf(a, b, c, d, fx, fy, 0, out.c[0], out.c[2], n);
    if (channels & (2 | 8))
        channelsOf(a, b, c, d, fx, fy, 8, out.c[1], out.c[3], n);
}

A1_WIDE_LOOP void noise(const float *__restrict x, const float *__restrict y, int n, float *__restrict out)
{
    for (int i = 0; i < n; ++i) {
        const float ix = down(x[i]), iy = down(y[i]);
        float fx = x[i] - ix, fy = y[i] - iy;
        fx = fx * fx * (3 - 2 * fx);
        fy = fy * fy * (3 - 2 * fy);
        const float x0 = part(ix * 0.1031f), x1 = part((ix + 1) * 0.1031f), y0 = part(iy * 0.1031f), y1 = part((iy + 1) * 0.1031f);
        const float a = corner(x0, y0), b = corner(x1, y0), c = corner(x0, y1), d = corner(x1, y1);
        const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
        out[i] = top + (bottom - top) * fy;
    }
}

A1_WIDE_LOOP void add(Span &sum, const Span &from, float weight, int n)
{
    for (int ch = 0; ch < (from.opaque ? 3 : 4); ++ch) {
        float *__restrict to = sum.c[ch];
        const float *__restrict c = from.c[ch];
        for (int i = 0; i < n; ++i)
            to[i] += c[i] * weight;
    }
    if (from.opaque)
        for (int i = 0; i < n; ++i)
            sum.c[3][i] += weight;
}

A1_WIDE_LOOP void add(Span &sum, const Span &from, const float weight[4], int n)
{
    for (int ch = 0; ch < 4; ++ch) {
        float *__restrict to = sum.c[ch];
        const float *__restrict c = from.c[ch];
        const float k = weight[ch];
        for (int i = 0; i < n; ++i)
            to[i] += c[i] * k;
    }
}

A1_WIDE_LOOP void scale(Span &span, float by, int n)
{
    for (int ch = 0; ch < 4; ++ch) {
        float *__restrict c = span.c[ch];
        for (int i = 0; i < n; ++i)
            c[i] *= by;
    }
}

A1_WIDE_LOOP void most(float *__restrict most, const float *__restrict from, float by, int n)
{
    for (int i = 0; i < n; ++i) {
        const float v = from[i] * by;
        most[i] = most[i] < v ? v : most[i];
    }
}

A1_WIDE_LOOP void least(float *__restrict least, const float *__restrict from, int n)
{
    for (int i = 0; i < n; ++i)
        least[i] = from[i] < least[i] ? from[i] : least[i];
}

A1_WIDE_LOOP void addTo(float *__restrict sum, const float *__restrict from, int n)
{
    for (int i = 0; i < n; ++i)
        sum[i] += from[i];
}

// sin() and cos() of up to a few turns, as Cephes does them in floats.
A1_WIDE_LOOP void turns(const float *__restrict angle, float *__restrict cosine, float *__restrict sine, int n)
{
    for (int i = 0; i < n; ++i) {
        const float quarter = down(angle[i] * 0.636619772f + 0.5f);
        const float r = ((angle[i] - quarter * 1.5703125f) - quarter * 4.837512969970703125e-4f) - quarter * 7.54978995489188216e-8f;
        const float r2 = r * r;
        const float s = r + r * r2 * (-1.6666654611e-1f + r2 * (8.3321608736e-3f - r2 * 1.9515295891e-4f));
        const float c = 1 - 0.5f * r2 + r2 * r2 * (4.166664568298827e-2f + r2 * (-1.388731625493765e-3f + r2 * 2.443315711809948e-5f));
        // Which quarter of the circle: 0 .. 3.
        const float q = quarter - 4 * down(quarter * 0.25f);
        const bool swap = q == 1 || q == 3;
        const float sn = swap ? c : s, cs = swap ? s : c;
        sine[i] = q >= 2 ? -sn : sn;
        cosine[i] = q == 1 || q == 2 ? -cs : cs;
    }
}

A1_WIDE_LOOP void addBright(Span &sum, const Span &from, float threshold, float weight, int n)
{
    const float k = weight / std::max(1 - threshold, 1e-3f);
    const float *__restrict a = from.c[3];
    for (int ch = 0; ch < 3; ++ch) {
        float *__restrict to = sum.c[ch];
        const float *__restrict c = from.c[ch];
        if (from.opaque) {
            for (int i = 0; i < n; ++i) {
                const float over = c[i] - threshold;
                to[i] += over > 0 ? over * k : 0.0f;
            }
            continue;
        }
        for (int i = 0; i < n; ++i) {
            const float over = c[i] - threshold * a[i];
            to[i] += over > 0 && a[i] > 0 ? over * k : 0.0f;
        }
    }
}

A1_WIDE_LOOP void addBrightStraight(Span &sum, const Span &from, float threshold, float weight, int n)
{
    if (from.opaque)
        return addBright(sum, from, threshold, weight, n);
    const float k = weight / std::max(1 - threshold, 1e-3f);
    const float *__restrict a = from.c[3];
    for (int ch = 0; ch < 3; ++ch) {
        float *__restrict to = sum.c[ch];
        const float *__restrict c = from.c[ch];
        for (int i = 0; i < n; ++i) {
            const float over = c[i] / (a[i] > 0 ? a[i] : 1.0f) - threshold;
            to[i] += over > 0 && a[i] > 0 ? over * k : 0.0f;
        }
    }
}

A1_WIDE_LOOP void straighten(Span &span, int n)
{
    if (span.opaque)
        return;
    const float *__restrict a = span.c[3];
    for (int ch = 0; ch < 3; ++ch) {
        float *__restrict c = span.c[ch];
        for (int i = 0; i < n; ++i)
            c[i] = a[i] > 0 ? c[i] / (a[i] > 0 ? a[i] : 1.0f) : 0.0f;
    }
}

A1_WIDE_LOOP void glowing(Span &span, float threshold, bool byAlpha, int n)
{
    const float k = 1 / std::max(1 - threshold, 1e-3f);
    float *__restrict r = span.c[0], *__restrict g = span.c[1], *__restrict b = span.c[2], *__restrict a = span.c[3];
    const bool opaque = span.opaque;
    span.opaque = false; // alpha becomes how much glows
    if (opaque && !byAlpha) {
        for (int i = 0; i < n; ++i) {
            float x = (r[i] - threshold) * k, y = (g[i] - threshold) * k, z = (b[i] - threshold) * k;
            x = x < 0 ? 0.0f : x;
            y = y < 0 ? 0.0f : y;
            z = z < 0 ? 0.0f : z;
            float top = x < y ? y : x;
            top = top < z ? z : top;
            r[i] = x;
            g[i] = y;
            b[i] = z;
            a[i] = top;
        }
        return;
    }
    if (byAlpha) {
        for (int i = 0; i < n; ++i) {
            float t = (a[i] - threshold) * k;
            t = t < 0 ? 0.0f : t;
            t = t > 1 ? 1.0f : t;
            const float by = a[i] > 0 ? t / (a[i] > 0 ? a[i] : 1.0f) : 0.0f;
            r[i] *= by;
            g[i] *= by;
            b[i] *= by;
            a[i] = t;
        }
        return;
    }
    for (int i = 0; i < n; ++i) {
        const float under = threshold * a[i], by = a[i] > 0 ? k : 0.0f;
        float x = (r[i] - under) * by, y = (g[i] - under) * by, z = (b[i] - under) * by;
        x = x < 0 ? 0.0f : x;
        y = y < 0 ? 0.0f : y;
        z = z < 0 ? 0.0f : z;
        float top = x < y ? y : x;
        top = top < z ? z : top;
        r[i] = x;
        g[i] = y;
        b[i] = z;
        a[i] = top;
    }
}

A1_WIDE_LOOP void addLens(Span &sum, float *__restrict total, const Span &from, int n)
{
    float *__restrict r = sum.c[0], *__restrict g = sum.c[1], *__restrict b = sum.c[2], *__restrict a = sum.c[3];
    const float *__restrict fr = from.c[0], *__restrict fg = from.c[1], *__restrict fb = from.c[2], *__restrict fa = from.c[3];
    if (from.opaque) {
        for (int i = 0; i < n; ++i) {
            const float y = kRed * fr[i] + kGreen * fg[i] + kBlue * fb[i];
            const float w = 1 + 6 * (y * y) * (y * y);
            r[i] += fr[i] * w;
            g[i] += fg[i] * w;
            b[i] += fb[i] * w;
            a[i] += w;
            total[i] += w;
        }
        return;
    }
    for (int i = 0; i < n; ++i) {
        const float y = fa[i] > 0 ? (kRed * fr[i] + kGreen * fg[i] + kBlue * fb[i]) / (fa[i] > 0 ? fa[i] : 1.0f) : 0.0f;
        const float w = 1 + 6 * (y * y) * (y * y);
        r[i] += fr[i] * w;
        g[i] += fg[i] * w;
        b[i] += fb[i] * w;
        a[i] += fa[i] * w;
        total[i] += w;
    }
}

A1_WIDE_LOOP void addBokeh(Span &sum, float *__restrict total, const Span &from, float weight, float boost, float threshold, int n)
{
    float *__restrict r = sum.c[0], *__restrict g = sum.c[1], *__restrict b = sum.c[2], *__restrict a = sum.c[3];
    const float *__restrict fr = from.c[0], *__restrict fg = from.c[1], *__restrict fb = from.c[2], *__restrict fa = from.c[3];
    const float range = 1 / (1 - threshold);
    for (int i = 0; i < n; ++i) {
        const float y = fa[i] > 0 ? (kRed * fr[i] + kGreen * fg[i] + kBlue * fb[i]) / (fa[i] > 0 ? fa[i] : 1.0f) : 0.0f;
        float t = (y - threshold) * range;
        t = t < 0 ? 0.0f : t;
        t = t > 1 ? 1.0f : t;
        const float w = weight * (1 + boost * 4 * (t * t * (3 - 2 * t)));
        r[i] += fr[i] * w;
        g[i] += fg[i] * w;
        b[i] += fb[i] * w;
        a[i] += fa[i] * w;
        total[i] += w;
    }
}

A1_WIDE_LOOP void addAlike(Span &sum, float *__restrict total, const Span &from, const Span &center, float k, float weight, int n)
{
    float *__restrict r = sum.c[0], *__restrict g = sum.c[1], *__restrict b = sum.c[2], *__restrict a = sum.c[3];
    const float *__restrict fr = from.c[0], *__restrict fg = from.c[1], *__restrict fb = from.c[2], *__restrict fa = from.c[3];
    const float *__restrict cr = center.c[0], *__restrict cg = center.c[1], *__restrict cb = center.c[2];
    if (from.opaque) {
        for (int i = 0; i < n; ++i) {
            const float x = fr[i] - cr[i], y = fg[i] - cg[i], z = fb[i] - cb[i];
            const float w = fade(-(x * x + y * y + z * z) * k) * weight;
            r[i] += fr[i] * w;
            g[i] += fg[i] * w;
            b[i] += fb[i] * w;
            a[i] += w;
            total[i] += w;
        }
        return;
    }
    for (int i = 0; i < n; ++i) {
        const float up = fa[i] > 0 ? 1 / (fa[i] > 0 ? fa[i] : 1.0f) : 0.0f;
        const float x = fr[i] * up - cr[i], y = fg[i] * up - cg[i], z = fb[i] * up - cb[i];
        const float w = fade(-(x * x + y * y + z * z) * k) * weight;
        r[i] += fr[i] * w;
        g[i] += fg[i] * w;
        b[i] += fb[i] * w;
        a[i] += fa[i] * w;
        total[i] += w;
    }
}

A1_WIDE_LOOP void keyed(const Span &from, const float key[3], float tolerance, float *__restrict out, int n)
{
    const float *__restrict r = from.c[0], *__restrict g = from.c[1], *__restrict b = from.c[2], *__restrict a = from.c[3];
    const float kr = key[0], kg = key[1], kb = key[2];
    if (from.opaque) {
        const float far = tolerance > 0 ? tolerance * tolerance : 0.0f;
        for (int i = 0; i < n; ++i) {
            const float x = r[i] - kr, y = g[i] - kg, z = b[i] - kb;
            out[i] = x * x + y * y + z * z < far ? 0.0f : 1.0f;
        }
        return;
    }
    for (int i = 0; i < n; ++i) {
        const float by = a[i] > 0 ? a[i] : 1.0f, any = a[i] > 0 ? 1.0f : 0.0f;
        const float x = r[i] / by * any - kr, y = g[i] / by * any - kg, z = b[i] / by * any - kb;
        out[i] = root(x * x + y * y + z * z) < tolerance ? 0.0f : 1.0f;
    }
}

A1_WIDE_LOOP void addEdges(float *__restrict sum, const Span &left, const Span &right, const Span &up, const Span &down, bool alpha, float threshold, int n)
{
    const float *__restrict la = left.c[3], *__restrict ra = right.c[3], *__restrict ua = up.c[3], *__restrict da = down.c[3];
    if (alpha) {
        for (int i = 0; i < n; ++i) {
            const float x = ra[i] - la[i], y = da[i] - ua[i];
            const float over = root(x * x + y * y) - threshold;
            sum[i] += over > 0 ? over : 0.0f;
        }
        return;
    }
    const float *__restrict lr = left.c[0], *__restrict lg = left.c[1], *__restrict lb = left.c[2];
    const float *__restrict rr = right.c[0], *__restrict rg = right.c[1], *__restrict rb = right.c[2];
    const float *__restrict ur = up.c[0], *__restrict ug = up.c[1], *__restrict ub = up.c[2];
    const float *__restrict dr = down.c[0], *__restrict dg = down.c[1], *__restrict db = down.c[2];
    for (int i = 0; i < n; ++i) {
        const float x = (rr[i] - lr[i]) * kRed + (rg[i] - lg[i]) * kGreen + (rb[i] - lb[i]) * kBlue;
        const float y = (dr[i] - ur[i]) * kRed + (dg[i] - ug[i]) * kGreen + (db[i] - ub[i]) * kBlue;
        const float over = root(x * x + y * y) - threshold;
        sum[i] += over > 0 ? over : 0.0f;
    }
}

A1_WIDE_LOOP void addLight(const Span &base, const Span &light, const float tint[3], Span &out, int n)
{
    float *__restrict a = out.c[3];
    for (int i = 0; i < n; ++i)
        a[i] = base.c[3][i];
    for (int ch = 0; ch < 3; ++ch) {
        const float *__restrict from = base.c[ch], *__restrict lit = light.c[ch];
        float *__restrict to = out.c[ch];
        const float k = tint[ch];
        for (int i = 0; i < n; ++i) {
            float c = from[i] + lit[i] * k;
            c = c > 1 ? 1.0f : c;
            to[i] = c;
            a[i] = a[i] < c ? c : a[i];
        }
    }
}

A1_WIDE_LOOP void interleave(const Span &from, float *__restrict rgba, int n)
{
    const float *__restrict r = from.c[0], *__restrict g = from.c[1], *__restrict b = from.c[2], *__restrict a = from.c[3];
    for (int i = 0; i < n; ++i) {
        rgba[i * 4] = r[i];
        rgba[i * 4 + 1] = g[i];
        rgba[i * 4 + 2] = b[i];
        rgba[i * 4 + 3] = a[i];
    }
}

A1_WIDE_LOOP void toBytes(const Span &from, uchar *__restrict out, int r, int g, int b, int a, int n)
{
    int level[4][kSpan];
    float top[kSpan]; // premultiplied: no color is more than its alpha
    for (int i = 0; i < n; ++i) {
        const float a = from.c[3][i] < 0 ? 0.0f : from.c[3][i];
        top[i] = a > 1 ? 1.0f : a;
    }
    for (int ch = 0; ch < 4; ++ch) {
        const float *__restrict c = from.c[ch];
        for (int i = 0; i < n; ++i) {
            float v = c[i] < 0 ? 0.0f : c[i];
            v = v > top[i] ? top[i] : v;
            level[ch][i] = int(v * 255 + 0.5f);
        }
    }
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    const int sr = r * 8, sg = g * 8, sb = b * 8, sa = a * 8;
#else
    const int sr = 24 - r * 8, sg = 24 - g * 8, sb = 24 - b * 8, sa = 24 - a * 8;
#endif
    quint32 words[kSpan];
    for (int i = 0; i < n; ++i)
        words[i] = quint32(level[0][i]) << sr | quint32(level[1][i]) << sg | quint32(level[2][i]) << sb | quint32(level[3][i]) << sa;
    std::memcpy(out, words, size_t(n) * 4);
}

namespace {

#if defined(__GNUC__)
typedef float Four __attribute__((vector_size(16)));
#else
struct Four {
    float c[4];
    float operator[](int i) const { return c[i]; }
};
inline Four operator+(Four a, Four b) { return {a.c[0] + b.c[0], a.c[1] + b.c[1], a.c[2] + b.c[2], a.c[3] + b.c[3]}; }
inline Four operator*(Four a, float k) { return {a.c[0] * k, a.c[1] * k, a.c[2] * k, a.c[3] * k}; }
#endif

// Calls each(i, color) for `count` places of the picture, in texels.
template <typename Each>
Q_ALWAYS_INLINE void atPlaces(const float *rgba, int w, int h, const float *__restrict x, const float *__restrict y, int count, Each &&each)
{
    int left[kPlaces], right[kPlaces], up[kPlaces], down[kPlaces];
    float fx[kPlaces], fy[kPlaces];
    const float farX = float(w), farY = float(h);
    const int lastX = w - 1, lastY = h - 1;
    for (int i = 0; i < count; ++i) {
        // Off the edge by a texel is as far as it goes: the edge's own color.
        // Moved up by one, so that dropping the fraction rounds down.
        float px = x[i] + 1, py = y[i] + 1;
        px = px < 0 ? 0.0f : px;
        px = px > farX ? farX : px;
        py = py < 0 ? 0.0f : py;
        py = py > farY ? farY : py;
        const int ix = int(px), iy = int(py);
        fx[i] = px - float(ix);
        fy[i] = py - float(iy);
        left[i] = (ix > 0 ? ix - 1 : 0) * 4;
        right[i] = (ix < lastX ? ix : lastX) * 4;
        up[i] = iy > 0 ? iy - 1 : 0;
        down[i] = iy < lastY ? iy : lastY;
    }
    for (int i = 0; i < count; ++i) {
        const float *top = rgba + size_t(up[i]) * w * 4, *bottom = rgba + size_t(down[i]) * w * 4;
        Four a, b, c, d;
        std::memcpy(&a, top + left[i], sizeof a);
        std::memcpy(&b, top + right[i], sizeof b);
        std::memcpy(&c, bottom + left[i], sizeof c);
        std::memcpy(&d, bottom + right[i], sizeof d);
        const float r = fx[i], s = fy[i];
        each(i, a * ((1 - r) * (1 - s)) + b * (r * (1 - s)) + c * ((1 - r) * s) + d * (r * s));
    }
}

}

A1_WIDE_LOOP void sumPlaces(const float *rgba, int w, int h, const float *x, const float *y, int count, float sum[4])
{
    Four all{};
    atPlaces(rgba, w, h, x, y, count, [&](int, Four c) { all = all + c; });
    std::memcpy(sum, &all, sizeof all);
}

A1_WIDE_LOOP void sumBrightPlaces(const float *rgba, int w, int h, const float *x, const float *y, const float *weight, float threshold, int count, float sum[3])
{
    const float k = 1 / std::max(1 - threshold, 1e-3f);
    float r = 0, g = 0, b = 0;
    float lit[4][kPlaces];
    atPlaces(rgba, w, h, x, y, count, [&](int i, Four c) {
        for (int ch = 0; ch < 4; ++ch)
            lit[ch][i] = c[ch];
    });
    for (int i = 0; i < count; ++i) {
        const float under = threshold * lit[3][i], by = lit[3][i] > 0 ? weight[i] * k : 0.0f;
        const float over[3] = {lit[0][i] - under, lit[1][i] - under, lit[2][i] - under};
        r += over[0] > 0 ? over[0] * by : 0.0f;
        g += over[1] > 0 ? over[1] * by : 0.0f;
        b += over[2] > 0 ? over[2] * by : 0.0f;
    }
    sum[0] = r;
    sum[1] = g;
    sum[2] = b;
}

A1_PIXEL_MATH_END

}

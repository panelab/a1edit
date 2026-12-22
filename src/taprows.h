#pragma once

#include <QtGlobal>
#include <memory>

// Blurs and glows on the CPU, a row at a time. They read a picture at the
// same places beside every pixel, so where each lookup falls between four
// texels is worked out once for a run of pixels, not for every pixel, and
// the run is then done several pixels at a time. One pixel at a time, a
// blur of 96 lookups took a second for each 1080p frame.
namespace taprows {

// Pixels done in one go: what a blur keeps for them stays in the first
// level cache.
constexpr int kSpan = 256;

// A run of up to kSpan pixels, one array to a channel (red, green, blue,
// alpha; premultiplied unless it says otherwise).
struct Span {
    alignas(32) float c[4][kSpan];
    // Every alpha is 1 (a lookup in an opaque picture, as most video is):
    // what divides by alpha needn't.
    bool opaque = false;
};

enum Channels { Alpha = 8, All = 15 };

// A picture to look up, each row stored as its reds, its greens, its blues
// and its alphas. 8 bits a channel when it came that way.
class Picture
{
public:
    // r, g, b and a say where each channel sits in a texel's four bytes.
    static Picture fromBytes(const uchar *bits, qsizetype stride, int w, int h, int r, int g, int b, int a);
    static Picture fromFloats(const float *rgba, int w, int h);

    int width() const { return w; }
    int height() const { return h; }

    // The picture at (x + dx, y + dy), in texels, for the pixels x0 to
    // x0 + n - 1 of row y: between four texels, the edges repeated.
    void tap(int x0, int y, int n, float dx, float dy, Span &out, int channels = All) const;
    // sum += glowing() by color of the lookups `dx` to the left and to the
    // right along the row, both times a weight, in one go. False (and nothing done) for a picture that isn't
    // opaque bytes.
    bool addGlow(int x0, int y, int n, float dx, float threshold, float weight, Span &sum) const;
    // The same on a sphere: inside the eye at (ex, ey), ew x eh, the left
    // edge follows the right one and past a pole comes the other side.
    void tapAround(int x0, int y, int n, float dx, float dy, int ex, int ey, int ew, int eh, Span &out) const;

    // The rows from `first` below y on, times their weights (up to
    // kMostRows of them): a blur down the picture.
    static constexpr int kMostRows = 512;
    void column(int x0, int y, int n, int first, const float *weights, int count, Span &out) const;

private:
    template <typename T> void columnOf(const T *data, float k, int x0, int y, int n, int first, const float *weights, int count, Span &out) const;
    template <typename T> void tapOf(const T *data, int x0, int y, int n, float dx, float dy, Span &out, int channels) const;
    template <typename T> void tapAroundOf(const T *data, int x0, int y, int n, float dx, float dy, int ex, int ey, int ew, int eh, Span &out) const;
    int w = 0, h = 0;
    bool opaque = false;
    std::unique_ptr<uchar[]> bytes;
    std::unique_ptr<float[]> floats;
};

// A picture to look up anywhere, for the blurs whose reach or direction
// changes from pixel to pixel: a texel to a 32-bit word, 8 bits a channel,
// with the edges repeated one texel out.
class Texels
{
public:
    static Texels fromBytes(const uchar *bits, qsizetype stride, int w, int h, int r, int g, int b, int a);
    bool isNull() const { return !words; }
    bool isOpaque() const { return opaque; }
    int width() const { return w; }
    int height() const { return h; }
    // The picture at n places (up to a kSpan), in texels: 0 is the first
    // texel's middle. Between four texels, the edges repeated.
    void at(const float *x, const float *y, int n, Span &out, int channels = All) const;

private:
    int w = 0, h = 0;
    bool opaque = false;
    std::unique_ptr<quint32[]> words;
};

// Smooth noise at n places, 0..1: the same hash and curve as valueNoise()
// (fx_stylize.cpp) and mfNoise() (modernfx.glsl).
void noise(const float *x, const float *y, int n, float *out);

void clear(Span &span, int n);
// sum += from * weight.
void add(Span &sum, const Span &from, float weight, int n);
// The same with a weight for each channel.
void add(Span &sum, const Span &from, const float weight[4], int n);
void scale(Span &span, float by, int n);
// The larger of most and from * by.
void most(float *most, const float *from, float by, int n);
// sum += the light above `threshold` (0 to 1), premultiplied; and the same
// not multiplied by alpha.
void addBright(Span &sum, const Span &from, float threshold, float weight, int n);
void addBrightStraight(Span &sum, const Span &from, float threshold, float weight, int n);
// What glows of a span, in place: the light above `threshold` with the most
// of it in alpha or, by alpha, the color where alpha is above it.
void glowing(Span &span, float threshold, bool byAlpha, int n);
// The smaller of each pair, and a plain sum.
void least(float *least, const float *from, int n);
void addTo(float *sum, const float *from, int n);
// cos() and sin() of each angle, within a few turns of 0.
void turns(const float *angle, float *cosine, float *sine, int n);
// Bright pixels count for more: 1 + 6 * brightness^4 (Camera Blur), or
// 1 + boost * 4 once brightness passes from `threshold` (under 1) to 1
// (Bokeh Blur).
// `total` gathers the weights.
void addLens(Span &sum, float *total, const Span &from, int n);
void addBokeh(Span &sum, float *total, const Span &from, float weight, float boost, float threshold, int n);
// Colors like `center` (straight) count for more: exp(-distance^2 * k).
void addAlike(Span &sum, float *total, const Span &from, const Span &center, float k, float weight, int n);
// The premultiplied colors divided by their alpha, in place (black where
// there's none).
void straighten(Span &span, int n);
// 1 where the straight color is `tolerance` or more from the key, else 0.
void keyed(const Span &from, const float key[3], float tolerance, float *out, int n);
// sum += how much steeper than `threshold` the brightness (or the alpha)
// is, from its left, right, upper and lower neighbours.
void addEdges(float *sum, const Span &left, const Span &right, const Span &up, const Span &down, bool alpha, float threshold, int n);
// base + light, no brighter than white; alpha grows with the light.
void addLight(const Span &base, const Span &light, const float tint[3], Span &out, int n);

// For the blurs whose reach changes from pixel to pixel: up to kPlaces
// places of an RGBA picture, in texels (0 is the first texel's middle), for
// one pixel. The colors added up, and the light above `threshold` in them,
// premultiplied, each times its weight.
constexpr int kPlaces = 64;
void sumPlaces(const float *rgba, int w, int h, const float *x, const float *y, int count, float sum[4]);
void sumBrightPlaces(const float *rgba, int w, int h, const float *x, const float *y, const float *weight, float threshold, int count, float sum[3]);

// Red, green, blue, alpha, red ... from a span's four arrays.
void interleave(const Span &from, float *rgba, int n);
// The same as 8 bits a channel, rounded, no color more than its alpha; r,
// g, b and a say where each sits in a texel's four bytes.
void toBytes(const Span &from, uchar *out, int r, int g, int b, int a, int n);

}

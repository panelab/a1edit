#include "hdrsoft.h"

#include "colorlut.h"
#include "compositor.h"
#include "parallel.h"
#include "wideloop.h"

#include <QColor>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace hdrsoft {

namespace {

constexpr float kPeak = 1000.0f; // HLG's nominal display, as videodecoder.cpp
constexpr int kEncodeSteps = 8192;

float hlgToScene(float e)
{
    constexpr float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    e = std::clamp(e, 0.0f, 1.0f);
    return e <= 0.5f ? e * e / 3.0f : (std::exp((e - c) / a) + b) / 12.0f;
}
float sceneToHlg(float l)
{
    constexpr float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    l = std::max(l, 0.0f);
    return l <= 1.0f / 12.0f ? std::sqrt(3.0f * l) : a * std::log(12.0f * l - b) + c;
}

// Tables made once: a 16-bit code to light (PQ nits, HLG scene light), and
// light back to a code, indexed on a power of it so the dark end, where
// both curves are steep, gets most of the entries.
struct Tables {
    std::vector<float> pqNits, hlgScene, pqEncode, hlgEncode, gammaDown, gammaUp, hlgSystem, hlgInverse;
    Tables()
    {
        hlgSystem.resize(kEncodeSteps + 2);
        hlgInverse.resize(kEncodeSteps + 2);
        for (int i = 0; i <= kEncodeSteps + 1; ++i) {
            const float x = std::min(1.0f, float(i) / kEncodeSteps);
            hlgSystem[size_t(i)] = std::pow(std::max(x, 1e-6f), 0.2f);
            hlgInverse[size_t(i)] = x > 0 ? std::pow(x, 1.0f / 1.2f - 1.0f) : 0.0f;
        }
        pqNits.resize(65536);
        hlgScene.resize(65536);
        for (int i = 0; i < 65536; ++i) {
            float v[3] = {i / 65535.0f, 0, 0};
            hdr::decodeHdr(v, VideoFrame::Pq);
            pqNits[size_t(i)] = v[0];
            hlgScene[size_t(i)] = hlgToScene(i / 65535.0f);
        }
        pqEncode.resize(kEncodeSteps + 2);
        hlgEncode.resize(kEncodeSteps + 2);
        gammaDown.resize(kEncodeSteps + 2);
        gammaUp.resize(kEncodeSteps + 2);
        for (int i = 0; i <= kEncodeSteps + 1; ++i) {
            const float x = std::min(1.0f, float(i) / kEncodeSteps);
            float v[3] = {10000.0f * x * x * x * x, 0, 0}; // quartic spacing over 0..10000 nits
            hdr::encodeHdr(v, VideoFrame::Pq);
            pqEncode[size_t(i)] = v[0];
            hlgEncode[size_t(i)] = sceneToHlg(x * x); // square spacing over scene 0..1
            gammaDown[size_t(i)] = std::pow(x, 4.0f / 2.4f); // quartic spacing over 0..1
            gammaUp[size_t(i)] = std::pow(x, 2.4f);
        }
    }
};
const Tables &tables()
{
    static const Tables made;
    return made;
}

float lookup(const std::vector<float> &table, float x)
{
    const float at = std::clamp(x, 0.0f, 1.0f) * kEncodeSteps;
    const int i = int(at);
    const float f = at - float(i);
    return table[size_t(i)] + (table[size_t(i) + 1] - table[size_t(i)]) * f;
}

// Linear 0..1 to the display gamma. The table is indexed on the fourth root:
// spaced evenly in light, its first step alone ran from black to code 6 of
// 255, and shadows came out as straight lines between the entries.
float toGamma(const Tables &t, float x) { return lookup(t.gammaDown, std::sqrt(std::sqrt(std::max(x, 0.0f)))); }

// The curves run on this many pixels at a time, a channel per array, so the
// compiler can do several at once.
constexpr int kBlock = 64;
struct Block {
    alignas(32) float c[3][kBlock];
};

A1_WIDE_LOOP void lookupBlock(const float *table, const float *in, float *out, int n)
{
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i) {
        const float x = in[i] < 0.0f ? 0.0f : in[i];
        const float at = (x > 1.0f ? 1.0f : x) * kEncodeSteps;
        const int k = int(at);
        const float low = table[k];
        out[i] = low + (table[k + 1] - low) * (at - float(k));
    }
}

A1_WIDE_LOOP void fourthRoots(const float *in, float *out, float scale, int n)
{
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i)
        out[i] = std::sqrt(std::sqrt((in[i] > 0.0f ? in[i] : 0.0f) / scale));
}

A1_WIDE_LOOP void weigh(const Block &in, float *y, int n)
{
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i)
        y[i] = 0.2627f * in.c[0][i] + 0.6780f * in.c[1][i] + 0.0593f * in.c[2][i];
}

A1_WIDE_LOOP void scaleBlock(Block &b, const float *gain, float by, int n)
{
    for (float *c : {b.c[0], b.c[1], b.c[2]})
        A1_INDEPENDENT
        for (int i = 0; i < n; ++i)
            c[i] *= by * gain[i];
}

A1_WIDE_LOOP void rootsTimes(float *c, const float *gain, int n)
{
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i)
        c[i] = std::sqrt(c[i] * gain[i]);
}

A1_WIDE_LOOP void toUnits(float *c, float unit, int n)
{
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i)
        c[i] = (c[i] > 0.0f ? c[i] : 0.0f) / unit;
}

// Codes 0..1 into every fourth 16-bit value (one channel of RGBA64).
A1_WIDE_LOOP void storeCodes(const Block &b, quint16 *p, int n)
{
    alignas(32) int v[3][kBlock];
    for (int k = 0; k < 3; ++k)
        A1_INDEPENDENT
        for (int i = 0; i < n; ++i) {
            const float x = b.c[k][i] < 0.0f ? 0.0f : b.c[k][i];
            v[k][i] = int((x > 1.0f ? 1.0f : x) * 65535.0f + 0.5f);
        }
    A1_INDEPENDENT
    for (int i = 0; i < n; ++i) {
        p[i * 4] = quint16(v[0][i]);
        p[i * 4 + 1] = quint16(v[1][i]);
        p[i * 4 + 2] = quint16(v[2][i]);
    }
}

// Code values (0..65535, `step` apart) to light in nits, Rec. 2020.
void decodeBlock(const Tables &t, const quint16 *p, int step, Block &out, int n, int transfer)
{
    if (transfer == colorpipe::AcesCct) {
        for (int i = 0; i < n; ++i) {
            float v[3] = {p[i * step] / 65535.f, p[i * step + 1] / 65535.f, p[i * step + 2] / 65535.f};
            hdr::decodeHdr(v, transfer);
            for (int k = 0; k < 3; ++k)
                out.c[k][i] = v[k];
        }
        return;
    }
    const float *light = (transfer == VideoFrame::Pq ? t.pqNits : t.hlgScene).data();
    for (int i = 0; i < n; ++i) {
        out.c[0][i] = light[p[i * step]];
        out.c[1][i] = light[p[i * step + 1]];
        out.c[2][i] = light[p[i * step + 2]];
    }
    if (transfer == VideoFrame::Pq)
        return;
    alignas(32) float y[kBlock], gain[kBlock];
    weigh(out, y, n);
    lookupBlock(t.hlgSystem.data(), y, gain, n);
    // y^0.2 climbs steeply near zero, where the exact power is kept.
    static const float darkest = std::pow(1e-6f, 0.2f);
    for (int i = 0; i < n; ++i)
        if (y[i] < 1.0f / kEncodeSteps)
            gain[i] = y[i] <= 1e-6f ? darkest : std::pow(y[i], 0.2f);
    scaleBlock(out, gain, kPeak, n);
}

// Light in nits to code values 0..1.
void encodeBlock(const Tables &t, Block &b, int n, int transfer)
{
    if (transfer == colorpipe::AcesCct) {
        for (int i = 0; i < n; ++i) {
            float v[3] = {b.c[0][i], b.c[1][i], b.c[2][i]};
            hdr::encodeHdr(v, transfer);
            for (int k = 0; k < 3; ++k)
                b.c[k][i] = v[k];
        }
        return;
    }
    if (transfer == VideoFrame::Pq) {
        for (float *c : {b.c[0], b.c[1], b.c[2]}) {
            fourthRoots(c, c, 10000.0f, n);
            lookupBlock(t.pqEncode.data(), c, c, n);
        }
        return;
    }
    for (float *c : {b.c[0], b.c[1], b.c[2]})
        toUnits(c, kPeak, n);
    alignas(32) float y[kBlock], gain[kBlock];
    weigh(b, y, n);
    lookupBlock(t.hlgInverse.data(), y, gain, n);
    // The same near zero for yd^(1/1.2 - 1).
    for (int i = 0; i < n; ++i)
        if (y[i] < 1.0f / kEncodeSteps)
            gain[i] = y[i] > 0 ? std::pow(y[i], 1.0f / 1.2f - 1.0f) : 0.0f;
    for (float *c : {b.c[0], b.c[1], b.c[2]}) {
        rootsTimes(c, gain, n);
        lookupBlock(t.hlgEncode.data(), c, c, n);
    }
}

// Light (1 graphics white, Rec. 2020) through the tone map to Rec. 709 at
// the display gamma, 0..1.
void showBlock(const Tables &t, Block &b, int n, const hdr::ToneMap &map)
{
    hdr::toSdrFromLight(b.c[0], b.c[1], b.c[2], n, map);
    for (float *c : {b.c[0], b.c[1], b.c[2]}) {
        fourthRoots(c, c, 1.0f, n);
        lookupBlock(t.gammaDown.data(), c, c, n);
    }
}

quint16 code(float v) { return quint16(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f); }

// Runs f(pixel) over every pixel of a 16-bit picture, in rows across the
// cores.
template <typename F>
void eachPixel(QImage &image, F &&f)
{
    const int w = image.width(), h = image.height();
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            quint16 *p = reinterpret_cast<quint16 *>(bits + y * stride);
            for (int x = 0; x < w; ++x, p += 4)
                f(p, x, y);
        }
    });
}

// The same a run of pixels at a time: f(first pixel, x, y, how many).
template <typename F>
void eachBlock(QImage &image, F &&f)
{
    const int w = image.width(), h = image.height();
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            quint16 *p = reinterpret_cast<quint16 *>(bits + y * stride);
            for (int x = 0; x < w; x += kBlock)
                f(p + x * 4, x, y, std::min(kBlock, w - x));
        }
    });
}

float graphicsWhite() { return std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f); }

QImage premultiplied(QImage straight, bool knownOpaque = false)
{
    // Opaque pictures (decoded video) are the same either way; a YUV frame
    // is known to be, without scanning every pixel to find out.
    bool opaque = true;
    if (knownOpaque) {
        straight.reinterpretAsFormat(QImage::Format_RGBA64_Premultiplied);
        return straight;
    }
    for (int y = 0; y < straight.height() && opaque; ++y) {
        const quint16 *p = reinterpret_cast<const quint16 *>(straight.constScanLine(y));
        for (int x = 0; x < straight.width(); ++x)
            if (p[x * 4 + 3] != 65535) {
                opaque = false;
                break;
            }
    }
    if (opaque) {
        straight.reinterpretAsFormat(QImage::Format_RGBA64_Premultiplied);
        return straight;
    }
    return straight.convertToFormat(QImage::Format_RGBA64_Premultiplied);
}

}

QImage frameToWorking(const VideoFrame &frame, QSize maxSize, int working, const hdr::ToneMap &map)
{
    QImage image = frame.toSignal(maxSize);
    if (image.isNull())
        return {};
    image = image.convertToFormat(QImage::Format_RGBA64);
    const int transfer = frame.format == VideoFrame::RGBA ? int(VideoFrame::Sdr) : frame.transfer;
    if (transfer == working) {
        // The sequence's own transfer: nothing to do.
    } else if (transfer == VideoFrame::Sdr) {
        hdr::sdrImageToHdr(image.bits(), qsizetype(image.width()) * image.height(), working, graphicsWhite());
    } else if (transfer == VideoFrame::Pq || transfer == VideoFrame::Hlg || transfer == colorpipe::AcesCct) {
        const Tables &t = tables();
        eachBlock(image, [&](quint16 *p, int, int, int n) {
            Block b;
            decodeBlock(t, p, 4, b, n, transfer);
            encodeBlock(t, b, n, working);
            storeCodes(b, p, n);
        });
    } else {
        // Camera log: to Rec. 709 as the monitors show it, then lifted.
        const float white = graphicsWhite();
        eachPixel(image, [&](quint16 *p, int, int) {
            float c[3] = {p[0] / 65535.0f, p[1] / 65535.0f, p[2] / 65535.0f};
            hdr::toSdr(c, transfer, map);
            hdr::sdrToHdr(c, working, white);
            p[0] = code(c[0]);
            p[1] = code(c[1]);
            p[2] = code(c[2]);
        });
    }
    return premultiplied(std::move(image), frame.format != VideoFrame::RGBA && frame.format != VideoFrame::RGBA64);
}

// Invert the output shoulder before lifting SDR artwork. Use the same
// Rec. 709 to Rec. 2020 transform as media, without clipping the extra light.
static void liftGraphic(float c[3], int working, const hdr::ToneMap &map)
{
    const float white = graphicsWhite();
    if (!map.inverseGraphics || map.method == hdr::ToneMap::Clip)
        return hdr::sdrToHdr(c, working, white);
    for (int i = 0; i < 3; ++i) c[i] = std::pow(c[i], 2.4f);
    const float knee = std::clamp(map.knee, .3f, .98f);
    const float peak = std::max(1.01f, (kPeak / white - knee) / (1 - knee));
    auto inverse = [&](float y) {
        if (map.method == hdr::ToneMap::Filmic) {
            const float a = 2.51f - 2.43f*y, b = .03f - .59f*y;
            return (std::sqrt(b*b + .56f*a*y) - b) / (1.2f*a);
        }
        if (y <= knee) return y;
        const float t = (y - knee) / (1 - knee);
        return knee + (1 - knee)*2*t / (1 - t + std::sqrt((1-t)*(1-t) + 4*t/(peak*peak)));
    };
    if (map.method == hdr::ToneMap::ByChannel || map.method == hdr::ToneMap::Filmic) {
        for (int i = 0; i < 3; ++i) c[i] = inverse(c[i]);
    } else {
        const float m = map.method == hdr::ToneMap::HuePreserve ? .2126f*c[0]+.7152f*c[1]+.0722f*c[2] : std::max({c[0],c[1],c[2]});
        if (m > knee) {
            const float scale = inverse(m) / m;
            for (int i = 0; i < 3; ++i) c[i] *= scale;
        }
    }
    const float r = c[0]*white, g = c[1]*white, b = c[2]*white;
    c[0] = .6274f*r + .3293f*g + .0433f*b;
    c[1] = .0691f*r + .9195f*g + .0114f*b;
    c[2] = .0164f*r + .0880f*g + .8956f*b;
    hdr::encodeHdr(c, working);
}

QImage sdrToWorking(const QImage &sdr, int working, bool keep, const hdr::ToneMap &map)
{
    // Titles, captions and graphics are the same cached QImage frame after
    // frame: the lifted copy is kept (per thread, the last few, by cache
    // key, working space and graphics white) instead of converting the
    // whole picture to 16 bits and lifting it every frame.
    struct Entry { qint64 key; int working; float white; hdr::ToneMap map; QImage lifted; };
    thread_local QList<Entry> recent;
    const float white = graphicsWhite();
    const qint64 key = sdr.cacheKey();
    for (qsizetype i = 0; keep && i < recent.size(); ++i)
        if (recent[i].key == key && recent[i].working == working && recent[i].white == white && recent[i].map == map) {
            if (i > 0)
                recent.move(i, 0);
            return recent.first().lifted;
        }
    QImage image = sdr.convertToFormat(QImage::Format_RGBA64);
    if (map.inverseGraphics) {
        eachPixel(image, [&](quint16 *p, int, int) {
            if (!p[3]) return;
            float rgb[3] = {p[0]/65535.f, p[1]/65535.f, p[2]/65535.f};
            liftGraphic(rgb, working, map);
            for (int k = 0; k < 3; ++k) p[k] = code(rgb[k]);
        });
    } else {
        hdr::sdrImageToHdr(image.bits(), qsizetype(image.width()) * image.height(), working, white);
    }
    QImage lifted = premultiplied(std::move(image));
    if (!keep)
        return lifted;
    // Up to 64 MB a thread (four 1080p pictures at 16 bits).
    recent.prepend({key, working, white, map, lifted});
    qint64 bytes = 0;
    for (qsizetype i = 0; i < recent.size(); ++i) {
        bytes += recent[i].lifted.sizeInBytes();
        if (i > 0 && bytes > (64LL << 20)) {
            recent.resize(i);
            break;
        }
    }
    return lifted;
}

QColor colorToWorking(const QColor &sdr, int working, const hdr::ToneMap &map)
{
    float c[3] = {float(sdr.redF()), float(sdr.greenF()), float(sdr.blueF())};
    liftGraphic(c, working, map);
    return QColor::fromRgba64(code(c[0]), code(c[1]), code(c[2]), sdr.rgba64().alpha());
}

void grade(QImage &image, const ColorParams &c, int working)
{
    if (image.format() != QImage::Format_RGBA64_Premultiplied)
        image = image.convertToFormat(QImage::Format_RGBA64_Premultiplied);
    const float white = c.hdrWhite > 0 ? c.hdrWhite : graphicsWhite();
    const float gain = std::exp2(c.exposure) * std::exp2(c.hdrSpecular / 100.0f);
    const float top = c.hdrPeak > 0 ? std::max(c.hdrPeak / white - 1.0f, 0.001f) : 0.0f;
    const Tables &t = tables();
    const int w = image.width(), h = image.height();
    const float aspect = float(w) / std::max(1, h);
    eachBlock(image, [&](quint16 *px, int x0, int y, int n) {
        quint16 in[kBlock * 3];
        for (int i = 0; i < n; ++i) {
            const quint16 *p = px + i * 4;
            const bool opaque = p[3] == 65535 || p[3] == 0;
            const float un = opaque ? 1.0f : 1.0f / (p[3] / 65535.0f);
            for (int k = 0; k < 3; ++k)
                in[i * 3 + k] = opaque ? p[k] : code(p[k] / 65535.0f * un);
        }
        Block light, base, above;
        decodeBlock(t, in, 3, light, n, working);
        // Up to HDR White graded as SDR (gamma-encoded for the sliders);
        // above it scaled by Exposure and HDR Specular.
        for (int k = 0; k < 3; ++k) {
            for (int i = 0; i < n; ++i) {
                const float v = light.c[k][i] / white;
                base.c[k][i] = std::min(v, 1.0f);
                above.c[k][i] = std::max(v - 1.0f, 0.0f);
            }
            fourthRoots(base.c[k], base.c[k], 1.0f, n);
            lookupBlock(t.gammaDown.data(), base.c[k], base.c[k], n);
        }
        if (working == colorpipe::AcesCct) {
            // Run the controls in AP1. Keep the highlight split and look
            // conversion in the common linear Rec. 2020 domain.
            for (int i = 0; i < n; ++i) {
                const float r = lookup(t.gammaUp, base.c[0][i]), g = lookup(t.gammaUp, base.c[1][i]), b = lookup(t.gammaUp, base.c[2][i]);
                base.c[0][i] = toGamma(t, .974903f*r + .019578f*g + .005519f*b);
                base.c[1][i] = toGamma(t, .002170f*r + .995587f*g + .002243f*b);
                base.c[2][i] = toGamma(t, .004781f*r + .024553f*g + .970666f*b);
            }
        }
        gradeColors(base.c[0], base.c[1], base.c[2], n, c);
        if (working == colorpipe::AcesCct) {
            for (int i = 0; i < n; ++i) {
                const float r = lookup(t.gammaUp, base.c[0][i]), g = lookup(t.gammaUp, base.c[1][i]), b = lookup(t.gammaUp, base.c[2][i]);
                base.c[0][i] = toGamma(t, 1.025816f*r - .020030f*g - .005786f*b);
                base.c[1][i] = toGamma(t, -.002225f*r + 1.004534f*g - .002309f*b);
                base.c[2][i] = toGamma(t, -.004997f*r - .025311f*g + 1.030308f*b);
            }
        }
        if (c.lut) {
            // Display looks expect Rec. 709. Apply only their delta, retaining
            // wide-gamut residuals and the separate highlight component.
            for (int i = 0; i < n; ++i) {
                const float r = lookup(t.gammaUp, base.c[0][i]), g = lookup(t.gammaUp, base.c[1][i]), b = lookup(t.gammaUp, base.c[2][i]);
                float sample[3] = {1.6605f*r-.5876f*g-.0728f*b, -.1246f*r+1.1329f*g-.0083f*b, -.0182f*r-.1006f*g+1.1187f*b};
                float before[3];
                for (int k = 0; k < 3; ++k) {
                    before[k] = std::clamp(sample[k], 0.f, 1.f);
                    sample[k] = toGamma(t, before[k]);
                }
                c.lut->apply(sample[0], sample[1], sample[2]);
                for (int k = 0; k < 3; ++k) sample[k] = lookup(t.gammaUp, sample[k]) - before[k];
                base.c[0][i] = toGamma(t, r + .6274f*sample[0]+.3293f*sample[1]+.0433f*sample[2]);
                base.c[1][i] = toGamma(t, g + .0691f*sample[0]+.9195f*sample[1]+.0114f*sample[2]);
                base.c[2][i] = toGamma(t, b + .0164f*sample[0]+.0880f*sample[1]+.8956f*sample[2]);
            }
        }
        for (int k = 0; k < 3; ++k) {
            lookupBlock(t.gammaUp.data(), base.c[k], base.c[k], n);
            for (int i = 0; i < n; ++i) {
                float v = base.c[k][i] + above.c[k][i] * gain;
                if (top > 0 && v > 1.0f)
                    v = 1.0f + top * (1.0f - std::exp(-(v - 1.0f) / top));
                light.c[k][i] = v * white;
            }
        }
        if (c.vignette != 0)
            for (int i = 0; i < n; ++i) {
                const float vignette = colorVignette((x0 + i + 0.5f) / w, (y + 0.5f) / h, c, aspect);
                for (int k = 0; k < 3; ++k)
                    light.c[k][i] *= vignette;
            }
        encodeBlock(t, light, n, working);
        for (int i = 0; i < n; ++i) {
            quint16 *p = px + i * 4;
            const float a = p[3] / 65535.0f;
            for (int k = 0; k < 3; ++k)
                p[k] = code(light.c[k][i] * a); // a clear pixel stays clear
        }
    });
}

// Straight alpha for a premultiplied composite. An opaque one, nearly every
// frame, is the same either way and keeps its memory.
static QImage straightened(QImage image)
{
    if (image.format() != QImage::Format_RGBA64_Premultiplied)
        return std::move(image).convertToFormat(QImage::Format_RGBA64);
    std::atomic<bool> opaque{true};
    const QImage &seen = image;
    parallelFor(seen.height(), qint64(seen.width()) * seen.height(), [&](int first, int last) {
        for (int y = first; y < last && opaque.load(std::memory_order_relaxed); ++y) {
            const quint16 *p = reinterpret_cast<const quint16 *>(seen.constScanLine(y));
            quint16 all = 65535;
            for (int x = 0; x < seen.width(); ++x)
                all &= p[x * 4 + 3];
            if (all != 65535)
                opaque = false;
        }
    });
    if (opaque) {
        image.reinterpretAsFormat(QImage::Format_RGBA64);
        return image;
    }
    return std::move(image).convertToFormat(QImage::Format_RGBA64);
}

QImage toOutput(QImage composite, int working, int output, const hdr::ToneMap &map)
{
    QImage image = straightened(std::move(composite));
    if (output == working)
        return image;
    const Tables &t = tables();
    const float white = graphicsWhite();
    eachBlock(image, [&](quint16 *p, int, int, int n) {
        Block b;
        decodeBlock(t, p, 4, b, n, working);
        if (output == 0) {
            // Light from the tables, the tone map, then the display gamma
            // from a table too: hdr::toSdr without its powers.
            for (float *c : {b.c[0], b.c[1], b.c[2]})
                for (int i = 0; i < n; ++i)
                    c[i] /= white;
            showBlock(t, b, n, map);
        } else {
            encodeBlock(t, b, n, output);
        }
        storeCodes(b, p, n);
    });
    return image;
}

void showRow(const quint16 *in, uchar *out, int width, int transfer, const hdr::ToneMap &map)
{
    const Tables &t = tables();
    const float white = graphicsWhite();
    for (int x = 0; x < width; x += kBlock, in += kBlock * 4, out += kBlock * 4) {
        const int n = std::min(kBlock, width - x);
        Block b;
        decodeBlock(t, in, 4, b, n, transfer);
        for (float *c : {b.c[0], b.c[1], b.c[2]})
            for (int i = 0; i < n; ++i)
                c[i] /= white;
        showBlock(t, b, n, map);
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k)
                out[i * 4 + k] = uchar(b.c[k][i] * 255.0f + 0.5f);
            out[i * 4 + 3] = 255;
        }
    }
}

}

#include "hdrsoft.h"

#include "colorlut.h"
#include "compositor.h"
#include "parallel.h"

#include <QColor>
#include <algorithm>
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
            gammaDown[size_t(i)] = std::pow(x, 1.0f / 2.4f);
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

// Code values (0..65535) to light in nits, Rec. 2020.
void decode(const quint16 in[3], float out[3], int transfer)
{
    const Tables &t = tables();
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            out[i] = t.pqNits[in[i]];
        return;
    }
    for (int i = 0; i < 3; ++i)
        out[i] = t.hlgScene[in[i]];
    const float y = 0.2627f * out[0] + 0.6780f * out[1] + 0.0593f * out[2];
    // y^0.2 from a table (a pow per pixel before).
    const float gain = kPeak * (y < 1.0f / kEncodeSteps ? std::pow(std::max(y, 1e-6f), 0.2f) : lookup(t.hlgSystem, std::min(y, 1.0f)));
    for (int i = 0; i < 3; ++i)
        out[i] *= gain;
}

// Light in nits to code values 0..1.
void encode(float rgb[3], int transfer)
{
    const Tables &t = tables();
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            rgb[i] = lookup(t.pqEncode, std::sqrt(std::sqrt(std::max(rgb[i], 0.0f) / 10000.0f)));
        return;
    }
    float d[3] = {std::max(rgb[0], 0.0f) / kPeak, std::max(rgb[1], 0.0f) / kPeak, std::max(rgb[2], 0.0f) / kPeak};
    const float yd = 0.2627f * d[0] + 0.6780f * d[1] + 0.0593f * d[2];
    // yd^(1/1.2 - 1) from a table near zero it climbs steeply, so the
    // smallest values keep the exact pow.
    const float gain = yd > 0 ? (yd < 1.0f / kEncodeSteps ? std::pow(yd, 1.0f / 1.2f - 1.0f) : lookup(t.hlgInverse, std::min(yd, 1.0f))) : 0.0f;
    for (int i = 0; i < 3; ++i)
        rgb[i] = lookup(t.hlgEncode, std::sqrt(d[i] * gain));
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
    } else if (transfer == VideoFrame::Pq || transfer == VideoFrame::Hlg) {
        eachPixel(image, [&](quint16 *p, int, int) {
            float l[3];
            decode(p, l, transfer);
            encode(l, working);
            p[0] = code(l[0]);
            p[1] = code(l[1]);
            p[2] = code(l[2]);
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
    return premultiplied(std::move(image), frame.format != VideoFrame::RGBA);
}

QImage sdrToWorking(const QImage &sdr, int working, bool keep)
{
    // Titles, captions and graphics are the same cached QImage frame after
    // frame: the lifted copy is kept (per thread, the last few, by cache
    // key, working space and graphics white) instead of converting the
    // whole picture to 16 bits and lifting it every frame.
    struct Entry { qint64 key; int working; float white; QImage lifted; };
    thread_local QList<Entry> recent;
    const float white = graphicsWhite();
    const qint64 key = sdr.cacheKey();
    for (qsizetype i = 0; keep && i < recent.size(); ++i)
        if (recent[i].key == key && recent[i].working == working && recent[i].white == white) {
            if (i > 0)
                recent.move(i, 0);
            return recent.first().lifted;
        }
    QImage image = sdr.convertToFormat(QImage::Format_RGBA64);
    hdr::sdrImageToHdr(image.bits(), qsizetype(image.width()) * image.height(), working, white);
    QImage lifted = premultiplied(std::move(image));
    if (!keep)
        return lifted;
    // Up to 64 MB a thread (four 1080p pictures at 16 bits).
    recent.prepend({key, working, white, lifted});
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

QColor colorToWorking(const QColor &sdr, int working)
{
    float c[3] = {float(sdr.redF()), float(sdr.greenF()), float(sdr.blueF())};
    hdr::sdrToHdr(c, working, graphicsWhite());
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
    eachPixel(image, [&](quint16 *p, int x, int y) {
        const float a = p[3] / 65535.0f;
        if (a <= 0)
            return;
        const bool opaque = p[3] == 65535;
        const float un = 1.0f / a;
        const quint16 in[3] = {opaque ? p[0] : code(p[0] / 65535.0f * un), opaque ? p[1] : code(p[1] / 65535.0f * un),
                               opaque ? p[2] : code(p[2] / 65535.0f * un)};
        float l[3];
        decode(in, l, working);
        // Up to HDR White graded as SDR (gamma-encoded for the sliders);
        // above it scaled by Exposure and HDR Specular.
        float base[3], above[3];
        for (int i = 0; i < 3; ++i) {
            const float v = l[i] / white;
            base[i] = lookup(t.gammaDown, std::min(v, 1.0f));
            above[i] = std::max(v - 1.0f, 0.0f);
        }
        gradeColor(base[0], base[1], base[2], c);
        if (c.lut)
            c.lut->apply(base[0], base[1], base[2]);
        const float vignette = c.vignette != 0 ? colorVignette((x + 0.5f) / w, (y + 0.5f) / h, c, aspect) : 1.0f;
        for (int i = 0; i < 3; ++i) {
            float v = lookup(t.gammaUp, base[i]) + above[i] * gain;
            if (top > 0 && v > 1.0f)
                v = 1.0f + top * (1.0f - std::exp(-(v - 1.0f) / top));
            l[i] = v * vignette * white;
        }
        encode(l, working);
        p[0] = code(l[0] * a);
        p[1] = code(l[1] * a);
        p[2] = code(l[2] * a);
    });
}

QImage toOutput(const QImage &composite, int working, int output, const hdr::ToneMap &map)
{
    QImage image = composite.convertToFormat(QImage::Format_RGBA64);
    if (output == working)
        return image;
    const Tables &t = tables();
    const float white = graphicsWhite();
    eachPixel(image, [&](quint16 *p, int, int) {
        if (output == 0) {
            // Light from the tables, the tone map, then the display gamma
            // from a table too: hdr::toSdr without its powers.
            float l[3];
            decode(p, l, working);
            for (float &v : l)
                v /= white;
            hdr::toSdrFromLight(l, map);
            p[0] = code(lookup(t.gammaDown, l[0]));
            p[1] = code(lookup(t.gammaDown, l[1]));
            p[2] = code(lookup(t.gammaDown, l[2]));
            return;
        }
        float l[3];
        decode(p, l, working);
        encode(l, output);
        p[0] = code(l[0]);
        p[1] = code(l[1]);
        p[2] = code(l[2]);
    });
    return image;
}

}

#include "motionblur.h"
#include "parallel.h"

#include "behaviors.h"
#include "parenting.h"
#include "timelinestate.h"

#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace motionblur {

namespace {

// The software renderer redraws the whole layer for every sample, so it
// keeps to fewer of them than the GPU does.
constexpr int kSoftwareSamples = 12;

QPointF rotated(QPointF p, double degrees)
{
    const double r = qDegreesToRadians(degrees), c = std::cos(r), s = std::sin(r);
    return {p.x() * c - p.y() * s, p.x() * s + p.y() * c};
}

// The layer's four corners in sequence pixels, as both renderers place it:
// about the pivot (center plus anchor), turned, then offset by the anchor.
std::array<QPointF, 4> corners(const Placement &s)
{
    const QPointF pivot = s.center + s.anchor;
    const double w = s.size.width() / 2, h = s.size.height() / 2;
    std::array<QPointF, 4> out;
    const QPointF local[4] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
    for (int i = 0; i < 4; ++i)
        out[i] = pivot + rotated(local[i] - s.anchor, s.rotation);
    return out;
}

Layer::Sample sampleFrom(const Pose &base, const Pose &at)
{
    Layer::Sample s;
    s.offset = at.position - base.position;
    s.scaleX = std::abs(base.scaleX) > 1e-9 ? at.scaleX / base.scaleX : 1;
    s.scaleY = std::abs(base.scaleY) > 1e-9 ? at.scaleY / base.scaleY : 1;
    s.rotation = at.rotation - base.rotation;
    s.anchorOffset = at.anchor - base.anchor;
    return s;
}

}

Placement place(const Layer &layer, const Layer::Sample &sample)
{
    return {layer.center + sample.offset, QSizeF(layer.size.width() * sample.scaleX, layer.size.height() * sample.scaleY),
            layer.rotation + sample.rotation, layer.anchor + sample.anchorOffset};
}

bool switchedOn(const Clip &clip) { return clip.item.value(switchKey()).toBool(); }

QVector<double> offsets(double angle, double phase, int count)
{
    QVector<double> out;
    if (count <= 0 || angle <= 0)
        return out;
    out.reserve(count);
    for (int i = 0; i < count; ++i)
        out.append((phase + angle * (i + 0.5) / count) / 360.0);
    return out;
}

Pose pose(const Clip &clip, double time, double seconds, double fps, int parts)
{
    Pose p;
    if (parts & MotionPart) {
        if (const Effect *motion = clip.effect("motion"); motion && motion->enabled) {
            const double scale = motion->param("scale", time) / 100;
            p.position = QPointF(motion->param("x", time), motion->param("y", time));
            p.scaleY = scale;
            p.scaleX = motion->param("uniform", time) >= 0.5 ? scale : motion->param("scaleWidth", time) / 100;
            p.rotation = motion->param("rotation", time);
            p.anchor = QPointF(motion->param("anchorX", time), motion->param("anchorY", time));
        }
    }
    if (parts & TransformPart)
        for (const Effect &effect : clip.effects)
            if (effect.enabled && effect.type == "transform") {
                p.position += QPointF(effect.param("x", time), effect.param("y", time));
                const double scale = effect.param("scale", time) / 100;
                p.scaleX *= scale;
                p.scaleY *= scale;
                p.rotation += effect.param("rotation", time);
            }
    if (parts & BehaviorPart) {
        const behaviors::Change change = behaviors::combined(clip, seconds, clip.duration / std::max(1e-6, fps));
        p.position += change.offset;
        p.scaleX *= change.scale;
        p.scaleY *= change.scale;
        p.rotation += change.rotation;
    }
    return p;
}

Layer::Sample poseChange(const TimelineState &state, const Clip &clip, double frame, double time, double offset)
{
    const double fps = state.fps();
    const double seconds = (frame - clip.start) / fps;
    const int parts = MotionPart | TransformPart | BehaviorPart;
    const Pose base = pose(clip, time, seconds, fps, parts);
    const double then = time + (clip.sourceAt(frame + offset) - clip.sourceAt(frame));
    return sampleFrom(base, pose(clip, then, seconds + offset / fps, fps, parts));
}

int adaptiveCount(double travel, int minimum, int limit)
{
    if (!(travel >= 0.5))
        return 0;
    limit = std::max(2, limit);
    minimum = std::clamp(minimum, 2, limit);
    return std::clamp(int(std::ceil(travel)), minimum, limit);
}

void apply(const TimelineState &state, const Clip &clip, double frame, double time, double scale, int cap, Layer *layer)
{
    if (!layer || layer->kind == Layer::Transition || (clip.holdAt >= 0 && clip.holdFilters))
        return;
    const SequenceSettings &settings = state.settings;
    // The switch blurs everything that moves the layer at the sequence's
    // shutter; without it a Transform effect can still blur its own move,
    // at the sequence's shutter or its own angle.
    int parts = 0;
    double angle = settings.shutterAngle, phase = settings.shutterPhase;
    if (switchedOn(clip)) {
        parts = MotionPart | TransformPart | BehaviorPart;
    } else {
        for (const Effect &effect : clip.effects)
            if (effect.enabled && effect.type == "transform") {
                const bool comp = effect.param("compShutter", time) >= 0.5;
                const double own = effect.param("shutterAngle", time);
                if (comp || own > 0) {
                    parts = TransformPart;
                    if (!comp) {
                        angle = own;
                        phase = -own / 2;
                    }
                }
            }
    }
    if (!parts || angle <= 0)
        return;
    const double fps = state.fps();
    const double seconds = (frame - clip.start) / fps;
    const double shown = clip.sourceAt(frame);
    auto poseAt = [&](double offset) {
        const double t = time + (clip.sourceAt(frame + offset) - shown);
        return pose(clip, t, seconds + offset / fps, fps, parts);
    };
    const Pose base = poseAt(0);
    // A parent's move blurs the child too (parenting.cpp): the parent's
    // change since the frame, applied on top of the layer's own.
    const bool parented = parts & MotionPart && clip.item.value(parenting::parentKey()).toInt() > 0;
    const parenting::Delta parentNow = parented ? parenting::delta(state, clip, frame) : parenting::Delta();
    bool invertible = false;
    const QTransform parentBack = parentNow.map.inverted(&invertible);
    auto sampleAt = [&](double offset) {
        Layer::Sample s = sampleFrom(base, poseAt(offset));
        if (!parentNow.active || !invertible)
            return s;
        const parenting::Delta then = parenting::delta(state, clip, frame + offset);
        const QPointF pivot = layer->center + layer->anchor + s.offset;
        s.offset += (parentBack * then.map).map(pivot) - pivot;
        s.rotation += then.rotation - parentNow.rotation;
        s.scaleX *= std::abs(parentNow.scaleX) > 1e-9 ? then.scaleX / parentNow.scaleX : 1;
        s.scaleY *= std::abs(parentNow.scaleY) > 1e-9 ? then.scaleY / parentNow.scaleY : 1;
        return s;
    };

    // How far the layer's corners travel while the shutter is open, in
    // output pixels, measured over a few probes along the way.
    const QVector<double> probes = offsets(angle, phase, 8);
    double travel = 0;
    std::array<QPointF, 4> previous{};
    for (int i = 0; i < probes.size(); ++i) {
        const std::array<QPointF, 4> now = corners(place(*layer, sampleAt(probes[i])));
        if (i > 0) {
            double most = 0;
            for (int c = 0; c < 4; ++c)
                most = std::max(most, std::hypot(now[c].x() - previous[c].x(), now[c].y() - previous[c].y()));
            travel += most;
        }
        previous = now;
    }
    // The probes cover the middle of the shutter; stretch to its full span.
    travel *= scale * double(probes.size()) / std::max(1, int(probes.size()) - 1);
    int count = adaptiveCount(travel, settings.blurSamples, settings.blurSampleLimit);
    if (cap > 0)
        count = std::min(count, std::max(2, cap));
    if (count < 2)
        return;
    layer->motionSamples.clear();
    layer->motionSamples.reserve(count);
    for (const double offset : offsets(angle, phase, count))
        layer->motionSamples.append(sampleAt(offset));
}

Layer flattened(const Layer &layer, const FrameLayers &frame, QSize size)
{
    Layer flat;
    flat.kind = Layer::Image;
    flat.size = QSizeF(frame.width, frame.height);
    flat.center = QPointF(frame.width / 2.0, frame.height / 2.0);
    flat.opacity = layer.opacity;
    flat.blend = layer.blend;
    flat.matte = layer.matte;
    flat.matteLuma = layer.matteLuma;
    flat.matteInvert = layer.matteInvert;
    if (size.isEmpty() || layer.motionSamples.isEmpty())
        return flat;
    QVector<Layer::Sample> samples = layer.motionSamples;
    if (samples.size() > kSoftwareSamples) {
        QVector<Layer::Sample> fewer;
        for (int i = 0; i < kSoftwareSamples; ++i)
            fewer.append(samples[(i * 2 + 1) * samples.size() / (2 * kSoftwareSamples)]);
        samples = fewer;
    }
    const int w = size.width(), h = size.height();
    Layer base = layer;
    base.motionSamples.clear();
    base.matte.reset();
    base.opacity = 1;
    base.blend = 0;
    // A video frame made a picture once, at the size the sharp render
    // draws it, rather than again for every sample (swscale was 40% of a
    // blurred 1080p frame). Not with source effects (sized in the frame's
    // own pixels) or HDR (tone mapped on the way): those stay as they were.
    if (base.kind == Layer::Frame && base.frame && !base.source.active() && base.frame->transfer == VideoFrame::Sdr) {
        const double sx = double(w) / qMax(1, frame.width), sy = double(h) / qMax(1, frame.height);
        const QSize pixels = QSizeF(base.size.width() * sx, base.size.height() * sy).toSize().expandedTo(QSize(1, 1));
        const QImage picture = base.frame->toImage(pixels, base.toneMap).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        if (!picture.isNull()) {
            base.kind = Layer::Image;
            base.image = picture;
            base.frame.reset();
        }
    }
    // Sums of up to kSoftwareSamples 8-bit values: 16 bits hold them, and
    // add four to a pixel in one go where floats took four.
    static_assert(kSoftwareSamples * 255 <= 65535);
    std::vector<quint16> sum(size_t(w) * h * 4, 0);
    for (const Layer::Sample &s : samples) {
        FrameLayers one;
        one.width = frame.width;
        one.height = frame.height;
        one.transparent = true;
        Layer alone = base;
        const Placement at = place(layer, s);
        alone.center = at.center;
        alone.size = at.size;
        alone.rotation = at.rotation;
        alone.anchor = at.anchor;
        one.layers.append(alone);
        const QImage image = Compositor::flatten(one, size).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        // Rows over the cores (each pixel's sum adds up in the same order).
        quint16 *const total = sum.data();
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                // Byte by byte: B, G, R, A in memory on little-endian,
                // A, R, G, B on big; the average below reads them as QRgb.
                const uchar *line = image.constScanLine(y);
                quint16 *out = total + size_t(y) * w * 4;
                for (int i = 0; i < w * 4; ++i)
                    out[i] += line[i];
            }
        });
    }
    QImage average(size, QImage::Format_ARGB32_Premultiplied);
    const int n = int(samples.size());
    uchar *const bits = average.bits();
    const qsizetype stride = average.bytesPerLine();
    // Every sum's average, rounded to nearest as lround did: a table read
    // per byte where a division was.
    std::array<uchar, kSoftwareSamples * 255 + 1> mean{};
    for (int v = 0; v <= n * 255; ++v)
        mean[size_t(v)] = uchar((v + n / 2) / n);
    parallelFor(h, qint64(w) * h * 4, [&](int first, int last) {
        // A color no more than its alpha.
        for (int y = first; y < last; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(bits + y * stride);
            const quint16 *in = sum.data() + size_t(y) * w * 4;
            for (int x = 0; x < w; ++x, in += 4) {
                // The same bytes summed: read back as the QRgb they were.
                QRgb packed;
                uchar *c = reinterpret_cast<uchar *>(&packed);
                for (int k = 0; k < 4; ++k)
                    c[k] = mean[in[k]];
                const int a = qAlpha(packed);
                line[x] = qRgba(std::min(qRed(packed), a), std::min(qGreen(packed), a), std::min(qBlue(packed), a), a);
            }
        }
    });
    flat.image = average;
    return flat;
}

}

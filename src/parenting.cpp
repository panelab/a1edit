#include "parenting.h"

#include "compositor.h"
#include "effects.h"
#include "motionblur.h"
#include "timelinestate.h"

#include <QVariantMap>
#include <algorithm>
#include <array>
#include <cmath>

namespace parenting {

namespace {

constexpr int kMaxDepth = 16;

QTransform frameTransform(const Pose &p)
{
    QTransform t;
    t.translate(p.pivot.x(), p.pivot.y());
    t.rotate(p.rotation);
    t.scale(p.scaleX, p.scaleY);
    return t;
}

}

Pose poseOf(const TimelineState &state, const Clip &clip, double frame, int depth)
{
    // A parent outside its own span holds its first or last pose.
    const double at = std::clamp(frame, double(clip.start), double(std::max(clip.start, clip.end() - 1)));
    const double fps = state.fps();
    // The parent's own pose, kept for the last few (clip, time) asked on this
    // thread: motion blur asks for every shutter sample of every child, and
    // each ancestor's pose was worked out again each time. The entry holds
    // a copy of the clip's effects, so it can't be confused with another
    // clip's after this one is freed.
    struct Cached {
        int id = 0;
        double at = 0, fps = 0;
        qint64 start = 0, in = 0, duration = 0;
        double speed = 1;
        bool reverse = false;
        double holdAt = -1;
        QVector<Effect> effects;
        QVariantMap item;
        motionblur::Pose pose;
    };
    thread_local std::array<Cached, 32> cache;
    thread_local int next = 0;
    const Cached *hit = nullptr;
    for (const Cached &c : cache)
        if (c.id == clip.id && c.at == at && c.fps == fps && c.start == clip.start && c.in == clip.in && c.duration == clip.duration
            && c.speed == clip.speed && c.reverse == clip.reverse && c.holdAt == double(clip.holdAt) && c.effects.isSharedWith(clip.effects)
            && c.item.isSharedWith(clip.item)) {
            hit = &c;
            break;
        }
    motionblur::Pose own;
    if (hit) {
        own = hit->pose;
    } else {
        own = motionblur::pose(clip, clip.sourceAt(at), (at - clip.start) / fps, fps,
                               motionblur::MotionPart | motionblur::TransformPart | motionblur::BehaviorPart);
        cache[size_t(next)] = {clip.id, at, fps, clip.start, clip.in, clip.duration, clip.speed, clip.reverse, double(clip.holdAt), clip.effects,
                               clip.item, own};
        next = (next + 1) % int(cache.size());
    }
    Pose p;
    p.pivot = QPointF(state.width / 2.0, state.height / 2.0) + own.position + own.anchor;
    p.rotation = own.rotation;
    p.scaleX = own.scaleX;
    p.scaleY = own.scaleY;
    const Delta up = delta(state, clip, frame, depth + 1);
    if (up.active) {
        p.pivot = up.map.map(p.pivot);
        p.rotation += up.rotation;
        p.scaleX *= up.scaleX;
        p.scaleY *= up.scaleY;
    }
    return p;
}

Delta delta(const TimelineState &state, const Clip &clip, double frame, int depth)
{
    Delta d;
    const auto parentIt = clip.item.constFind(parentKey());
    if (parentIt == clip.item.constEnd())
        return d; // most clips: one lookup, nothing converted
    const int parentId = parentIt->toInt();
    if (parentId <= 0 || parentId == clip.id || depth > kMaxDepth)
        return d;
    const Clip *parent = state.find(parentId);
    if (!parent)
        return d;
    const QVariantMap rest = clip.item.value(restKey()).toMap();
    Pose then;
    then.pivot = QPointF(rest.value("x").toDouble(), rest.value("y").toDouble());
    then.rotation = rest.value("rotation").toDouble();
    then.scaleX = rest.value("scaleX", 1.0).toDouble();
    then.scaleY = rest.value("scaleY", 1.0).toDouble();
    if (std::abs(then.scaleX) < 1e-9 || std::abs(then.scaleY) < 1e-9)
        return d;
    const Pose now = poseOf(state, *parent, frame, depth);
    bool invertible = false;
    const QTransform back = frameTransform(then).inverted(&invertible);
    if (!invertible)
        return d;
    d.active = true;
    d.map = back * frameTransform(now);
    d.rotation = now.rotation - then.rotation;
    d.scaleX = now.scaleX / then.scaleX;
    d.scaleY = now.scaleY / then.scaleY;
    return d;
}

void apply(const Delta &delta, Layer *layer)
{
    if (!delta.active || !layer)
        return;
    const QPointF pivot = delta.map.map(layer->center + layer->anchor);
    layer->center = pivot - layer->anchor;
    layer->rotation += delta.rotation;
    layer->size = QSizeF(layer->size.width() * delta.scaleX, layer->size.height() * delta.scaleY);
}

bool wouldCycle(const TimelineState &state, int child, int parent)
{
    for (int id = parent, steps = 0; id > 0 && steps <= kMaxDepth; ++steps) {
        if (id == child)
            return true;
        const Clip *clip = state.find(id);
        id = clip ? clip->item.value(parentKey()).toInt() : 0;
    }
    return false;
}

namespace {

// Moves a Motion property by `add`, or scales it by `times`, keys and all.
void adjust(Effect &motion, const QString &key, double time, double add, double times)
{
    if (!motion.params.contains(key))
        motion.params[key] = Param{motion.param(key, time), {}};
    Param &param = motion.params[key];
    param.value = param.value * times + add;
    for (Keyframe &k : param.keys) {
        k.value = k.value * times + add;
        k.inSpeed *= times;
        k.outSpeed *= times;
    }
}

// Before a link breaks or changes: the child's own Motion takes over what
// the parent added at `frame`, so it stays where it is seen there (its own
// animation moved along, not baked).
void keepSeen(TimelineState &state, Clip *clip, double frame)
{
    const Delta up = delta(state, *clip, frame);
    if (!up.active)
        return;
    const Pose seen = poseOf(state, *clip, frame);
    Effect *motion = clip->effect("motion");
    if (!motion) {
        clip->effects.prepend(effects::make("motion"));
        motion = &clip->effects.first();
    }
    const double time = clip->sourceAt(std::clamp(frame, double(clip->start), double(std::max(clip->start, clip->end() - 1))));
    const QPointF own = up.map.inverted().map(seen.pivot);
    adjust(*motion, "x", time, seen.pivot.x() - own.x(), 1);
    adjust(*motion, "y", time, seen.pivot.y() - own.y(), 1);
    adjust(*motion, "rotation", time, up.rotation, 1);
    if (motion->param("uniform", time) >= 0.5 && std::abs(up.scaleX - up.scaleY) < 1e-9) {
        adjust(*motion, "scale", time, 0, up.scaleY);
    } else {
        if (motion->param("uniform", time) >= 0.5) {
            // Uneven: Scale Width takes the width's part.
            adjust(*motion, "scaleWidth", time, motion->param("scale", time) - motion->param("scaleWidth", time), 1);
            adjust(*motion, "uniform", time, 0, 0);
        }
        adjust(*motion, "scale", time, 0, up.scaleY);
        adjust(*motion, "scaleWidth", time, 0, up.scaleX);
    }
}

}

bool link(TimelineState &state, int child, int parent, double frame)
{
    Clip *clip = state.find(child);
    if (!clip || !clip->video)
        return false;
    if (parent <= 0) {
        const bool had = clip->item.contains(parentKey());
        keepSeen(state, clip, frame);
        clip->item.remove(parentKey());
        clip->item.remove(restKey());
        return had;
    }
    const Clip *target = state.find(parent);
    if (!target || !target->video || wouldCycle(state, child, parent))
        return false;
    // Already linked (to this parent or another): free of it where it
    // stands, then linked afresh from there.
    keepSeen(state, clip, frame);
    const Pose rest = poseOf(state, *target, frame);
    clip->item.insert(parentKey(), parent);
    clip->item.insert(restKey(), QVariantMap{{"x", rest.pivot.x()}, {"y", rest.pivot.y()}, {"rotation", rest.rotation},
                                             {"scaleX", rest.scaleX}, {"scaleY", rest.scaleY}});
    return true;
}

}

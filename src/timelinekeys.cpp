#include "timeline.h"

#include <QPointF>

#include <algorithm>
#include <cmath>

// Effect Controls' value and velocity graphs. Keys sit on source time, so
// I turn their speeds into sequence frames here: a clip at 200% runs its
// keys twice as fast, and a reversed clip plays them backwards, which
// swaps a key's in and out sides as the graph sees them.

namespace {
// Key time per sequence frame over the clip (negative when reversed, 0 on
// a frame hold).
double keyRate(const Clip &clip)
{
    if (clip.duration < 2)
        return clip.reverse ? -clip.speed : clip.speed;
    return (clip.sourceAt(double(clip.end() - 1)) - clip.sourceAt(double(clip.start))) / double(clip.duration - 1);
}

const Param *findParam(const Clip *clip, int index, const QString &key)
{
    if (!clip || index < 0 || index >= clip->effects.size())
        return nullptr;
    const auto it = clip->effects[index].params.find(key);
    return it == clip->effects[index].params.end() ? nullptr : &*it;
}
}

QVariantMap Timeline::paramGraph(int id, int index, const QString &key, int samples) const
{
    const Clip *clip = m_state.find(id);
    const Param *param = findParam(clip, index, key);
    if (!param || !param->animated())
        return {};
    const double rate = keyRate(*clip);
    const double fps = m_state.fps();
    samples = std::clamp(samples, 2, 2000);
    QVariantList frames, values, velocities;
    double lo = std::numeric_limits<double>::max(), hi = -lo, vlo = 0, vhi = 0;
    for (int i = 0; i < samples; ++i) {
        const double frame = clip->start + double(i) / (samples - 1) * std::max<qint64>(0, clip->duration - 1);
        const double t = clip->sourceAt(frame);
        const double v = param->at(t), velocity = param->velocityAt(t) * rate * fps;
        frames.append(frame);
        values.append(v);
        velocities.append(velocity);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        vlo = std::min(vlo, velocity);
        vhi = std::max(vhi, velocity);
    }
    QVariantList keys;
    for (int i = 0; i < param->keys.size(); ++i) {
        const Keyframe &k = param->keys[i];
        Param::Handle in = param->inHandle(i), out = param->outHandle(i);
        if (rate < 0)
            std::swap(in, out);
        keys.append(QVariantMap{{"frame", clip->frameAt(k.time)}, {"value", k.value}, {"interpolation", k.interpolation},
                                {"spatial", k.spatial}, {"handles", k.inInfluence > 0 || k.outInfluence > 0},
                                {"inSpeed", in.speed * rate}, {"inInfluence", in.influence},
                                {"outSpeed", out.speed * rate}, {"outInfluence", out.influence}});
        lo = std::min(lo, k.value);
        hi = std::max(hi, k.value);
    }
    return {{"frames", frames}, {"values", values}, {"velocities", velocities}, {"keys", keys},
            {"min", lo}, {"max", hi}, {"vmin", vlo}, {"vmax", vhi}, {"rate", rate}};
}

bool Timeline::setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed, double inInfluence,
                             double outSpeed, double outInfluence)
{
    const Clip *clip = m_state.find(id);
    if (!findParam(clip, index, key))
        return false;
    const double rate = keyRate(*clip);
    if (std::abs(rate) < 1e-9)
        return false;
    const double time = clip->sourceAt(frame);
    double in = inSpeed / rate, out = outSpeed / rate;
    if (rate < 0) {
        std::swap(in, out);
        std::swap(inInfluence, outInfluence);
    }
    return editWith(tr("Keyframe Velocity"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        target->effects[index].params[key].setHandles(time, in, inInfluence, out, outInfluence);
    }, QString("handles:%1:%2:%3:%4").arg(id).arg(index).arg(key).arg(frame));
}

bool Timeline::setKeySpatial(int id, int index, const QString &key, double frame, int spatial)
{
    const Clip *clip = m_state.find(id);
    if (!findParam(clip, index, key))
        return false;
    const double time = clip->sourceAt(frame);
    return editWith(tr("Spatial Interpolation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (target && state.editable(target->track))
            target->effects[index].params[key].setSpatial(time, spatial);
    });
}

bool Timeline::setKeyRove(int id, int index, const QStringList &keys, double frame, bool rove)
{
    const Clip *clip = m_state.find(id);
    if (!clip || keys.isEmpty())
        return false;
    for (const QString &key : keys)
        if (!findParam(clip, index, key))
            return false;
    const double time = clip->sourceAt(frame);
    // The edit re-times the run (TimelineState::applyRove).
    return editWith(rove ? tr("Rove Across Time") : tr("Stop Roving"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const QString &key : keys)
            target->effects[index].params[key].setRove(time, rove);
    });
}

bool Timeline::moveMotionHandle(int id, double frame, bool outHandle, double x, double y, bool broken)
{
    const Clip *clip = m_state.find(id);
    int index = -1;
    for (int i = 0; clip && i < clip->effects.size(); ++i)
        if (clip->effects[i].type == QLatin1String("motion"))
            index = i;
    if (index < 0)
        return false;
    const double time = clip->sourceAt(frame);
    const Param px = clip->effects[index].params.value("x"), py = clip->effects[index].params.value("y");
    const auto keyAt = [time](const Param &p) -> int {
        for (int i = 0; i < p.keys.size(); ++i)
            if (std::abs(p.keys[i].time - time) < 0.5)
                return i;
        return -1;
    };
    const int ix = keyAt(px), iy = keyAt(py);
    if (ix < 0 || iy < 0)
        return false;
    // The handles as they stand (auto ones worked out), in sequence pixels
    // from the key.
    const auto current = [](const Param &p, int i, bool out) {
        const Keyframe &k = p.keys[i];
        if (k.spatial == 3)
            return out ? k.spatialOut : k.spatialIn;
        const double a = p.autoSpatialOut(i);
        return out ? a : -a;
    };
    const QPointF key(px.keys[ix].value, py.keys[iy].value);
    const QPointF moved = QPointF(x - m_state.width / 2.0, y - m_state.height / 2.0) - key;
    QPointF other(current(px, ix, !outHandle), current(py, iy, !outHandle));
    // In line: the other handle points the opposite way, keeping its
    // length; with Alt they go apart.
    if (!broken) {
        const double len = std::hypot(moved.x(), moved.y()), keep = std::hypot(other.x(), other.y());
        if (len > 1e-9)
            other = -moved / len * keep;
    }
    const QPointF in = outHandle ? other : moved, out = outHandle ? moved : other;
    return editWith(tr("Motion Path"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        target->effects[index].params["x"].setSpatialHandles(time, in.x(), out.x());
        target->effects[index].params["y"].setSpatialHandles(time, in.y(), out.y());
    }, QString("motionHandle:%1:%2").arg(id).arg(frame));
}

bool Timeline::toggleKeyLinear(int id, int index, const QVariantList &keys, double frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || keys.isEmpty())
        return false;
    const double time = clip->sourceAt(frame);
    const Param *first = findParam(clip, index, keys.first().toString());
    int current = 0;
    if (first)
        for (const Keyframe &k : first->keys)
            if (std::abs(k.time - time) < 0.5)
                current = k.interpolation;
    const int next = current == 0 ? 5 : 0;
    return editWith(tr("Keyframe Interpolation"), [&](TimelineState &state) {
        for (const QVariant &key : keys)
            state.setKeyInterpolation(id, index, key.toString(), time, next);
    });
}

double Timeline::keySpan(int id) const
{
    const Clip *clip = m_state.find(id);
    return clip ? std::abs(keyRate(*clip)) * double(clip->duration) : 0;
}

bool Timeline::removeAllEffects(const QVariantList &ids)
{
    const QList<int> targets = idList(ids);
    if (targets.isEmpty())
        return false;
    return editWith(tr("Remove Effects"), [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            clip->effects.removeIf([](const Effect &e) {
                const EffectDef *def = effects::find(e.type);
                return !def || (!def->intrinsic && !def->layer && e.type != "matte");
            });
        }
    });
}

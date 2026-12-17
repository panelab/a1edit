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

QVariantMap Timeline::paramGraph(int id, int index, const QString &key, int samples, double from, double length) const
{
    const Clip *clip = m_state.find(id);
    const Param *param = findParam(clip, index, key);
    if (!param || !param->animated())
        return {};
    const double rate = keyRate(*clip);
    const double fps = m_state.fps();
    samples = std::clamp(samples, 2, 2000);
    QList<double> frames(samples), values(samples), velocities(samples);
    QVector<double> times(samples);
    double lo = std::numeric_limits<double>::max(), hi = -lo, vlo = 0, vhi = 0;
    // The span drawn: the whole clip, or the zoomed view within it (a curve
    // sampled over the whole clip lost its detail zoomed in).
    double first = double(clip->start), last = double(clip->start + std::max<qint64>(0, clip->duration - 1));
    if (length > 0) {
        first = std::clamp(from, first, last);
        last = std::clamp(from + length - 1, first, last);
    }
    const double step = (last - first) / double(samples - 1);
    const bool simpleSource = !clip->remap();
    const double clipEndMinus1 = double(clip->end() - 1);
    for (int i = 0; i < samples; ++i) {
        const double frame = first + double(i) * step;
        frames[i] = frame;
        if (simpleSource) {
            times[i] = clip->reverse
                ? clip->in + std::max(0.0, clipEndMinus1 - frame) * clip->speed
                : clip->in + (frame - clip->start) * clip->speed;
        } else {
            times[i] = clip->sourceAt(frame);
        }
    }
    param->sampleSpan(times.constData(), samples, values.data(), velocities.data());
    const double velScale = rate * fps;
    for (int i = 0; i < samples; ++i) {
        const double v = values[i];
        const double velocity = velocities[i] * velScale;
        velocities[i] = velocity;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        vlo = std::min(vlo, velocity);
        vhi = std::max(vhi, velocity);
    }
    QVariantList keys;
    keys.reserve(param->keys.size());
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
    return {{"frames", QVariant::fromValue(frames)}, {"values", QVariant::fromValue(values)}, {"velocities", QVariant::fromValue(velocities)}, {"keys", keys},
            {"min", lo}, {"max", hi}, {"vmin", vlo}, {"vmax", vhi}, {"rate", rate}};
}

bool Timeline::setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed, double inInfluence,
                             double outSpeed, double outInfluence, int interpolation)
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
        Param &p = target->effects[index].params[key];
        if (interpolation >= 0)
            p.setInterpolation(time, interpolation);
        p.setHandles(time, in, inInfluence, out, outInfluence);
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

bool Timeline::shiftBandKeys(int id, const QVariantList &times, const QVariantList &startLevels, double deltaBand)
{
    const Clip *clip = m_state.find(id);
    if (!clip || times.isEmpty() || times.size() != startLevels.size())
        return false;
    const BandTarget target = bandTarget(*clip);
    int index = target.index;
    if (index < 0)
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == target.type)
                index = i;
    if (!findParam(clip, index, target.key))
        return false;
    return editWith(target.kind == QLatin1String("speed") ? tr("Time Remapping") : tr("Keyframe"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c || !state.editable(c->track))
            return;
        Param &param = c->effects[index].params[target.key];
        for (int i = 0; i < times.size(); ++i) {
            const double time = times[i].toDouble();
            const double v = target.fromBand(std::clamp(startLevels[i].toDouble() + deltaBand, 0.0, 1.0));
            for (Keyframe &k : param.keys)
                if (std::abs(k.time - time) < 0.5)
                    k.value = v;
        }
    }, QString("bandshift:%1").arg(id));
}

// Premiere's speed keyframes come in two halves. Together (a Hold key here)
// the speed steps at the key; pulled apart they ramp between them: the left
// half is a Linear key holding the speed before, the right half the Hold
// key with the speed after. A drag moves one half (an unsplit key splits
// toward the drag), meeting halves join, `whole` moves both.
double Timeline::dragSpeedKey(int id, double time, double toFrame, bool whole)
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return -1;
    int index = -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == QLatin1String("timeRemap"))
            index = i;
    static const QString speedKey = QStringLiteral("speed");
    if (!findParam(clip, index, speedKey))
        return -1;
    const double target = clip->sourceAt(std::clamp(toFrame, double(clip->start), double(clip->end() - 1)));
    const double first = clip->sourceAt(double(clip->start)), last = clip->sourceAt(double(clip->end() - 1));
    double result = -1;
    editWith(tr("Time Remapping"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c || !state.editable(c->track))
            return;
        QVector<Keyframe> &k = c->effects[index].params[speedKey].keys;
        const int n = int(k.size());
        int i = -1;
        for (int j = 0; j < n; ++j)
            if (std::abs(k[j].time - time) < 0.5 && (i < 0 || std::abs(k[j].time - time) < std::abs(k[i].time - time)))
                i = j;
        if (i < 0)
            return;
        const bool left = k[i].interpolation != 1 && i + 1 < n && k[i + 1].interpolation == 1;
        const bool right = k[i].interpolation == 1 && i > 0 && k[i - 1].interpolation != 1;
        const int a = right ? i - 1 : i, b = left ? i + 1 : i; // the pair
        // Room up to the keys either side of the pair, a frame apart.
        const double lo = a > 0 ? k[a - 1].time + 1 : first;
        const double hi = b + 1 < n ? k[b + 1].time - 1 : last;
        if (whole) {
            const double d = std::clamp(target - k[i].time, lo - k[a].time, hi - k[b].time);
            k[a].time += d;
            if (b != a)
                k[b].time += d;
            result = k[i].time;
        } else if (left) {
            const double t = std::clamp(target, lo, k[b].time);
            if (t > k[b].time - 0.5) {
                k.removeAt(a); // joined: the step is back at the right half
                result = k[a].time;
            } else {
                result = k[i].time = t;
            }
        } else if (right) {
            const double t = std::clamp(target, k[a].time, hi);
            if (t < k[a].time + 0.5) {
                k[b].time = k[a].time; // joined where the left half was
                k.removeAt(a);
                result = k[a].time;
            } else {
                result = k[i].time = t;
            }
        } else if (k[i].interpolation != 1) {
            // A key from before halves (a plain Linear ramp): it just moves.
            result = k[i].time = std::clamp(target, lo, hi);
        } else if (std::abs(target - k[i].time) < 0.5) {
            result = k[i].time;
        } else {
            // Split: the left half keeps the speed held before the key.
            Keyframe half{k[i].time, i > 0 ? k[i - 1].value : k[i].value, 0};
            if (target > k[i].time) {
                k[i].time = std::min(target, hi);
                result = k[i].time;
            } else {
                half.time = std::max(target, lo);
                result = half.time;
            }
            k.insert(i, half);
        }
    }, QString("speedkey:%1").arg(id));
    return result;
}

namespace {
// The effect a clip's band edits: the one picked, else the last of its type.
int bandEffect(const Clip &clip, const Timeline::BandTarget &target)
{
    if (target.index >= 0)
        return target.index < clip.effects.size() ? target.index : -1;
    int index = -1;
    for (int i = 0; i < clip.effects.size(); ++i)
        if (clip.effects[i].type == target.type)
            index = i;
    return index;
}
}

QVariantMap Timeline::bandCurve(int id, int samples) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    // Kept per clip while the clip (and what the band shows of it) is the
    // same: a redraw of a keyed clip sampled its curve up to 1,024 times.
    // Clips compare cheaply when unchanged (their effect lists are shared).
    // The track's Show Clip Keyframes choice decides what the band shows.
    const QString trackMode = m_state.validTrack(clip->track) ? m_state.tracks.at(clip->track).keyframes : QString();
    auto memo = m_bandMemo.find(id);
    if (memo != m_bandMemo.end() && memo->samples == samples && memo->trackMode == trackMode && memo->clip == *clip)
        return memo->curve;
    const QVariantMap curve = bandCurveNow(*clip, samples);
    if (m_bandMemo.size() > 512)
        m_bandMemo.clear();
    m_bandMemo.insert(id, {*clip, samples, trackMode, curve});
    return curve;
}

QVariantMap Timeline::bandCurveNow(const Clip &clipRef, int samples) const
{
    const Clip *clip = &clipRef;
    const BandTarget target = bandTarget(*clip);
    const Param *found = findParam(clip, bandEffect(*clip, target), target.key);
    if (!found)
        return {};
    const Param &param = *found;
    samples = std::clamp(samples, 2, 1024);
    const double span = double(std::max<qint64>(1, clip->duration));
    QVariantList ys;
    ys.reserve(samples);
    for (int i = 0; i < samples; ++i) {
        // Sample i sits at x = i / (samples - 1) of the clip, where the band
        // draws it (keys at (frame - start) / duration).
        const double frame = clip->start + double(i) / (samples - 1) * span;
        ys.append(target.toBand(param.at(clip->sourceAt(std::min(frame, double(clip->end()) - 1e-6)))));
    }
    const double rate = keyRate(*clip);
    const int n = int(param.keys.size());
    QVector<double> frames(n);
    for (int i = 0; i < n; ++i)
        frames[i] = clip->frameAt(param.keys[i].time);
    QVariantList keys;
    for (int i = 0; i < n; ++i) {
        const Keyframe &k = param.keys[i];
        QVariantMap key{{"frame", frames[i]}, {"x", (frames[i] - clip->start) / span}, {"y", target.toBand(k.value)},
                        {"interpolation", k.interpolation}};
        // Handles on the Bezier kinds, reaching toward the neighbours in
        // sequence time (a reversed clip plays its keys backwards, so its
        // sides swap); speeds per sequence frame are speed * rate.
        const bool curved = (k.interpolation == 2 || k.interpolation == 5 || k.interpolation == 6) && n > 1;
        key.insert("handles", curved);
        if (curved) {
            Param::Handle in = param.inHandle(i), out = param.outHandle(i);
            int prev = i - 1, next = i + 1;
            if (rate < 0) {
                std::swap(in, out);
                std::swap(prev, next);
            }
            if (prev >= 0 && prev < n) {
                const double reach = std::abs(frames[i] - frames[prev]) * in.influence;
                key.insert("inX", (frames[i] - reach - clip->start) / span);
                key.insert("inY", target.toBand(k.value - in.speed * rate * reach));
            }
            if (next >= 0 && next < n) {
                const double reach = std::abs(frames[next] - frames[i]) * out.influence;
                key.insert("outX", (frames[i] + reach - clip->start) / span);
                key.insert("outY", target.toBand(k.value + out.speed * rate * reach));
            }
        }
        keys.append(key);
    }
    return {{"ys", ys}, {"keys", keys}};
}

bool Timeline::setBandHandle(int id, double keyFrame, bool outSide, double handleFrame, double handleBand, bool broken)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    const BandTarget target = bandTarget(*clip);
    const int index = bandEffect(*clip, target);
    const Param *param = findParam(clip, index, target.key);
    if (!param)
        return false;
    const double rate = keyRate(*clip);
    if (std::abs(rate) < 1e-9)
        return false;
    int at = -1;
    const double time = clip->sourceAt(keyFrame);
    for (int i = 0; i < param->keys.size(); ++i)
        if (std::abs(param->keys[i].time - time) < 0.5)
            at = i;
    if (at < 0)
        return false;
    // The key and its neighbours in sequence frames.
    const double frame = clip->frameAt(param->keys[at].time);
    const auto neighbour = [&](int step) -> double {
        const int j = at + (rate < 0 ? -step : step);
        return j >= 0 && j < param->keys.size() ? clip->frameAt(param->keys[j].time) : frame + step;
    };
    const double prevFrame = neighbour(-1), nextFrame = neighbour(1);
    // A handle stays on its own side of the key.
    const double reach = outSide ? std::max(0.01, handleFrame - frame) : std::max(0.01, frame - handleFrame);
    const double segment = std::max(1e-6, std::abs(outSide ? nextFrame - frame : frame - prevFrame));
    const double influence = std::clamp(reach / segment, 0.01, 1.0);
    const double value = param->keys[at].value;
    // The band height back to the parameter's value, as a speed per
    // sequence frame (what setKeyHandles takes).
    const double speed = (target.fromBand(handleBand) - value) / reach * (outSide ? 1 : -1);
    Param::Handle in = param->inHandle(at), out = param->outHandle(at);
    if (rate < 0)
        std::swap(in, out);
    double inSpeed = in.speed * rate, outSpeed = out.speed * rate;
    double inInf = in.influence > 0 ? in.influence : 1.0 / 3, outInf = out.influence > 0 ? out.influence : 1.0 / 3;
    // Unbroken (as Premiere's Continuous Bezier), the other side turns with it.
    if (outSide) {
        outSpeed = speed;
        outInf = influence;
        if (!broken)
            inSpeed = speed;
    } else {
        inSpeed = speed;
        inInf = influence;
        if (!broken)
            outSpeed = speed;
    }
    return setKeyHandles(id, index, target.key, frame, inSpeed, inInf, outSpeed, outInf);
}

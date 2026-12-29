#include "effects.h"

#include "maskshape.h"

#include "bgremove.h"
#include "generators.h"
#include "fx_modern.h"
#include "fx_puppet.h"
#include "shapelayer.h"
#include "behaviors.h"
#include "typewriterfx.h"
#include "expressions.h"
#include "fx_stylize.h"
#include "screenfx.h"
#include "layerfx.h"
#include "colorlut.h"
#include "transitions.h"
#include "ofxhost.h"

#include <QCoreApplication>
#include <tuple>
#include <QHash>
#include <QMutex>
#include <atomic>
#include <algorithm>
#include <cmath>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace {
bool easesOut(int interpolation) { return interpolation == 2 || interpolation == 4; }
bool easesIn(int interpolation) { return interpolation == 2 || interpolation == 3; }
bool autoBezier(int interpolation) { return interpolation == 5; }
constexpr double third = 1.0 / 3.0;

// Progress along a segment from 0 to 1 by the keys' easing alone, so x and
// y of a curved motion path move together (and its derivative du/dt).
double easedProgress(double t, int from, int to, double *duDt = nullptr)
{
    const bool slowStart = easesOut(from), slowEnd = easesIn(to);
    if (slowStart && slowEnd) {
        if (duDt)
            *duDt = 6.0 * t * (1.0 - t);
        return t * t * (3.0 - 2.0 * t);
    }
    if (slowStart) {
        if (duDt)
            *duDt = 2.0 * t;
        return t * t;
    }
    if (slowEnd) {
        if (duDt)
            *duDt = 2.0 * (1.0 - t);
        return 1.0 - (1.0 - t) * (1.0 - t);
    }
    if (duDt)
        *duDt = 1.0;
    return t;
}

// Precomputed cubic segment in monomial form P(u) = ((a*u + b)*u + c)*u + d
// for both X (time fraction) and Y (value), or Hermite spatial path.
struct CachedSegment {
    double t0 = 0, t1 = 0, dt = 1, invDt = 1;
    double y0 = 0;
    bool hold = false;
    bool spatial = false;
    bool linearX = true;
    int interpA = 0, interpB = 0;
    // Monomial cubic coefficients for X(u) and Y(u), u in [0, 1].
    double xa = 0, xb = 0, xc = 1; // xd = 0
    double ya = 0, yb = 0, yc = 0, yd = 0;
    // Spatial Hermite values & tangents.
    double va = 0, vb = 0, ma = 0, mb = 0;

    inline double evalX(double u) const { return ((xa * u + xb) * u + xc) * u; }
    inline double evalDx(double u) const { return (3.0 * xa * u + 2.0 * xb) * u + xc; }
    inline double evalY(double u) const { return ((ya * u + yb) * u + yc) * u + yd; }
    inline double evalDy(double u) const { return (3.0 * ya * u + 2.0 * yb) * u + yc; }

    double eval(double time, double *velOut) const
    {
        if (hold) {
            if (velOut)
                *velOut = 0.0;
            return y0;
        }
        const double t = (time - t0) * invDt;
        if (spatial) {
            double duDt = 1.0;
            const double u = easedProgress(t, interpA, interpB, velOut ? &duDt : nullptr);
            const double u2 = u * u, u3 = u2 * u;
            if (velOut) {
                const double dhDu = (6.0 * u2 - 6.0 * u) * va + (3.0 * u2 - 4.0 * u + 1.0) * ma
                                  + (-6.0 * u2 + 6.0 * u) * vb + (3.0 * u2 - 2.0 * u) * mb;
                *velOut = dhDu * duDt * invDt;
            }
            return (2.0 * u3 - 3.0 * u2 + 1.0) * va + (u3 - 2.0 * u2 + u) * ma
                 + (-2.0 * u3 + 3.0 * u2) * vb + (u3 - u2) * mb;
        }
        double u = t;
        if (!linearX) {
            // Monotonic cubic X(u) = t on [0, 1]: Newton-Raphson with bracket
            // tightening converges to < 1e-12 in 3-4 iterations vs 40 bisections.
            double lo = 0.0, hi = 1.0;
            for (int iter = 0; iter < 8; ++iter) {
                const double err = evalX(u) - t;
                if (std::abs(err) < 1e-12)
                    break;
                if (err < 0.0)
                    lo = u;
                else
                    hi = u;
                const double dx = evalDx(u);
                const double next = dx > 1e-12 ? (u - err / dx) : 0.5 * (lo + hi);
                u = (next > lo && next < hi) ? next : 0.5 * (lo + hi);
            }
            if (std::abs(evalX(u) - t) > 1e-10) {
                for (int iter = 0; iter < 32; ++iter) {
                    const double err = evalX(u) - t;
                    if (std::abs(err) < 1e-12)
                        break;
                    (err < 0.0 ? lo : hi) = u;
                    u = 0.5 * (lo + hi);
                }
            }
        }
        if (velOut) {
            const double dx = linearX ? 1.0 : evalDx(u);
            *velOut = dx > 1e-9 ? (evalDy(u) / dx) * invDt : 0.0;
        }
        return evalY(u);
    }
};

CachedSegment buildSegment(const Param &param, int i)
{
    const auto &keys = param.keys;
    const Keyframe &a = keys[i], &b = keys[i + 1];
    CachedSegment s;
    s.t0 = a.time;
    s.t1 = b.time;
    s.y0 = a.value;
    s.dt = b.time - a.time;
    if (a.interpolation == 1 || s.dt <= 0.0) {
        s.hold = true;
        return s;
    }
    s.invDt = 1.0 / s.dt;
    if ((a.spatial >= 1 || b.spatial == 3) && a.outInfluence <= 0 && b.inInfluence <= 0) {
        s.spatial = true;
        s.interpA = a.interpolation;
        s.interpB = b.interpolation;
        s.va = a.value;
        s.vb = b.value;
        const double p0 = i > 0 ? keys[i - 1].value : a.value;
        const double p3 = i + 2 < keys.size() ? keys[i + 2].value : b.value;
        double ma = (b.value - p0) * 0.5, mb = (p3 - a.value) * 0.5;
        if (a.spatial == 2) {
            const double d = b.value - a.value;
            auto limit = [d](double m) {
                if (d == 0.0 || (m > 0.0) != (d > 0.0))
                    return 0.0;
                return std::abs(m) > 3.0 * std::abs(d) ? 3.0 * d : m;
            };
            ma = limit(ma);
            mb = limit(mb);
        }
        if (a.spatial == 3)
            ma = 3.0 * a.spatialOut;
        else if (a.spatial == 0)
            ma = b.value - a.value;
        if (b.spatial == 3)
            mb = -3.0 * b.spatialIn;
        else if (b.spatial == 0)
            mb = b.value - a.value;
        s.ma = ma;
        s.mb = mb;
        return s;
    }
    const Param::Handle out = param.outHandle(i), in = param.inHandle(i + 1);
    const double x1 = out.influence, x2 = 1.0 - in.influence;
    const double y0 = a.value;
    const double y1 = a.value + out.speed * out.influence * s.dt;
    const double y2 = b.value - in.speed * in.influence * s.dt;
    const double y3 = b.value;
    s.linearX = std::abs(x1 - third) <= 1e-9 && std::abs(x2 - 2.0 * third) <= 1e-9;
    if (!s.linearX) {
        s.xc = 3.0 * x1;
        s.xb = 3.0 * (x2 - 2.0 * x1);
        s.xa = 1.0 - s.xb - s.xc;
    }
    s.yd = y0;
    s.yc = 3.0 * (y1 - y0);
    s.yb = 3.0 * (y2 - 2.0 * y1 + y0);
    s.ya = (y3 - y0) - s.yb - s.yc;
    return s;
}
}

// Continuous Bezier's speed through key `i`: one smooth tangent from the
// slopes either side (their harmonic mean), flat where the motion turns and
// at the ends, so the curve never overshoots its keys.
static double continuousSpeed(const QVector<Keyframe> &keys, int i)
{
    if (i <= 0 || i + 1 >= keys.size())
        return 0;
    const double before = (keys[i].value - keys[i - 1].value) / std::max(1e-9, keys[i].time - keys[i - 1].time);
    const double after = (keys[i + 1].value - keys[i].value) / std::max(1e-9, keys[i + 1].time - keys[i].time);
    return before * after <= 0 ? 0.0 : 2.0 / (1.0 / before + 1.0 / after);
}

Param::Handle Param::outHandle(int i) const
{
    if (i < 0 || i >= keys.size())
        return {};
    const Keyframe &k = keys[i];
    if (k.outInfluence > 0)
        return {k.outSpeed, k.outInfluence};
    if (i + 1 >= keys.size())
        return {0, third};
    const Keyframe &next = keys[i + 1];
    const double dt = std::max(1e-9, next.time - k.time);
    if (easesOut(k.interpolation) || k.interpolation == 1)
        return {0, third};
    if (k.interpolation == 6)
        return {continuousSpeed(keys, i), third};
    if (autoBezier(k.interpolation)) {
        // A Catmull-Rom tangent: the slope between the neighbors, so speed
        // carries smoothly through the key. The first key leans half way.
        if (i == 0)
            return {(next.value - k.value) / dt / 2, third};
        return {(next.value - keys[i - 1].value) / std::max(1e-9, next.time - keys[i - 1].time), third};
    }
    return {(next.value - k.value) / dt, third};
}

Param::Handle Param::inHandle(int i) const
{
    if (i < 0 || i >= keys.size())
        return {};
    const Keyframe &k = keys[i];
    if (k.inInfluence > 0)
        return {k.inSpeed, k.inInfluence};
    if (i == 0)
        return {0, third};
    const Keyframe &prev = keys[i - 1];
    const double dt = std::max(1e-9, k.time - prev.time);
    if (easesIn(k.interpolation))
        return {0, third};
    if (k.interpolation == 6)
        return {continuousSpeed(keys, i), third};
    if (autoBezier(k.interpolation)) {
        if (i + 1 >= keys.size())
            return {(k.value - prev.value) / dt / 2, third};
        return {(keys[i + 1].value - prev.value) / std::max(1e-9, keys[i + 1].time - prev.time), third};
    }
    return {(k.value - prev.value) / dt, third};
}

double Param::atWithVelocity(double time, double *velocity) const
{
    if (keys.isEmpty()) {
        if (velocity)
            *velocity = 0.0;
        return value;
    }
    if (time <= keys.first().time) {
        if (velocity) {
            if (keys.size() >= 2 && time == keys.first().time && keys[0].interpolation != 1)
                buildSegment(*this, 0).eval(time, velocity);
            else
                *velocity = 0.0;
        }
        return keys.first().value;
    }
    if (time >= keys.last().time) {
        if (velocity) {
            if (keys.size() >= 2 && time == keys.last().time && keys[keys.size() - 2].interpolation != 1)
                buildSegment(*this, int(keys.size()) - 2).eval(time, velocity);
            else
                *velocity = 0.0;
        }
        return keys.last().value;
    }
    const int after = int(std::lower_bound(keys.cbegin(), keys.cend(), time, [](const Keyframe &k, double t) { return k.time < t; })
                          - keys.cbegin());
    if (velocity && after < int(keys.size()) - 1 && keys[after].time == time && keys[after].interpolation == 1) {
        *velocity = 0.0;
        return keys[after].value;
    }
    const int seg = std::clamp(after - 1, 0, int(keys.size()) - 2);
    return buildSegment(*this, seg).eval(time, velocity);
}

double Param::at(double time) const
{
    return atWithVelocity(time, nullptr);
}

double Param::velocityAt(double time) const
{
    if (keys.size() < 2 || time < keys.first().time || time > keys.last().time)
        return 0.0;
    double v = 0.0;
    atWithVelocity(time, &v);
    return v;
}

void Param::sampleSpan(const double *times, int count, double *outValues, double *outVelocities) const
{
    if (count <= 0)
        return;
    if (keys.isEmpty()) {
        for (int i = 0; i < count; ++i) {
            outValues[i] = value;
            if (outVelocities)
                outVelocities[i] = 0.0;
        }
        return;
    }
    if (keys.size() == 1) {
        const double v0 = keys.first().value;
        for (int i = 0; i < count; ++i) {
            outValues[i] = v0;
            if (outVelocities)
                outVelocities[i] = 0.0;
        }
        return;
    }
    const double firstT = keys.first().time, lastT = keys.last().time;
    const double firstV = keys.first().value, lastV = keys.last().value;
    const int lastSeg = int(keys.size()) - 2;
    int cachedIdx = -1;
    CachedSegment cached;
    int hint = 0;
    for (int i = 0; i < count; ++i) {
        const double t = times[i];
        if (t < firstT) {
            outValues[i] = firstV;
            if (outVelocities)
                outVelocities[i] = 0.0;
            continue;
        }
        if (t > lastT) {
            outValues[i] = lastV;
            if (outVelocities)
                outVelocities[i] = 0.0;
            continue;
        }
        // Monotonic segment hint: O(1) amortized for forward or reverse sweeps,
        // binary search fallback if times jump (e.g. non-monotonic time remap).
        int seg = hint;
        if (t >= keys[seg].time && t <= keys[seg + 1].time) {
            // already in segment
        } else if (seg + 1 <= lastSeg && t >= keys[seg + 1].time && t <= keys[seg + 2].time) {
            ++seg;
        } else if (seg > 0 && t >= keys[seg - 1].time && t <= keys[seg].time) {
            --seg;
        } else {
            const int after = int(std::lower_bound(keys.cbegin(), keys.cend(), t, [](const Keyframe &k, double x) { return k.time < x; })
                                  - keys.cbegin());
            seg = std::clamp(after - 1, 0, lastSeg);
        }
        hint = seg;
        if (seg != cachedIdx) {
            cached = buildSegment(*this, seg);
            cachedIdx = seg;
        }
        outValues[i] = cached.eval(t, outVelocities ? &outVelocities[i] : nullptr);
    }
}

void Param::setKey(double time, double v, int interpolation)
{
    // Keys are stored in time order. Tracking and recording normally
    // append, so avoid searching and sorting the whole curve on each sample.
    qsizetype i = keys.size();
    if (i && time - keys.constLast().time < 0.5) {
        const auto first = std::partition_point(keys.cbegin(), keys.cend(),
            [time](const Keyframe &k) { return time - k.time >= 0.5; });
        i = first - keys.cbegin();
        if (first != keys.cend() && std::abs(first->time - time) < 0.5) {
            Keyframe &key = keys[i];
            key.value = v;
            if (interpolation >= 0)
                key.interpolation = interpolation;
            return;
        }
    }
    const int inherited = i ? keys.at(i - 1).interpolation : 0;
    Keyframe key{time, v, interpolation >= 0 ? interpolation : inherited};
    key.spatial = i ? keys.at(i - 1).spatial : 0;
    keys.insert(i, key);
    if (key.spatial == 3) {
        keys[i].spatialOut = autoSpatialOut(i);
        keys[i].spatialIn = -keys[i].spatialOut;
    }
}

bool Param::moveKey(double from, double to, double v)
{
    int best = -1;
    double distance = 0.5;
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - from) < distance) {
            distance = std::abs(keys[i].time - from);
            best = i;
        }
    if (best < 0)
        return false;
    Keyframe key = keys[best];
    keys.removeAt(best);
    // Landing on another key replaces it.
    keys.removeIf([to](const Keyframe &k) { return std::abs(k.time - to) < 0.5; });
    // A roving key moved in time is placed there by hand: it stops roving.
    if (std::abs(to - from) >= 0.5)
        key.rove = false;
    key.time = to;
    key.value = v;
    const auto at = std::lower_bound(keys.cbegin(), keys.cend(), to,
        [](const Keyframe &k, double time) { return k.time < time; });
    keys.insert(at - keys.cbegin(), key);
    return true;
}

bool Param::setInterpolation(double time, int interpolation)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.interpolation = qBound(0, interpolation, 6);
            key.inSpeed = key.outSpeed = key.inInfluence = key.outInfluence = 0;
            return true;
        }
    return false;
}

bool Param::setSpatial(double time, int spatial)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            const int was = key.spatial;
            key.spatial = qBound(0, spatial, 3);
            // Bezier starts from the curve it had, so the path doesn't jump.
            if (key.spatial == 3 && was != 3) {
                const int i = int(&key - keys.data());
                key.spatialOut = autoSpatialOut(i);
                key.spatialIn = -key.spatialOut;
            }
            return true;
        }
    return false;
}

double Param::autoSpatialOut(int i) const
{
    if (i < 0 || i >= keys.size() || keys.size() < 2)
        return 0;
    const double prev = i > 0 ? keys[i - 1].value : keys[i].value;
    const double next = i + 1 < keys.size() ? keys[i + 1].value : keys[i].value;
    return (next - prev) / 6;
}

bool Param::setRove(double time, bool rove)
{
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - time) < 0.5) {
            // The first and last keys hold the run: they can't rove.
            const bool can = i > 0 && i + 1 < keys.size();
            keys[i].rove = rove && can;
            return can || !rove;
        }
    return false;
}

namespace effects {
bool applyRove(Effect &effect)
{
    // The parameters with a roving key, grouped by their key times.
    QVector<QVector<Param *>> groups;
    for (auto it = effect.params.begin(); it != effect.params.end(); ++it) {
        const QVector<Keyframe> &keys = it->keys;
        if (keys.size() < 3 || std::none_of(keys.begin(), keys.end(), [](const Keyframe &k) { return k.rove; }))
            continue;
        Param *param = &it.value();
        bool placed = false;
        for (QVector<Param *> &group : groups) {
            const QVector<Keyframe> &other = group.first()->keys;
            if (other.size() != keys.size())
                continue;
            bool same = true;
            for (int i = 0; i < keys.size() && same; ++i)
                same = std::abs(other[i].time - keys[i].time) < 1e-6;
            if (same) {
                group.append(param);
                placed = true;
                break;
            }
        }
        if (!placed)
            groups.append({param});
    }
    bool moved = false;
    for (const QVector<Param *> &group : groups) {
        const int n = int(group.first()->keys.size());
        const auto roves = [&](int i) {
            if (i == 0 || i == n - 1)
                return false;
            return std::any_of(group.begin(), group.end(), [i](const Param *p) { return p->keys[i].rove; });
        };
        int a = 0;
        while (a < n - 1) {
            int b = a + 1;
            while (b < n - 1 && roves(b))
                ++b;
            if (b > a + 1) {
                // Distance along the run, key to key, over the whole group.
                QVector<double> along(b - a + 1, 0.0);
                for (int i = a + 1; i <= b; ++i) {
                    double d2 = 0;
                    for (const Param *p : group) {
                        const double d = p->keys[i].value - p->keys[i - 1].value;
                        d2 += d * d;
                    }
                    along[i - a] = along[i - a - 1] + std::sqrt(d2);
                }
                const double total = along.last();
                const double ta = group.first()->keys[a].time, tb = group.first()->keys[b].time;
                for (int i = a + 1; i < b; ++i) {
                    const double share = total > 1e-9 ? along[i - a] / total : double(i - a) / (b - a);
                    const double t = ta + (tb - ta) * share;
                    for (Param *p : group)
                        if (std::abs(p->keys[i].time - t) > 1e-6) {
                            p->keys[i].time = t;
                            moved = true;
                        }
                }
            }
            a = b;
        }
    }
    return moved;
}
}

bool Param::setSpatialHandles(double time, double in, double out)
{
    if (!std::isfinite(in) || !std::isfinite(out))
        return false;
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            key.spatial = 3;
            key.spatialIn = in;
            key.spatialOut = out;
            return true;
        }
    return false;
}

bool Param::setHandles(double time, double inSpeed, double inInfluence, double outSpeed, double outInfluence)
{
    for (Keyframe &key : keys)
        if (std::abs(key.time - time) < 0.5) {
            if (!std::isfinite(inSpeed) || !std::isfinite(outSpeed))
                return false;
            if (key.interpolation == 5)
                key.interpolation = 6;
            else if (key.interpolation != 2 && key.interpolation != 6)
                key.interpolation = 2;
            key.inSpeed = inSpeed;
            key.outSpeed = outSpeed;
            key.inInfluence = qBound(0.01, inInfluence, 1.0);
            key.outInfluence = qBound(0.01, outInfluence, 1.0);
            return true;
        }
    return false;
}

QJsonArray keyframeToJson(const Keyframe &key)
{
    QJsonArray array{key.time, key.value, key.interpolation};
    if (key.inInfluence > 0 || key.outInfluence > 0 || key.spatial != 0 || key.rove)
        array << key.inSpeed << key.inInfluence << key.outSpeed << key.outInfluence << key.spatial;
    if (key.spatial == 3 || key.rove)
        array << key.spatialIn << key.spatialOut;
    if (key.rove)
        array << 1;
    return array;
}

bool keyframeFromJson(const QJsonArray &k, Keyframe &key)
{
    if (!std::isfinite(k.at(0).toDouble()) || !std::isfinite(k.at(1).toDouble()))
        return false;
    key = Keyframe{k.at(0).toDouble(), k.at(1).toDouble(), qBound(0, k.at(2).toInt(), 6)};
    if (k.size() >= 8) {
        const double in = k.at(3).toDouble(), inInf = k.at(4).toDouble(), out = k.at(5).toDouble(), outInf = k.at(6).toDouble();
        if (std::isfinite(in) && std::isfinite(out) && inInf > 0 && outInf > 0) {
            key.inSpeed = in;
            key.outSpeed = out;
            key.inInfluence = qBound(0.01, inInf, 1.0);
            key.outInfluence = qBound(0.01, outInf, 1.0);
        }
        key.spatial = qBound(0, k.at(7).toInt(), 3);
        if (key.spatial == 3 && k.size() >= 10 && std::isfinite(k.at(8).toDouble()) && std::isfinite(k.at(9).toDouble())) {
            key.spatialIn = k.at(8).toDouble();
            key.spatialOut = k.at(9).toDouble();
        }
        key.rove = k.size() >= 11 && k.at(10).toInt() == 1;
    }
    return true;
}

QString Effect::colorChannel(const QString &key, int channel)
{
    static const char *names[3] = {"@r", "@g", "@b"};
    return key + QLatin1String(names[qBound(0, channel, 2)]);
}

bool Effect::colorAnimated(const QString &key) const
{
    const auto it = params.find(colorChannel(key, 0));
    return it != params.end() && it->animated();
}

QColor Effect::colorAt(const QString &key, double time, const QString &fallback) const
{
    if (!colorAnimated(key))
        return QColor(strings.value(key, fallback).toString());
    int rgb[3];
    for (int c = 0; c < 3; ++c)
        rgb[c] = qBound(0, int(std::lround(params.value(colorChannel(key, c)).at(time))), 255);
    return QColor(rgb[0], rgb[1], rgb[2]);
}

void Effect::setColorKey(const QString &key, double time, const QColor &color)
{
    const int rgb[3] = {color.red(), color.green(), color.blue()};
    for (int c = 0; c < 3; ++c) {
        Param &p = params[colorChannel(key, c)];
        p.value = rgb[c];
        p.setKey(time, rgb[c]);
    }
}

void Effect::clearColorKeys(const QString &key)
{
    for (int c = 0; c < 3; ++c)
        params.remove(colorChannel(key, c));
}

QVector<double> Effect::colorKeyTimes(const QString &key) const
{
    QVector<double> times;
    for (const Keyframe &k : params.value(colorChannel(key, 0)).keys)
        times.append(k.time);
    return times;
}

bool Effect::hasColorKeys() const
{
    for (auto it = params.cbegin(); it != params.cend(); ++it)
        if (it.key().endsWith(QLatin1String("@r")) && it->animated())
            return true;
    return false;
}

void Effect::resolveColors(double time)
{
    for (auto it = params.cbegin(); it != params.cend(); ++it)
        if (it.key().endsWith(QLatin1String("@r")) && it->animated()) {
            const QString key = it.key().chopped(2);
            strings.insert(key, colorAt(key, time).name());
        }
}

double Effect::param(const QString &key, double time) const
{
    const auto it = params.find(key);
    double base = 0;
    if (it != params.end()) {
        base = it->at(time);
    } else if (const EffectDef *def = effects::find(type)) {
        // The default from a per-thread index of (type, key) (Lumetri has
        // 100+ defs, scanned per missing param per frame before).
        thread_local QHash<const EffectDef *, QHash<QString, double>> defaults;
        auto known = defaults.find(def);
        if (known == defaults.end()) {
            QHash<QString, double> map;
            for (const ParamDef &p : def->params)
                if (!map.contains(p.key))
                    map.insert(p.key, p.defaultValue);
            known = defaults.insert(def, map);
        }
        base = known->value(key, 0.0);
    }
    // Loop keyframes, wiggle and expressions (expressions.cpp) sit in the
    // strings; most effects have none, so this costs one look.
    if (!strings.isEmpty() && expressions::any(strings))
        return expressions::apply(*this, key, it != params.end() ? &*it : nullptr, base, time);
    return base;
}

namespace effects {

QStringList blendModeNames()
{
    // Premiere's order; the renderer's blend codes follow it.
    return {tr("Normal"), tr("Dissolve"), tr("Darken"), tr("Multiply"), tr("Color Burn"), tr("Linear Burn"),
            tr("Darker Color"), tr("Lighten"), tr("Screen"), tr("Color Dodge"), tr("Linear Dodge (Add)"),
            tr("Lighter Color"), tr("Overlay"), tr("Soft Light"), tr("Hard Light"), tr("Vivid Light"),
            tr("Linear Light"), tr("Pin Light"), tr("Hard Mix"), tr("Difference"), tr("Exclusion"),
            tr("Subtract"), tr("Divide"), tr("Hue"), tr("Saturation"), tr("Color"), tr("Luminosity")};
}

// The built-in effects, then third-party plug-ins joined later through
// addPlugins(). The list only ever grows, and has room set aside, so
// definitions found earlier never move while the audio thread holds them.
static QVector<EffectDef> &mutableCatalog();
// A Sidechain menu: None, then audio tracks A1 to A16.
static QStringList sidechainChoices()
{
    QStringList list{tr("None")};
    for (int n = 1; n <= 16; ++n)
        list << QStringLiteral("A%1").arg(n);
    return list;
}
// Sync to Tempo: Off, then note values (see audiorack::syncedSeconds).
static QStringList noteChoices()
{
    return {tr("Off"), tr("4 Bars"), tr("2 Bars"), tr("1 Bar"), tr("1/2"), tr("1/4"), tr("1/8"), tr("1/16"), tr("1/32"),
            tr("1/4 Dotted"), tr("1/8 Dotted"), tr("1/4 Triplet"), tr("1/8 Triplet")};
}
static QVector<EffectDef> builtinCatalog();

// Every audio effect (not Volume, Channel Volume or Panner) gets Premiere's
// Bypass, a switch I can keyframe, and a Channel Map: which of the clip's
// channels feed the effect's two inputs and where its two outputs go, as
// text "inL,inR;outL,outR" (0 left, 1 right, -1 none). See AudioFx.
static void addAudioRouting(EffectDef &def)
{
    if (def.video || def.intrinsic || def.layer)
        return;
    if (!std::any_of(def.params.begin(), def.params.end(), [](const ParamDef &p) { return p.key == "bypass"; }))
        def.params.append({"bypass", tr("Bypass"), 0, 0, 1, 1, 0, "", {}, true});
    else
        for (ParamDef &p : def.params)
            if (p.key == "bypass")
                p.animatable = true;
    if (!std::any_of(def.strings.begin(), def.strings.end(), [](const StringDef &s) { return s.key == "channelMap"; }))
        def.strings.append({"channelMap", tr("Channel Map"), "0,1;0,1", "hidden"});
}

const QVector<EffectDef> &catalog()
{
    return mutableCatalog();
}

// type -> definition, for find(): asked per effect per clip on every model
// read and render, it was a scan of a catalog of hundreds of QStrings. A
// snapshot rebuilt when plug-ins join (the catalog's capacity is reserved,
// so the definitions never move); old snapshots are kept, readers may hold
// them.
namespace {
std::atomic<const QHash<QString, const EffectDef *> *> g_findIndex{nullptr};
QMutex g_findIndexMutex;

const QHash<QString, const EffectDef *> *findIndex()
{
    if (const auto *index = g_findIndex.load(std::memory_order_acquire))
        return index;
    const QVector<EffectDef> &list = catalog(); // made first, outside the lock
    QMutexLocker lock(&g_findIndexMutex);
    if (const auto *index = g_findIndex.load(std::memory_order_acquire))
        return index;
    auto *index = new QHash<QString, const EffectDef *>;
    for (const EffectDef &def : list)
        if (!index->contains(def.type))
            index->insert(def.type, &def);
    g_findIndex.store(index, std::memory_order_release);
    return index;
}
}


int addPlugins(const QVector<EffectDef> &defs)
{
    QVector<EffectDef> &list = mutableCatalog();
    int added = 0;
    for (const EffectDef &def : defs) {
        if (list.size() >= list.capacity())
            break;
        if (std::any_of(list.cbegin(), list.cend(), [&](const EffectDef &d) { return d.type == def.type; }))
            continue;
        list.append(def);
        addAudioRouting(list.last());
        ++added;
    }
    if (added) {
        // find() sees them from now on: a complete new index replaces the
        // old in one store (clearing it let a render thread rebuild one
        // while plug-ins were still being appended). Old ones stay alive,
        // a reader may hold them.
        QMutexLocker lock(&g_findIndexMutex);
        auto *index = new QHash<QString, const EffectDef *>;
        for (const EffectDef &def : list)
            if (!index->contains(def.type))
                index->insert(def.type, &def);
        g_findIndex.store(index, std::memory_order_release);
    }
    return added;
}

static QVector<EffectDef> &mutableCatalog()
{
    static QVector<EffectDef> list = [] {
        QVector<EffectDef> all = builtinCatalog();
        all.reserve(all.size() + 4096);
        // Third-party plug-ins (LADSPA, VST3, OpenFX) join later, through
        // addPlugins(): scanning loads every binary (seconds with a large
        // pack), on a worker in the app (Timeline::scanAudioPluginsLater /
        // scanVideoPluginsLater) and up front on the command line (cli.cpp).
        return all;
    }();
    return list;
}

static QVector<EffectDef> builtinCatalog()
{
    static const QVector<EffectDef> list = [] {
        QVector<EffectDef> d;
        d.append({"motion", tr("Motion"), "", true, true,
                  {{"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
                   {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
                   {"scale", tr("Scale"), 100, 0, 2000, 1, 1, " %"},
                   {"scaleWidth", tr("Scale Width"), 100, 0, 2000, 1, 1, " %"},
                   {"uniform", tr("Uniform Scale"), 1, 0, 1, 1, 0, "", {}, false},
                   {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
                   {"anchorX", tr("Anchor X"), 0, -20000, 20000, 1, 1, ""},
                   {"anchorY", tr("Anchor Y"), 0, -20000, 20000, 1, 1, ""},
                   {"antiFlicker", tr("Anti-flicker Filter"), 0, 0, 1, 0.01, 2, ""}},
                  {}});
        d.append({"opacity", tr("Opacity"), "", true, true,
                  {{"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"blend", tr("Blend Mode"), 0, 0, 26, 1, 0, "", blendModeNames(), false},
                   {"maskShape", tr("Mask"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle"), tr("4-Point Polygon"), tr("Free Draw Bezier")}, false},
                   {"maskX", tr("Mask Center X"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskY", tr("Mask Center Y"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskWidth", tr("Mask Width"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskHeight", tr("Mask Height"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskRotation", tr("Mask Rotation"), 0, -36000, 36000, 0.5, 1, "°"},
                   {"maskFeather", tr("Mask Feather"), 10, 0, 1000, 0.5, 1, ""},
                   {"maskOpacity", tr("Mask Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"maskExpansion", tr("Mask Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                   {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false}},
                  // A polygon's or path's points, relative to the mask's box.
                  {{"maskPoints", tr("Mask Points"), "", "hidden"}}});
        // Unassigned masks (Premiere 26): masks drawn with no effect picked
        // wait here, changing nothing, until assigned to an effect.
        d.append({"masks", tr("Masks"), "", true, false,
                  {{"maskShape", tr("Mask"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle"), tr("4-Point Polygon"), tr("Free Draw Bezier")}, false},
                   {"maskX", tr("Mask Center X"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskY", tr("Mask Center Y"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskWidth", tr("Mask Width"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskHeight", tr("Mask Height"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskRotation", tr("Mask Rotation"), 0, -36000, 36000, 0.5, 1, "°"},
                   {"maskFeather", tr("Mask Feather"), 10, 0, 1000, 0.5, 1, ""},
                   {"maskOpacity", tr("Mask Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"maskExpansion", tr("Mask Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                   {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"maskPoints", tr("Mask Points"), "", "hidden"}}});
        // Time Remapping: the picture's speed, keyframed for ramps, freezes
        // aside (Frame Hold does those). Video only; linked audio plays on.
        d.append({"timeRemap", tr("Time Remapping"), "", true, true,
                  {{"speed", tr("Speed"), 100, 1, 1000, 1, 1, " %"}}});
        // Graphic layers share a transform and Premiere's Appearance
        // (fill, stroke, shadow), all keyframable.
        const QVector<ParamDef> transform{
            {"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
            {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
            {"scale", tr("Scale"), 100, 0, 5000, 1, 1, " %"},
            {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
            {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"}};
        const QVector<ParamDef> appearance{
            {"fillOn", tr("Fill"), 1, 0, 1, 1, 0, "", {}, false},
            {"strokeOn", tr("Stroke"), 0, 0, 1, 1, 0, "", {}, false},
            {"outline", tr("Stroke Width"), 4, 0, 200, 0.5, 1, ""},
            {"strokePosition", tr("Stroke Position"), 0, 0, 2, 1, 0, "", {tr("Outer"), tr("Center"), tr("Inner")}, false},
            // Stroke style: dashes, and its joins and ends (Preferences >
            // Graphics unless set here).
            {"strokeDash", tr("Stroke Dashes"), 0, 0, 1, 1, 0, "", {}, false},
            {"dashLength", tr("Dash Length"), 20, 0.5, 2000, 0.5, 1, ""},
            {"dashGap", tr("Dash Gap"), 12, 0.5, 2000, 0.5, 1, ""},
            {"strokeJoin", tr("Line Join"), 0, 0, 3, 1, 0, "", {tr("As Preferences"), tr("Miter"), tr("Round"), tr("Bevel")}, false},
            {"strokeCap", tr("Line Cap"), 0, 0, 3, 1, 0, "", {tr("As Preferences"), tr("Butt"), tr("Round"), tr("Projecting")}, false},
            // A second stroke, outside the first.
            {"stroke2On", tr("Second Stroke"), 0, 0, 1, 1, 0, "", {}, false},
            {"outline2", tr("Second Stroke Width"), 4, 0, 200, 0.5, 1, ""},
            // Depth: the letters (or shape) extruded at an angle, as the
            // Legacy Titler's Depth stroke.
            {"depthOn", tr("Depth"), 0, 0, 1, 1, 0, "", {}, false},
            {"depthSize", tr("Depth Size"), 12, 0, 300, 0.5, 1, ""},
            {"depthAngle", tr("Depth Angle"), 135, -360, 360, 1, 0, "°"},
            // Linear Gradient fills turn by this angle: 90 runs left to right, 180 top to bottom.
            {"gradientAngle", tr("Gradient Angle"), 90, -360, 360, 1, 0, "°"},
            {"shadowOn", tr("Shadow"), 0, 0, 1, 1, 0, "", {}, false},
            {"shadowOpacity", tr("Shadow Opacity"), 75, 0, 100, 0.5, 0, " %"},
            {"shadowAngle", tr("Shadow Angle"), 135, -360, 360, 1, 0, "°"},
            {"shadowDistance", tr("Shadow Distance"), 7, 0, 500, 0.5, 1, ""},
            {"shadowSize", tr("Shadow Blur"), 10, 0, 300, 0.5, 1, ""},
            // A second shadow: a glow or a far, soft one under the first.
            {"shadow2On", tr("Second Shadow"), 0, 0, 1, 1, 0, "", {}, false},
            {"shadow2Opacity", tr("Second Shadow Opacity"), 50, 0, 100, 0.5, 0, " %"},
            {"shadow2Angle", tr("Second Shadow Angle"), 135, -360, 360, 1, 0, "°"},
            {"shadow2Distance", tr("Second Shadow Distance"), 20, 0, 500, 0.5, 1, ""},
            {"shadow2Size", tr("Second Shadow Blur"), 30, 0, 300, 0.5, 1, ""}};
        EffectDef text{"text", tr("Text"), "", true, false,
                       transform + QVector<ParamDef>{{"size", tr("Font Size"), 96, 4, 1000, 1, 0, ""},
                                                     {"tracking", tr("Tracking"), 0, -200, 1000, 1, 0, ""},
                                                     {"leading", tr("Leading"), 0, -500, 500, 1, 0, ""},
                                                     {"baselineShift", tr("Baseline Shift"), 0, -500, 500, 1, 0, ""},
                                                     {"tsume", tr("Tsume"), 0, 0, 100, 1, 0, " %"},
                                                     {"fauxBold", tr("Faux Bold"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"fauxItalic", tr("Faux Italic"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"underline", tr("Underline"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"maskWithText", tr("Mask with Text"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"maskInvert", tr("Invert Mask"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"bgOpacity", tr("Background"), 0, 0, 100, 1, 0, " %"},
                                                     {"bgPadding", tr("Background Size"), 30, 0, 300, 1, 0, " %"},
                                                     {"bgRadius", tr("Background Corner Radius"), 0, 0, 500, 1, 0, ""},
                                                     {"bgPerLine", tr("Background Per Line"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"tabWidth", tr("Tab Width"), 100, 4, 2000, 1, 0, ""},
                                                     // Paragraph text (the Type tool dragged): lines wrap at this
                                                     // width; 0 is point text, one line per Return.
                                                     {"boxWidth", tr("Text Box Width"), 0, 0, 20000, 1, 0, "", {}, false},
                                                     // Its height: lines past it stay hidden; 0 grows with the text.
                                                     {"boxHeight", tr("Text Box Height"), 0, 0, 20000, 1, 0, "", {}, false},
                                                     // Text on a path (textpath.h): the guide's size, where
                                                     // the text sits on it, and how.
                                                     {"pathWidth", tr("Path Width"), 800, 1, 20000, 1, 0, ""},
                                                     {"pathHeight", tr("Path Height"), 800, 1, 20000, 1, 0, ""},
                                                     {"pathOffset", tr("Path Offset"), 50, -1000, 1000, 0.1, 1, " %"},
                                                     {"pathShift", tr("Path Baseline Shift"), 0, -2000, 2000, 1, 0, ""},
                                                     {"pathFlip", tr("Flip Path"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"pathPerpendicular", tr("Perpendicular to Path"), 1, 0, 1, 1, 0, "", {}, false},
                                                     // Text animator (textpath.h): a range selector and what
                                                     // the selected characters take.
                                                     {"animOn", tr("Text Animator"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"animBy", tr("Animate By"), 0, 0, 3, 1, 0, "",
                                                      {tr("Characters"), tr("Characters Excluding Spaces"), tr("Words"), tr("Lines")}, false},
                                                     {"animShape", tr("Range Shape"), 0, 0, 5, 1, 0, "",
                                                      {tr("Square"), tr("Ramp Up"), tr("Ramp Down"), tr("Triangle"), tr("Round"), tr("Smooth")}, false},
                                                     {"animStart", tr("Range Start"), 0, 0, 100, 0.1, 1, " %"},
                                                     {"animEnd", tr("Range End"), 100, 0, 100, 0.1, 1, " %"},
                                                     {"animOffset", tr("Range Offset"), 0, -200, 200, 0.1, 1, " %"},
                                                     {"animAmount", tr("Animator Amount"), 100, -100, 100, 0.5, 0, " %"},
                                                     {"animRandom", tr("Randomize Order"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"animSeed", tr("Random Seed"), 0, 0, 10000, 1, 0, "", {}, false},
                                                     {"animX", tr("Animator Position X"), 0, -10000, 10000, 1, 1, ""},
                                                     {"animY", tr("Animator Position Y"), 0, -10000, 10000, 1, 1, ""},
                                                     {"animScale", tr("Animator Scale"), 100, 0, 1000, 0.5, 1, " %"},
                                                     {"animRotation", tr("Animator Rotation"), 0, -3600, 3600, 0.5, 1, "°"},
                                                     {"animOpacity", tr("Animator Opacity"), 100, 0, 100, 0.5, 0, " %"},
                                                     {"animTracking", tr("Animator Tracking"), 0, -500, 500, 0.5, 1, ""},
                                                     {"animBlur", tr("Animator Blur"), 0, 0, 200, 0.5, 1, ""},
                                                     {"animScramble", tr("Scramble"), 0, 0, 1, 1, 0, "", {}, false},
                                                     {"animFillOn", tr("Animator Fill"), 0, 0, 1, 1, 0, "", {}, false}} + appearance,
                       {{"text", tr("Text"), tr("Title"), "text"},
                        {"font", tr("Font"), "Noto Sans", "font"},
                        {"weight", tr("Weight"), "Bold", "choice", {"Regular", "Medium", "Bold", "Black"}},
                        {"style", tr("Style"), "Normal", "choice", {"Normal", "Italic"}},
                        {"align", tr("Alignment"), "Center", "choice", {"Left", "Center", "Right", "Justify Left", "Justify Center", "Justify Right", "Justify All"}},
                        {"caps", tr("Case"), "Normal", "choice", {"Normal", "All Caps", "Small Caps"}},
                        {"script", tr("Position"), "Normal", "choice", {"Normal", "Superscript", "Subscript"}},
                        {"kerning", tr("Kerning"), "Metrics", "choice", {"Metrics", "None"}},
                        {"orientation", tr("Orientation"), "Horizontal", "choice", {"Horizontal", "Vertical"}},
                        {"textPath", tr("Path"), "None", "choice", {"None", "Circle", "Arc", "Wave", "Shape Layer"}},
                        // The Shape layer (its uid) whose outline the text follows.
                        {"textPathLayer", tr("Path Layer"), "", "hidden"},
                        {"animFillColor", tr("Animator Fill Color"), "#ffcc00", "color"},
                        {"fillType", tr("Fill Type"), "Solid", "choice", {"Solid", "Linear Gradient", "Radial Gradient"}},
                        {"color", tr("Fill Color"), "#ffffff", "color"},
                        {"color2", tr("Gradient End Color"), "#3a6ea5", "color"},
                        // The gradient's stops, each with its opacity (compositor.h gradientStops).
                        {"gradientStops", tr("Gradient"), "", "gradient"},
                        {"outlineColor", tr("Stroke Color"), "#000000", "color"},
                        {"outlineColor2", tr("Second Stroke Color"), "#ffffff", "color"},
                        {"depthColor", tr("Depth Color"), "#404040", "color"},
                        {"shadowColor", tr("Shadow Color"), "#000000", "color"},
                        {"shadow2Color", tr("Second Shadow Color"), "#000000", "color"},
                        {"bgColor", tr("Background Color"), "#000000", "color"}}};
        text.layer = true;
        d.append(text);
        EffectDef shape{"shape", tr("Shape"), "", true, false,
                        transform + QVector<ParamDef>{{"width", tr("Width"), 600, 1, 20000, 1, 0, ""},
                                                      {"height", tr("Height"), 120, 1, 20000, 1, 0, ""},
                                                      {"corner", tr("Roundness"), 0, 0, 100, 0.5, 1, " %"},
                                                      {"sides", tr("Sides"), 6, 3, 64, 1, 0, ""},
                                                      // A Path shape left open: a line from its first point to its last.
                                                      {"pathOpen", tr("Open Path"), 0, 0, 1, 1, 0, "", {}, false},
                                                      // Mask with Shape, as Mask with Text: the shape cuts its outline
                                                      // out of the layers under it (inverted: keeps only that).
                                                      {"maskWithShape", tr("Mask with Shape"), 0, 0, 1, 1, 0, "", {}, false},
                                                      {"maskInvert", tr("Invert Mask"), 0, 0, 1, 1, 0, "", {}, false}} + appearance + shapelayer::params(),
                        {{"shape", tr("Shape"), "Rectangle", "choice", {"Rectangle", "Ellipse", "Polygon", "Star", "Path"}},
                         // The Pen tool's points: "x,y,hx,hy;..." in the box (-0.5..0.5), hx,hy the out handle.
                         {"path", tr("Path"), "", "hidden"},
                         {"fillType", tr("Fill Type"), "Solid", "choice", {"Solid", "Linear Gradient", "Radial Gradient"}},
                         {"color", tr("Fill Color"), "#2d8ceb", "color"},
                         {"color2", tr("Gradient End Color"), "#0b2a4a", "color"},
                         {"gradientStops", tr("Gradient"), "", "gradient"},
                         {"outlineColor", tr("Stroke Color"), "#ffffff", "color"},
                         {"outlineColor2", tr("Second Stroke Color"), "#000000", "color"},
                         {"depthColor", tr("Depth Color"), "#404040", "color"},
                         {"shadowColor", tr("Shadow Color"), "#000000", "color"},
                         {"shadow2Color", tr("Second Shadow Color"), "#000000", "color"}}};
        shape.layer = true;
        d.append(shape);
        // New Layer > From File: a still image as a layer of the graphic,
        // at its own size, moved and faded like the others.
        EffectDef image{"image", tr("Image"), "", true, false,
                        transform + QVector<ParamDef>{{"shadowOn", tr("Shadow"), 0, 0, 1, 1, 0, "", {}, false},
                                                      {"shadowOpacity", tr("Shadow Opacity"), 75, 0, 100, 0.5, 0, " %"},
                                                      {"shadowAngle", tr("Shadow Angle"), 135, -360, 360, 1, 0, "°"},
                                                      {"shadowDistance", tr("Shadow Distance"), 7, 0, 500, 0.5, 1, ""},
                                                      {"shadowSize", tr("Shadow Blur"), 10, 0, 300, 0.5, 1, ""}},
                        {{"path", tr("File"), "", "file"},
                         {"shadowColor", tr("Shadow Color"), "#000000", "color"}}};
        image.layer = true;
        d.append(image);
        d.append({"matte", tr("Color"), "", true, true, {}, {{"color", tr("Color"), "#3a6ea5", "color"}}});
        d.append({"lumetri", tr("Color Studio"), "Video Effects/Color Correction", true, false,
                  {// Each section turns off on its own, as the panel's checkboxes do.
                   {"basicOn", tr("Basic Correction"), 1, 0, 1, 1, 0, "", {}, false},
                   {"exposure", tr("Exposure"), 0, -5, 5, 0.02, 2, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"highlights", tr("Highlights"), 0, -100, 100, 0.5, 1, ""},
                   {"shadows", tr("Shadows"), 0, -100, 100, 0.5, 1, ""},
                   {"whites", tr("Whites"), 0, -100, 100, 0.5, 1, ""},
                   {"blacks", tr("Blacks"), 0, -100, 100, 0.5, 1, ""},
                   {"temperature", tr("Temperature"), 0, -100, 100, 0.5, 1, ""},
                   {"tint", tr("Tint"), 0, -100, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"vibrance", tr("Vibrance"), 0, -100, 100, 0.5, 1, ""},
                   // HDR sequences (A1 145): the level Basic Correction
                   // treats as white, and how bright what's above it (the
                   // specular highlights) comes out, about a stop either way.
                   {"hdrWhite", tr("HDR White"), 203, 100, 10000, 10, 0, " nits"},
                   {"hdrSpecular", tr("HDR Specular"), 0, -100, 100, 0.5, 1, ""},
                   {"hdrPeak", tr("HDR Peak"), 10000, 400, 10000, 10, 0, " nits"},
                   // Creative
                   {"creativeOn", tr("Creative"), 1, 0, 1, 1, 0, "", {}, false},
                   {"lookIntensity", tr("Look Intensity"), 100, 0, 200, 0.5, 1, ""},
                   {"fadedFilm", tr("Faded Film"), 0, 0, 100, 0.5, 1, ""},
                   {"creativeSharpen", tr("Sharpen"), 0, 0, 100, 0.5, 1, ""},
                   {"creativeVibrance", tr("Creative Vibrance"), 0, -100, 100, 0.5, 1, ""},
                   {"creativeSaturation", tr("Creative Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"shadowTintX", tr("Shadow Tint X"), 0, -1, 1, 0.005, 3, ""},
                   {"shadowTintY", tr("Shadow Tint Y"), 0, -1, 1, 0.005, 3, ""},
                   {"highlightTintX", tr("Highlight Tint X"), 0, -1, 1, 0.005, 3, ""},
                   {"highlightTintY", tr("Highlight Tint Y"), 0, -1, 1, 0.005, 3, ""},
                   {"tintBalance", tr("Tint Balance"), 0, -100, 100, 0.5, 1, ""},
                   // Curves and Color Wheels
                   {"curvesOn", tr("Curves"), 1, 0, 1, 1, 0, "", {}, false},
                   {"wheelsOn", tr("Color Wheels & Match"), 1, 0, 1, 1, 0, "", {}, false},
                   {"liftX", tr("Shadows X"), 0, -1, 1, 0.005, 3, ""},
                   {"liftY", tr("Shadows Y"), 0, -1, 1, 0.005, 3, ""},
                   {"liftL", tr("Shadows Level"), 0, -100, 100, 0.5, 1, ""},
                   {"gammaX", tr("Midtones X"), 0, -1, 1, 0.005, 3, ""},
                   {"gammaY", tr("Midtones Y"), 0, -1, 1, 0.005, 3, ""},
                   {"gammaL", tr("Midtones Level"), 0, -100, 100, 0.5, 1, ""},
                   {"gainX", tr("Highlights X"), 0, -1, 1, 0.005, 3, ""},
                   {"gainY", tr("Highlights Y"), 0, -1, 1, 0.005, 3, ""},
                   {"gainL", tr("Highlights Level"), 0, -100, 100, 0.5, 1, ""},
                   // HDR Range: the signal level the wheels span, in percent
                   // of SDR white; above 100 the highlights wheel reaches
                   // further up and shadows and midtones pivot higher.
                   {"wheelHdrRange", tr("HDR Range"), 100, 100, 1000, 1, 0, ""},
                   // HSL Secondary
                   {"hslOn", tr("HSL Secondary"), 0, 0, 1, 1, 0, "", {}, false},
                   {"hslHue", tr("Key Hue"), 0, 0, 360, 1, 0, "°"},
                   {"hslRange", tr("Key Hue Range"), 40, 1, 180, 0.5, 0, "°"},
                   {"hslSoftness", tr("Key Softness"), 30, 0, 100, 0.5, 1, ""},
                   {"hslSatMin", tr("Key Saturation Min"), 10, 0, 100, 0.5, 1, ""},
                   {"hslLumMin", tr("Key Lightness Min"), 0, 0, 100, 0.5, 1, ""},
                   {"hslLumMax", tr("Key Lightness Max"), 100, 0, 100, 0.5, 1, ""},
                   {"hslHueShift", tr("Hue Shift"), 0, -180, 180, 0.5, 1, "°"},
                   {"hslSaturation", tr("Key Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"hslLuminance", tr("Key Lightness"), 0, -100, 100, 0.5, 1, ""},
                   {"hslInvert", tr("Invert Mask"), 0, 0, 1, 1, 0, "", {}, false},
                   // Refine: the key as a picture, specks removed and its edge softened.
                   {"hslDenoise", tr("Refine Denoise"), 0, 0, 100, 0.5, 1, ""},
                   {"hslBlur", tr("Refine Blur"), 0, 0, 100, 0.5, 1, ""},
                   {"hslPreview", tr("Key Preview"), 0, 0, 3, 1, 0, "", {tr("Off"), tr("Color/Gray"), tr("Color/Black"), tr("White/Black")}, false},
                   {"hslWheels", tr("Correction Wheels"), 0, 0, 1, 1, 0, "", {tr("Single"), tr("Three-Way")}, false},
                   {"hslMidX", tr("Correction X"), 0, -1, 1, 0.005, 3, ""},
                   {"hslMidY", tr("Correction Y"), 0, -1, 1, 0.005, 3, ""},
                   {"hslLowX", tr("Correction Shadows X"), 0, -1, 1, 0.005, 3, ""},
                   {"hslLowY", tr("Correction Shadows Y"), 0, -1, 1, 0.005, 3, ""},
                   {"hslHighX", tr("Correction Highlights X"), 0, -1, 1, 0.005, 3, ""},
                   {"hslHighY", tr("Correction Highlights Y"), 0, -1, 1, 0.005, 3, ""},
                   {"hslTemperature", tr("Correction Temperature"), 0, -100, 100, 0.5, 1, ""},
                   {"hslTint", tr("Correction Tint"), 0, -100, 100, 0.5, 1, ""},
                   {"hslContrast", tr("Correction Contrast"), 0, -100, 100, 0.5, 1, ""},
                   // Vignette
                   {"vignetteOn", tr("Vignette"), 1, 0, 1, 1, 0, "", {}, false},
                   {"vignetteAmount", tr("Vignette Amount"), 0, -3, 3, 0.01, 2, ""},
                   {"vignetteMidpoint", tr("Vignette Midpoint"), 50, 0, 100, 0.5, 1, ""},
                   {"vignetteFeather", tr("Vignette Feather"), 50, 0, 100, 0.5, 1, ""},
                   {"vignetteRoundness", tr("Vignette Roundness"), 0, -100, 100, 0.5, 1, ""},
                   // A mask keeps the grade to one area (Effect Controls),
                   // with Opacity's shapes and tracking.
                   {"maskShape", tr("Mask"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle"), tr("4-Point Polygon"), tr("Free Draw Bezier")}, false},
                   {"maskX", tr("Mask Center X"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskY", tr("Mask Center Y"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskWidth", tr("Mask Width"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskHeight", tr("Mask Height"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskRotation", tr("Mask Rotation"), 0, -36000, 36000, 0.5, 1, "°"},
                   {"maskFeather", tr("Mask Feather"), 10, 0, 1000, 0.5, 1, ""},
                   {"maskOpacity", tr("Mask Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"maskExpansion", tr("Mask Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                   {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"look", tr("Look"), "", "look"},
                   {"maskPoints", tr("Mask Points"), "", "hidden"},
                   {"curveMaster", tr("RGB Curve"), "0,0;1,1", "curve"},
                   {"curveRed", tr("Red Curve"), "0,0;1,1", "curve"},
                   {"curveGreen", tr("Green Curve"), "0,0;1,1", "curve"},
                   {"curveBlue", tr("Blue Curve"), "0,0;1,1", "curve"},
                   {"curveHueSat", tr("Hue Saturation Curve"), "", "curve"},
                   {"curveHueHue", tr("Hue vs Hue Curve"), "", "curve"},
                   {"curveHueLuma", tr("Hue vs Luma Curve"), "", "curve"},
                   {"curveLumaSat", tr("Luma vs Saturation Curve"), "", "curve"},
                   {"curveSatSat", tr("Saturation vs Saturation Curve"), "", "curve"}}});
        d.append({"bw", tr("Black & White"), "Video Effects/Image Control", true, false,
                  {{"amount", tr("Amount"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"tint", tr("Tint"), "Video Effects/Image Control", true, false,
                  {{"amount", tr("Amount to Tint"), 100, 0, 100, 0.5, 1, " %"}},
                  {{"black", tr("Map Black To"), "#1a1030", "color"}, {"white", tr("Map White To"), "#ffe9c4", "color"}}});
        d.append({"invert", tr("Invert"), "Video Effects/Channel", true, false,
                  {{"amount", tr("Blend With Original"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        // Layer effects with a pass of their own (layerfx.h). Points are in
        // the clip's frame, origin top-left, with defaults for 1920 x 1080
        // that layerfx::fitDefaults() moves to the sequence's frame.
        {
            const QStringList generatorModes{tr("None"), tr("Normal"), tr("Add"), tr("Multiply"), tr("Screen"), tr("Overlay"),
                                             tr("Soft Light"), tr("Hard Light"), tr("Color Dodge"), tr("Color Burn"),
                                             tr("Darken"), tr("Lighten"), tr("Difference"), tr("Exclusion")};
            const QStringList pins{tr("None"), tr("Pin All"), tr("Pin Horizontal"), tr("Pin Vertical"), tr("Pin Left"),
                                   tr("Pin Top"), tr("Pin Right"), tr("Pin Bottom")};
            const QStringList frameLayouts{tr("Monoscopic"), tr("Stereoscopic - Over/Under"), tr("Stereoscopic - Side by Side")};
            const ParamDef layout{"layout", tr("Frame Layout"), 0, 0, 2, 1, 0, "", frameLayouts, false};

            QVector<ParamDef> lighting;
            QVector<StringDef> lightColors;
            for (int i = 1; i <= 5; ++i) {
                const QString n = QString::number(i), light = tr("Light %1").arg(i);
                lighting.append({"l" + n + "Type", light + " " + tr("Light Type"), i == 1 ? 3.0 : 0.0, 0, 3, 1, 0, "",
                                 {tr("None"), tr("Directional"), tr("Omni"), tr("Spotlight")}, false});
                lighting.append({"l" + n + "X", light + " " + tr("Center X"), 960, -20000, 20000, 1, 1, ""});
                lighting.append({"l" + n + "Y", light + " " + tr("Center Y"), 540, -20000, 20000, 1, 1, ""});
                lighting.append({"l" + n + "Major", light + " " + tr("Major Radius"), 50, 0, 100, 0.5, 1, ""});
                lighting.append({"l" + n + "Minor", light + " " + tr("Minor Radius"), 35, 0, 100, 0.5, 1, ""});
                lighting.append({"l" + n + "Angle", light + " " + tr("Angle"), 0, -36000, 36000, 1, 1, "°"});
                lighting.append({"l" + n + "Intensity", light + " " + tr("Intensity"), 20, -100, 100, 0.5, 1, ""});
                lighting.append({"l" + n + "Focus", light + " " + tr("Focus"), 40, -100, 100, 0.5, 1, ""});
                lightColors.append({"l" + n + "Color", light + " " + tr("Light Color"), "#ffffff", "color"});
            }
            lighting += QVector<ParamDef>{{"ambientIntensity", tr("Ambience Intensity"), 20, -100, 100, 0.5, 1, ""},
                                          {"surfaceGloss", tr("Surface Gloss"), 0, -100, 100, 0.5, 1, ""},
                                          {"surfaceMaterial", tr("Surface Material"), 0, -100, 100, 0.5, 1, ""},
                                          {"exposure", tr("Exposure"), 0, -100, 100, 0.5, 1, ""},
                                          // Bump Layer counts video tracks from the bottom, as Track Matte Key does.
                                          {"bumpLayer", tr("Bump Layer"), 0, 0, 12, 1, 0, "",
                                           {tr("None"), tr("Video 1"), tr("Video 2"), tr("Video 3"), tr("Video 4"),
                                            tr("Video 5"), tr("Video 6"), tr("Video 7"), tr("Video 8"), tr("Video 9"),
                                            tr("Video 10"), tr("Video 11"), tr("Video 12")}, false},
                                          {"bumpChannel", tr("Bump Channel"), 4, 0, 4, 1, 0, "",
                                           {tr("R"), tr("G"), tr("B"), tr("A"), tr("Luminance")}, false},
                                          {"bumpHeight", tr("Bump Height"), 1, 0, 100, 0.1, 1, ""},
                                          {"whiteIsHigh", tr("White is High"), 1, 0, 1, 1, 0, "", {}, false}};
            lightColors.append({"ambientColor", tr("Ambience Light Color"), "#ffffff", "color"});
            d.append({"lightingEffects", tr("Lighting Effects"), "Video Effects/Adjust", true, false, lighting, lightColors});

            d.append({"cameraBlur", tr("Camera Blur"), "Video Effects/Blur & Sharpen", true, false,
                      {{"percent", tr("Percent Blur"), 0, 0, 100, 0.5, 1, ""}}, {}});
            d.append({"reduceFlicker", tr("Reduce Interlace Flicker"), "Video Effects/Blur & Sharpen", true, false,
                      {{"softness", tr("Softness"), 1, 0, 10, 0.05, 2, ""}}, {}});

            d.append({"cornerPin", tr("Corner Pin"), "Video Effects/Distort", true, false,
                      {{"ulX", tr("Upper Left X"), 0, -20000, 20000, 1, 1, ""},
                       {"ulY", tr("Upper Left Y"), 0, -20000, 20000, 1, 1, ""},
                       {"urX", tr("Upper Right X"), 1920, -20000, 20000, 1, 1, ""},
                       {"urY", tr("Upper Right Y"), 0, -20000, 20000, 1, 1, ""},
                       {"llX", tr("Lower Left X"), 0, -20000, 20000, 1, 1, ""},
                       {"llY", tr("Lower Left Y"), 1080, -20000, 20000, 1, 1, ""},
                       {"lrX", tr("Lower Right X"), 1920, -20000, 20000, 1, 1, ""},
                       {"lrY", tr("Lower Right Y"), 1080, -20000, 20000, 1, 1, ""}}, {}});
            {
                // Puppet: pins put on the picture in the Program Monitor bend
                // it (fx_puppet.cpp). Every pin has a slot of its own: where
                // it was put (Rest, fixed) and where it is (Position, keyed
                // as it moves); Effect Controls shows only the slots in use.
                QVector<ParamDef> puppet{
                    {"triangles", tr("Triangles"), 350, 50, 1500, 10, 0, "", {}, false},
                    {"expansion", tr("Expansion"), 3, 0, 200, 0.5, 1, "", {}, false},
                    {"showMesh", tr("Show Mesh"), 0, 0, 1, 1, 0, "", {}, false}};
                for (int slot = 1; slot <= puppet::kMaxPins; ++slot) {
                    const QString pin = tr("Pin %1").arg(slot);
                    puppet.append({puppet::pinKey(slot, "X"), pin + " X", 0, -20000, 20000, 1, 1, ""});
                    puppet.append({puppet::pinKey(slot, "Y"), pin + " Y", 0, -20000, 20000, 1, 1, ""});
                    puppet.append({puppet::pinKey(slot, "RestX"), pin + " " + tr("Rest X"), 0, -20000, 20000, 1, 1, "", {}, false});
                    puppet.append({puppet::pinKey(slot, "RestY"), pin + " " + tr("Rest Y"), 0, -20000, 20000, 1, 1, "", {}, false});
                    puppet.append({puppet::pinKey(slot, "On"), pin, 0, 0, 1, 1, 0, "", {}, false});
                }
                d.append({"puppet", tr("Puppet"), "Video Effects/Distort", true, false, puppet, {}});
            }
            d.append({"magnify", tr("Magnify"), "Video Effects/Distort", true, false,
                      {{"shape", tr("Shape"), 0, 0, 1, 1, 0, "", {tr("Circle"), tr("Square")}, false},
                       {"centerX", tr("Center X"), 960, -20000, 20000, 1, 1, ""},
                       {"centerY", tr("Center Y"), 540, -20000, 20000, 1, 1, ""},
                       {"magnification", tr("Magnification"), 200, 100, 600, 1, 1, ""},
                       {"link", tr("Link"), 0, 0, 2, 1, 0, "",
                        {tr("None"), tr("Size To Magnification"), tr("Size & Feather To Magnification")}, false},
                       {"size", tr("Size"), 200, 10, 4000, 1, 1, ""},
                       {"feather", tr("Feather"), 0, 0, 2000, 0.5, 1, ""},
                       {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                       {"scaling", tr("Scaling"), 0, 0, 2, 1, 0, "", {tr("Standard"), tr("Soft"), tr("Scatter")}, false},
                       {"blendMode", tr("Blending Mode"), 0, 0, 12, 1, 0, "", generatorModes.mid(1), false}}, {}});
            d.append({"offset", tr("Offset"), "Video Effects/Distort", true, false,
                      {{"shiftX", tr("Shift Center To X"), 960, -20000, 20000, 1, 1, ""},
                       {"shiftY", tr("Shift Center To Y"), 540, -20000, 20000, 1, 1, ""},
                       {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
            d.append({"spherize", tr("Spherize"), "Video Effects/Distort", true, false,
                      {{"radius", tr("Radius"), 0, 0, 2500, 1, 1, ""},
                       {"centerX", tr("Center of Sphere X"), 960, -20000, 20000, 1, 1, ""},
                       {"centerY", tr("Center of Sphere Y"), 540, -20000, 20000, 1, 1, ""}}, {}});
            d.append({"turbulentDisplace", tr("Turbulent Displace"), "Video Effects/Distort", true, false,
                      {{"displacement", tr("Displacement"), 0, 0, 8, 1, 0, "",
                        {tr("Turbulent"), tr("Bulge"), tr("Twist"), tr("Turbulent Smoother"), tr("Bulge Smoother"),
                         tr("Twist Smoother"), tr("Vertical Displacement"), tr("Horizontal Displacement"), tr("Cross Displacement")}, false},
                       {"amount", tr("Amount"), 50, -1000, 1000, 0.5, 1, ""},
                       {"size", tr("Size"), 100, 2, 1000, 0.5, 1, ""},
                       {"offsetX", tr("Offset (Turbulence) X"), 960, -20000, 20000, 1, 1, ""},
                       {"offsetY", tr("Offset (Turbulence) Y"), 540, -20000, 20000, 1, 1, ""},
                       {"complexity", tr("Complexity"), 1, 1, 10, 0.1, 1, ""},
                       {"evolution", tr("Evolution"), 0, -36000, 36000, 1, 1, "°"},
                       {"cycle", tr("Cycle Evolution"), 0, 0, 1, 1, 0, "", {}, false},
                       {"revolutions", tr("Cycle (in Revolutions)"), 1, 1, 1000, 1, 0, ""},
                       {"seed", tr("Random Seed"), 0, 0, 10000, 1, 0, ""},
                       {"pinning", tr("Pinning"), 0, 0, 7, 1, 0, "", pins, false},
                       {"antialiasing", tr("Antialiasing for Best Quality"), 0, 0, 1, 1, 0, "", {tr("Low"), tr("High")}, false}}, {}});
            d.append({"twirl", tr("Twirl"), "Video Effects/Distort", true, false,
                      {{"angle", tr("Angle"), 50, -36000, 36000, 1, 1, "°"},
                       {"radius", tr("Twirl Radius"), 30, 0, 100, 0.5, 1, ""},
                       {"centerX", tr("Twirl Center X"), 960, -20000, 20000, 1, 1, ""},
                       {"centerY", tr("Twirl Center Y"), 540, -20000, 20000, 1, 1, ""}}, {}});
            d.append({"waveWarp", tr("Wave Warp"), "Video Effects/Distort", true, false,
                      {{"waveType", tr("Wave Type"), 0, 0, 8, 1, 0, "",
                        {tr("Sine"), tr("Square"), tr("Triangle"), tr("Sawtooth"), tr("Circle"), tr("Semicircle"),
                         tr("Uncircle"), tr("Noise"), tr("Smooth Noise")}, false},
                       {"height", tr("Wave Height"), 10, -1000, 1000, 0.5, 0, ""},
                       {"width", tr("Wave Width"), 40, 1, 1000, 0.5, 0, ""},
                       {"direction", tr("Direction"), 90, -36000, 36000, 1, 1, "°"},
                       {"speed", tr("Wave Speed"), 1, -10, 10, 0.05, 1, ""},
                       {"pinning", tr("Pinning"), 0, 0, 8, 1, 0, "",
                        {tr("None"), tr("All Edges"), tr("Center"), tr("Left Edge"), tr("Top Edge"), tr("Right Edge"),
                         tr("Bottom Edge"), tr("Horizontal Edges"), tr("Vertical Edges")}, false},
                       {"phase", tr("Phase"), 0, -36000, 36000, 1, 1, "°"},
                       {"antialiasing", tr("Antialiasing (Best Quality)"), 0, 0, 2, 1, 0, "", {tr("Low"), tr("Medium"), tr("High")}, false}}, {}});
            d.append({"rollingShutter", tr("Rolling Shutter Repair"), "Video Effects/Distort", true, false,
                      {{"rate", tr("Rolling Shutter Rate"), 50, 0, 100, 0.5, 1, " %", {}, false},
                       {"scan", tr("Scan Direction"), 0, 0, 3, 1, 0, "",
                        {tr("Top → Bottom"), tr("Bottom → Top"), tr("Left → Right"), tr("Right → Left")}, false},
                       {"method", tr("Method"), 0, 0, 1, 1, 0, "", {tr("Warp"), tr("Pixel Motion")}, false},
                       {"detailed", tr("Detailed Analysis"), 0, 0, 1, 1, 0, "", {}, false},
                       {"detail", tr("Pixel Motion Detail"), 20, 0, 100, 0.5, 1, "", {}, false}}, {}});

            d.append({"fourColorGradient", tr("4-Color Gradient"), "Video Effects/Generate", true, false,
                      {{"p1X", tr("Point 1 X"), 192, -20000, 20000, 1, 1, ""},
                       {"p1Y", tr("Point 1 Y"), 108, -20000, 20000, 1, 1, ""},
                       {"p2X", tr("Point 2 X"), 1728, -20000, 20000, 1, 1, ""},
                       {"p2Y", tr("Point 2 Y"), 108, -20000, 20000, 1, 1, ""},
                       {"p3X", tr("Point 3 X"), 192, -20000, 20000, 1, 1, ""},
                       {"p3Y", tr("Point 3 Y"), 972, -20000, 20000, 1, 1, ""},
                       {"p4X", tr("Point 4 X"), 1728, -20000, 20000, 1, 1, ""},
                       {"p4Y", tr("Point 4 Y"), 972, -20000, 20000, 1, 1, ""},
                       {"blend", tr("Blend"), 100, 1, 1000, 0.5, 1, ""},
                       {"jitter", tr("Jitter"), 0, 0, 100, 0.5, 1, " %"},
                       {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                       {"blendMode", tr("Blending Mode"), 0, 0, 13, 1, 0, "", generatorModes, false}},
                      {{"color1", tr("Color 1"), "#ffff00", "color"}, {"color2", tr("Color 2"), "#00ff00", "color"},
                       {"color3", tr("Color 3"), "#ff00ff", "color"}, {"color4", tr("Color 4"), "#0000ff", "color"}}});
            d.append({"lensFlare", tr("Lens Flare"), "Video Effects/Generate", true, false,
                      {{"centerX", tr("Flare Center X"), 480, -20000, 20000, 1, 1, ""},
                       {"centerY", tr("Flare Center Y"), 270, -20000, 20000, 1, 1, ""},
                       {"brightness", tr("Flare Brightness"), 100, 0, 300, 0.5, 1, " %"},
                       {"lensType", tr("Lens Type"), 0, 0, 2, 1, 0, "",
                        {tr("50-300mm Zoom"), tr("35mm Prime"), tr("105mm Prime")}, false},
                       {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}}, {}});
            d.append({"lightning", tr("Lightning"), "Video Effects/Generate", true, false,
                      {{"startX", tr("Start Point X"), 480, -20000, 20000, 1, 1, ""},
                       {"startY", tr("Start Point Y"), 108, -20000, 20000, 1, 1, ""},
                       {"endX", tr("End Point X"), 1440, -20000, 20000, 1, 1, ""},
                       {"endY", tr("End Point Y"), 972, -20000, 20000, 1, 1, ""},
                       {"segments", tr("Segments"), 7, 1, 100, 1, 0, ""},
                       {"amplitude", tr("Amplitude"), 10, 0, 100, 0.5, 1, ""},
                       {"detailLevel", tr("Detail Level"), 2, 0, 6, 1, 0, ""},
                       {"detailAmplitude", tr("Detail Amplitude"), 0.3, 0, 1, 0.01, 2, ""},
                       {"branching", tr("Branching"), 0.25, 0, 1, 0.01, 2, ""},
                       {"rebranching", tr("Rebranching"), 0, 0, 1, 0.01, 2, ""},
                       {"branchAngle", tr("Branch Angle"), 20, -180, 180, 1, 1, "°"},
                       {"branchSegLength", tr("Branch Seg. Length"), 0.5, 0, 1, 0.01, 2, ""},
                       {"branchSegments", tr("Branch Segments"), 4, 1, 20, 1, 0, ""},
                       {"branchWidth", tr("Branch Width"), 0.7, 0, 1, 0.01, 2, ""},
                       {"speed", tr("Speed"), 10, 0, 100, 0.5, 1, ""},
                       {"stability", tr("Stability"), 0.3, 0, 1, 0.01, 2, ""},
                       {"fixedEndpoint", tr("Fixed Endpoint"), 1, 0, 1, 1, 0, "", {}, false},
                       {"width", tr("Width"), 10, 0, 100, 0.5, 1, ""},
                       {"widthVariation", tr("Width Variation"), 0, 0, 1, 0.01, 2, ""},
                       {"coreWidth", tr("Core Width"), 0.4, 0, 1, 0.01, 2, ""},
                       {"pullForce", tr("Pull Force"), 0, -100, 100, 0.5, 1, ""},
                       {"pullDirection", tr("Pull Direction"), 0, -36000, 36000, 1, 1, "°"},
                       {"seed", tr("Random Seed"), 1, 0, 10000, 1, 0, ""},
                       {"blendMode", tr("Blending Mode"), 0, 0, 2, 1, 0, "", {tr("Normal"), tr("Add"), tr("Screen")}, false}},
                      {{"outsideColor", tr("Outside Color"), "#6633ff", "color"}, {"insideColor", tr("Inside Color"), "#ffffff", "color"}}});
            // Particles: snow, rain, sparks, dust or bokeh. Amounts, sizes,
            // speeds and lifetimes are percentages of the type's own, so
            // each type looks right at the defaults; Direction turns it from
            // its own heading. Drawn on the CPU for both renderers. The
            // emitter, birth, shape and rotation settings came later (A1
            // 82); their defaults (the whole frame, all along, the type's
            // own dots) draw what projects made before them drew.
            d.append({"particles", tr("Particles"), "Video Effects/Generate", true, false,
                      {{"type", tr("Type"), 0, 0, 5, 1, 0, "",
                        {tr("Snow"), tr("Rain"), tr("Sparks"), tr("Dust"), tr("Bokeh"), tr("Custom")}, false},
                       {"emitter", tr("Emitter"), 0, 0, 5, 1, 0, "",
                        {tr("Whole Frame"), tr("Point"), tr("Line"), tr("Box"), tr("Circle"), tr("Ring")}, false},
                       {"emitterX", tr("Emitter Position X"), 960, -20000, 20000, 1, 1, ""},
                       {"emitterY", tr("Emitter Position Y"), 540, -20000, 20000, 1, 1, ""},
                       {"emitterWidth", tr("Emitter Width"), 400, 0, 20000, 1, 1, ""},
                       {"emitterHeight", tr("Emitter Height"), 400, 0, 20000, 1, 1, ""},
                       {"emitterAngle", tr("Emitter Angle"), 0, -36000, 36000, 1, 1, "°"},
                       {"birthMode", tr("Birth"), 0, 0, 1, 1, 0, "", {tr("Continuous"), tr("Burst")}, false},
                       {"burstTime", tr("Burst Time"), 0, 0, 36000, 0.05, 2, " s"},
                       {"burstRepeat", tr("Burst Repeat"), 0, 0, 3600, 0.05, 2, " s"},
                       {"birthRate", tr("Birth Rate"), 100, 0, 1000, 1, 1, " %"},
                       {"size", tr("Size"), 100, 0, 1000, 1, 1, " %"},
                       {"sizeRandom", tr("Size Random"), 50, 0, 100, 0.5, 1, " %"},
                       {"speed", tr("Speed"), 100, 0, 1000, 1, 1, " %"},
                       {"direction", tr("Direction"), 0, -36000, 36000, 1, 1, "°"},
                       {"spread", tr("Spread"), 100, 0, 1000, 1, 1, " %"},
                       {"gravity", tr("Gravity"), 0, -1000, 1000, 1, 1, ""},
                       {"wind", tr("Wind"), 0, -1000, 1000, 1, 1, ""},
                       {"lifetime", tr("Lifetime"), 100, 1, 1000, 1, 1, " %"},
                       {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                       {"fadeIn", tr("Fade In"), 10, 0, 100, 0.5, 1, " %"},
                       {"fadeOut", tr("Fade Out"), 25, 0, 100, 0.5, 1, " %"},
                       {"colorRandom", tr("Color Random"), 0, 0, 100, 0.5, 1, " %"},
                       {"softness", tr("Softness"), 0, 0, 100, 0.5, 1, " %"},
                       {"shape", tr("Particle Shape"), 0, 0, 6, 1, 0, "",
                        {tr("Dot"), tr("Square"), tr("Star"), tr("Ring"), tr("Triangle"), tr("Streak"), tr("Sprite")}, false},
                       {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
                       {"rotationSpeed", tr("Rotation Speed"), 0, -3600, 3600, 1, 1, "°/s"},
                       {"rotationRandom", tr("Random Rotation"), 0, 0, 100, 0.5, 1, " %"},
                       {"spriteTint", tr("Tint Sprite"), 0, 0, 1, 1, 0, "", {}, false},
                       {"seed", tr("Random Seed"), 0, 0, 10000, 1, 0, "", {}, false},
                       {"composite", tr("Composite"), 0, 0, 2, 1, 0, "",
                        {tr("On Original"), tr("Over Black"), tr("Particles Only")}, false}},
                      {{"color", tr("Color"), "#ffffff", "color"}, {"sprite", tr("Sprite"), "", "file"}}});
            // Glow: the bright parts blurred and laid back over the picture.
            d.append({"glow", tr("Glow"), "Video Effects/Stylize", true, false,
                      {{"basedOn", tr("Glow Based On"), 0, 0, 1, 1, 0, "", {tr("Color Channels"), tr("Alpha Channel")}, false},
                       {"threshold", tr("Glow Threshold"), 60, 0, 100, 0.5, 1, " %"},
                       {"radius", tr("Glow Radius"), 10, 0, 1000, 0.5, 1, ""},
                       {"intensity", tr("Glow Intensity"), 1, 0, 10, 0.01, 2, ""},
                       {"colors", tr("Glow Colors"), 0, 0, 1, 1, 0, "", {tr("Original Colors"), tr("A & B Colors")}, false},
                       {"composite", tr("Composite Original"), 0, 0, 2, 1, 0, "", {tr("On Top"), tr("Behind"), tr("None")}, false},
                       {"operation", tr("Glow Operation"), 0, 0, 2, 1, 0, "", {tr("Add"), tr("Screen"), tr("Lighten")}, false}},
                      {{"colorA", tr("Color A"), "#ffffff", "color"}, {"colorB", tr("Color B"), "#ffaa33", "color"}}});
            d.append({"ramp", tr("Ramp"), "Video Effects/Generate", true, false,
                      {{"startX", tr("Start of Ramp X"), 960, -20000, 20000, 1, 1, ""},
                       {"startY", tr("Start of Ramp Y"), 0, -20000, 20000, 1, 1, ""},
                       {"endX", tr("End of Ramp X"), 960, -20000, 20000, 1, 1, ""},
                       {"endY", tr("End of Ramp Y"), 1080, -20000, 20000, 1, 1, ""},
                       {"shape", tr("Ramp Shape"), 0, 0, 1, 1, 0, "", {tr("Linear Ramp"), tr("Radial Ramp")}, false},
                       {"scatter", tr("Ramp Scatter"), 0, 0, 256, 0.5, 1, ""},
                       {"blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %"}},
                      {{"startColor", tr("Start Color"), "#000000", "color"}, {"endColor", tr("End Color"), "#ffffff", "color"}}});

            d.append({"vrBlur", tr("VR Blur"), "Video Effects/Immersive Video", true, false,
                      {layout, {"blurriness", tr("Blurriness"), 10, 0, 1000, 0.5, 1, ""}}, {}});
            d.append({"vrChroma", tr("VR Chromatic Aberrations"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"red", tr("Chromatic Aberration (Red)"), 10, -100, 100, 0.5, 1, ""},
                       {"green", tr("Chromatic Aberration (Green)"), 0, -100, 100, 0.5, 1, ""},
                       {"blue", tr("Chromatic Aberration (Blue)"), -10, -100, 100, 0.5, 1, ""},
                       {"centerX", tr("Center Point X"), 960, -20000, 20000, 1, 1, ""},
                       {"centerY", tr("Center Point Y"), 540, -20000, 20000, 1, 1, ""},
                       {"falloff", tr("Falloff Distance"), 50, 1, 100, 0.5, 1, ""},
                       {"reverse", tr("Reverse Falloff"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
            {
                QVector<ParamDef> gradient{layout, {"points", tr("Number of Points"), 4, 1, 5, 1, 0, "", {}, false}};
                const double xs[5] = {240, 720, 1200, 1680, 960}, ys[5] = {540, 270, 810, 540, 100};
                for (int i = 1; i <= 5; ++i) {
                    const QString n = QString::number(i);
                    gradient.append({"p" + n + "X", tr("Point %1 X").arg(i), xs[i - 1], -20000, 20000, 1, 1, ""});
                    gradient.append({"p" + n + "Y", tr("Point %1 Y").arg(i), ys[i - 1], -20000, 20000, 1, 1, ""});
                }
                gradient += QVector<ParamDef>{{"power", tr("Gradient Power"), 2, 0.1, 10, 0.05, 2, ""},
                                              {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                                              {"blendMode", tr("Blend Mode"), 0, 0, 13, 1, 0, "", generatorModes, false},
                                              {"grainAmount", tr("Grain Amount"), 0, 0, 100, 0.5, 1, ""},
                                              {"grainSize", tr("Grain Size"), 1, 1, 20, 0.5, 1, ""}};
                d.append({"vrGradients", tr("VR Color Gradients"), "Video Effects/Immersive Video", true, false, gradient,
                          {{"color1", tr("Color 1"), "#ff5a36", "color"}, {"color2", tr("Color 2"), "#ffd23f", "color"},
                           {"color3", tr("Color 3"), "#3bceac", "color"}, {"color4", tr("Color 4"), "#0ead69", "color"},
                           {"color5", tr("Color 5"), "#540d6e", "color"}}});
            }
            d.append({"vrDenoise", tr("VR De-Noise"), "Video Effects/Immersive Video", true, false,
                      {layout, {"amount", tr("Noise Level"), 25, 0, 100, 0.5, 1, ""}}, {}});
            d.append({"vrGlitch", tr("VR Digital Glitch"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"amplitude", tr("Master Amplitude"), 1, 0, 10, 0.05, 2, ""},
                       {"speed", tr("Master Speed"), 1, 0, 10, 0.05, 2, ""},
                       {"horizontal", tr("Horizontal Distortion"), 20, 0, 100, 0.5, 1, ""},
                       {"colorSplit", tr("Color Distortion"), 30, 0, 100, 0.5, 1, ""},
                       {"scanLines", tr("Scan Lines"), 0, 0, 100, 0.5, 1, ""},
                       {"noise", tr("Noise"), 10, 0, 100, 0.5, 1, ""},
                       {"rows", tr("Distortion Rows"), 24, 1, 200, 1, 0, ""},
                       {"seed", tr("Random Seed"), 0, 0, 10000, 1, 0, ""}}, {}});
            d.append({"vrFractalNoise", tr("VR Fractal Noise"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"fractalType", tr("Fractal Type"), 0, 0, 3, 1, 0, "",
                        {tr("Basic"), tr("Turbulent Smooth"), tr("Turbulent Basic"), tr("Turbulent Sharp")}, false},
                       {"invert", tr("Invert"), 0, 0, 1, 1, 0, "", {}, false},
                       {"contrast", tr("Contrast"), 100, 0, 1000, 0.5, 1, ""},
                       {"brightness", tr("Brightness"), 0, -200, 200, 0.5, 1, ""},
                       {"scale", tr("Scale"), 100, 10, 1000, 0.5, 1, ""},
                       {"complexity", tr("Complexity"), 6, 1, 10, 0.1, 1, ""},
                       {"evolution", tr("Evolution"), 0, -36000, 36000, 1, 1, "°"},
                       {"seed", tr("Random Seed"), 0, 0, 10000, 1, 0, ""},
                       {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                       {"blendMode", tr("Blend Mode"), 0, 0, 13, 1, 0, "", generatorModes, false}}, {}});
            d.append({"vrGlow", tr("VR Glow"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"threshold", tr("Luminance Threshold"), 60, 0, 100, 0.5, 1, " %"},
                       {"radius", tr("Glow Radius"), 50, 1, 1000, 0.5, 1, ""},
                       {"brightness", tr("Glow Brightness"), 100, 0, 400, 0.5, 1, " %"},
                       {"saturation", tr("Glow Saturation"), 100, 0, 100, 0.5, 1, " %"},
                       {"useTint", tr("Use Tint Color"), 0, 0, 1, 1, 0, "", {}, false}},
                      {{"tintColor", tr("Tint Color"), "#ffffff", "color"}}});
            d.append({"vrPlaneToSphere", tr("VR Plane to Sphere"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"pan", tr("Pan"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"tilt", tr("Tilt"), 0, -90, 90, 0.5, 1, "°"},
                       {"roll", tr("Roll"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"fov", tr("Field of View"), 60, 1, 170, 0.5, 1, "°"},
                       {"feather", tr("Feather"), 0, 0, 100, 0.5, 1, " %"}}, {}});
            d.append({"vrProjection", tr("VR Projection"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"hfov", tr("Captured Horizontal FOV"), 360, 1, 360, 1, 0, "°"},
                       {"vfov", tr("Captured Vertical FOV"), 180, 1, 180, 1, 0, "°"},
                       {"pan", tr("Pan"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"tilt", tr("Tilt"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"roll", tr("Roll"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"stretch", tr("Stretch to Fit Frame"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
            d.append({"vrRotateSphere", tr("VR Rotate Sphere"), "Video Effects/Immersive Video", true, false,
                      {layout,
                       {"tilt", tr("Tilt (X Axis)"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"pan", tr("Pan (Y Axis)"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"roll", tr("Roll (Z Axis)"), 0, -36000, 36000, 0.5, 1, "°"}}, {}});
            d.append({"vrSharpen", tr("VR Sharpen"), "Video Effects/Immersive Video", true, false,
                      {layout, {"amount", tr("Sharpen Amount"), 10, 0, 100, 0.5, 1, ""}}, {}});

            d.append({"alphaAdjust", tr("Alpha Adjust"), "Video Effects/Keying", true, false,
                      {{"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                       {"ignoreAlpha", tr("Ignore Alpha"), 0, 0, 1, 1, 0, "", {}, false},
                       {"invertAlpha", tr("Invert Alpha"), 0, 0, 1, 1, 0, "", {}, false},
                       {"maskOnly", tr("Mask Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
            d.append({"colorKey", tr("Color Key"), "Video Effects/Keying", true, false,
                      {{"tolerance", tr("Color Tolerance"), 0, 0, 255, 1, 0, ""},
                       {"edgeThin", tr("Edge Thin"), 0, -5, 5, 1, 0, ""},
                       {"edgeFeather", tr("Edge Feather"), 0, 0, 10, 0.1, 1, ""}},
                      {{"keyColor", tr("Key Color"), "#0000ff", "color"}}});
            d.append({"lumaKey", tr("Luma Key"), "Video Effects/Keying", true, false,
                      {{"threshold", tr("Threshold"), 0, 0, 100, 0.5, 1, " %"},
                       {"cutoff", tr("Cutoff"), 0, 0, 100, 0.5, 1, " %"}}, {}});

            d.append({"basic3D", tr("Basic 3D"), "Video Effects/Perspective", true, false,
                      {{"swivel", tr("Swivel"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"tilt", tr("Tilt"), 0, -36000, 36000, 0.5, 1, "°"},
                       {"distance", tr("Distance to Image"), 0, -90, 1000, 0.5, 1, ""},
                       {"specular", tr("Specular Highlight"), 0, 0, 1, 1, 0, "", {}, false},
                       {"wireframe", tr("Draw Preview Wireframe"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        }
        // Premiere 26's Color Mode: quick Luminance, Chroma and Detail
        // controls, each section with its own switch. The Color panel adds
        // one per Adjustment (Adjust 1, Adjust 2...) with the Balance
        // wheel, Shadows, Midtones and Highlights ranges and Color Shift;
        // its masks are the colorMask effects that follow it.
        {
            QVector<ParamDef> params{{"lumOn", tr("Luminance"), 1, 0, 1, 1, 0, ""},
                                     {"contrast", tr("Contrast"), 1, 0, 2, 0.01, 2, ""},
                                     {"pivot", tr("Pivot"), 0, -1, 1, 0.01, 2, ""},
                                     {"exposure", tr("Exposure"), 0, -4, 4, 0.01, 2, ""},
                                     {"black", tr("Black"), 0, -1, 1, 0.01, 2, ""},
                                     {"chromaOn", tr("Chroma"), 1, 0, 1, 1, 0, ""},
                                     {"temperature", tr("Temperature"), 0, -1, 1, 0.01, 2, ""},
                                     {"tint", tr("Tint"), 0, -1, 1, 0.01, 2, ""},
                                     {"saturation", tr("Saturation"), 1, 0, 2, 0.01, 2, ""},
                                     {"balanceX", tr("Balance X"), 0, -1, 1, 0.01, 2, ""},
                                     {"balanceY", tr("Balance Y"), 0, -1, 1, 0.01, 2, ""}};
            const QStringList ranges{tr("Shadows"), tr("Midtones"), tr("Highlights")};
            const char *suffixes[] = {"S", "M", "H"};
            for (int k = 0; k < 3; ++k) {
                const QString s = QString::fromLatin1(suffixes[k]), name = ranges[k];
                params += QVector<ParamDef>{{"contrast" + s, tr("%1 Contrast").arg(name), 1, 0, 2, 0.01, 2, ""},
                                            {"exposure" + s, tr("%1 Exposure").arg(name), 0, -2, 2, 0.01, 2, ""},
                                            {"temperature" + s, tr("%1 Temperature").arg(name), 0, -1, 1, 0.01, 2, ""},
                                            {"balanceX" + s, tr("%1 Balance X").arg(name), 0, -1, 1, 0.01, 2, ""},
                                            {"balanceY" + s, tr("%1 Balance Y").arg(name), 0, -1, 1, 0.01, 2, ""},
                                            {"saturation" + s, tr("%1 Saturation").arg(name), 1, 0, 2, 0.01, 2, ""}};
            }
            // Where the Shadows zone ends and the Highlights zone starts:
            // analyzed from the frame (half of each weight at its 25 % and
            // 75 % luma points), 0.5 each until then.
            params += QVector<ParamDef>{{"zoneShadow", tr("Shadow Zone"), 0.5, 0.05, 0.95, 0.01, 2, "", {}, false},
                                        {"zoneHighlight", tr("Highlight Zone"), 0.5, 0.05, 0.95, 0.01, 2, "", {}, false}};
            params += QVector<ParamDef>{{"detailOn", tr("Detail"), 1, 0, 1, 1, 0, ""},
                                        {"texture", tr("Texture"), 0, -1, 1, 0.01, 2, ""},
                                        {"sharpness", tr("Sharpness"), 0, -1, 1, 0.01, 2, ""},
                                        // Advanced Texture and Sharpness: the size of the
                                        // detail each one works on, and how much contrast
                                        // an edge needs before it is touched.
                                        {"textureRadius", tr("Texture Radius"), 4, 1, 20, 0.1, 1, " px"},
                                        {"textureThreshold", tr("Texture Threshold"), 0, 0, 1, 0.01, 2, ""},
                                        {"sharpRadius", tr("Sharpness Radius"), 1, 0.5, 5, 0.1, 1, " px"},
                                        {"sharpThreshold", tr("Sharpness Threshold"), 0, 0, 1, 0.01, 2, ""},
                                        {"shiftOn", tr("Color Shift"), 1, 0, 1, 1, 0, "", {}, false},
                                        {"shiftCount", tr("Shift Colors"), 5, 1, 8, 1, 0, "", {}, false}};
            // Color Shift's swatches: red, orange, blue, purple and pink,
            // then three more the + button or the eyedropper adds.
            const double centers[] = {0, 30, 225, 270, 330, 120, 60, 180};
            for (int i = 1; i <= 8; ++i) {
                const QString n = QString::number(i);
                params += QVector<ParamDef>{{"shiftHue" + n, tr("Color %1 Hue").arg(i), centers[i - 1], 0, 360, 1, 0, "°", {}, false},
                                            {"shiftWidth" + n, tr("Color %1 Range").arg(i), 40, 10, 120, 1, 0, "°"},
                                            {"hueShift" + n, tr("Color %1 Hue Shift").arg(i), 0, -90, 90, 0.5, 1, "°"},
                                            {"satShift" + n, tr("Color %1 Sat Shift").arg(i), 0, -1, 1, 0.01, 2, ""},
                                            {"lumShift" + n, tr("Color %1 Lum Shift").arg(i), 0, -1, 1, 0.01, 2, ""}};
            }
            d.append({"colorMode", tr("Color Mode"), "Video Effects/Color Correction", true, false, params, {}});
        }
        // Color Mode's Style operation: creative modules in the order the
        // "modules" string lists them (cc Color & Contrast, shift Color
        // Shift, kit Contrast Kit, detail Detail, film Film Color, flare
        // Flare, mid Midtones, vib Variable Vibrance, vig Vignette, look a
        // LUT). Each module has a mute switch; "pins" lists the controls
        // pinned to the top. Made by the Color panel's Style Browser, so it
        // is not in the Effects panel.
        {
            QVector<ParamDef> params{
                {"ccMute", tr("Color & Contrast Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"ccContrast", tr("Contrast"), 1, 0, 2, 0.01, 2, ""},
                {"ccPivot", tr("Pivot"), 0, -1, 1, 0.01, 2, ""},
                {"ccExposure", tr("Exposure"), 0, -4, 4, 0.01, 2, ""},
                {"ccTemperature", tr("Temperature"), 0, -1, 1, 0.01, 2, ""},
                {"ccTint", tr("Tint"), 0, -1, 1, 0.01, 2, ""},
                {"ccBalanceX", tr("Balance X"), 0, -1, 1, 0.01, 2, ""},
                {"ccBalanceY", tr("Balance Y"), 0, -1, 1, 0.01, 2, ""},
                {"ccSaturation", tr("Saturation"), 1, 0, 2, 0.01, 2, ""},
                {"shiftMute", tr("Color Shift Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"kitMute", tr("Contrast Kit Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"kitCompression", tr("Compression"), 0, 0, 1, 0.01, 2, ""},
                {"kitRange", tr("Range"), 0, -1, 1, 0.01, 2, ""},
                {"kitHighlights", tr("Highlights"), 0, -1, 1, 0.01, 2, ""},
                {"kitShadows", tr("Shadows"), 0, -1, 1, 0.01, 2, ""},
                {"detailMute", tr("Detail Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"dtTexture", tr("Texture"), 0, -1, 1, 0.01, 2, ""},
                {"dtSharpness", tr("Sharpness"), 0, -1, 1, 0.01, 2, ""},
                {"dtRadius", tr("Radius"), 1, 0.5, 5, 0.1, 1, " px"},
                {"dtThreshold", tr("Threshold"), 0, 0, 1, 0.01, 2, ""},
                {"filmMute", tr("Film Color Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"filmNegative", tr("Negative"), 0, 0, 1, 0.01, 2, ""},
                {"filmPrint", tr("Print"), 0, 0, 1, 0.01, 2, ""},
                {"filmStrength", tr("Strength"), 1, 0, 1, 0.01, 2, ""},
                {"flareMute", tr("Flare Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"flAmount", tr("Flare"), 0, 0, 1, 0.01, 2, ""},
                {"flMidProtect", tr("Midtone Protection"), 0.5, 0, 1, 0.01, 2, ""},
                {"flHiProtect", tr("Highlight Protection"), 0.5, 0, 1, 0.01, 2, ""},
                {"flHiBalance", tr("Highlight Balance"), 0, -1, 1, 0.01, 2, ""},
                {"flShadowProtect", tr("Shadow Protection"), 0.5, 0, 1, 0.01, 2, ""},
                {"flShadowBalance", tr("Shadow Balance"), 0, -1, 1, 0.01, 2, ""},
                {"midMute", tr("Midtones Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"midSlope", tr("Slope"), 1, 0.2, 2, 0.01, 2, ""},
                {"midComp", tr("Compensation"), 0, -1, 1, 0.01, 2, ""},
                {"midRange", tr("Range"), 0.5, 0.1, 1, 0.01, 2, ""},
                {"midPivot", tr("Pivot"), 0.45, 0.1, 0.9, 0.01, 2, ""},
                {"vibMute", tr("Variable Vibrance Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"vibAmount", tr("Variable Vibrance"), 50, 0, 100, 0.5, 1, " %"},
                {"vigMute", tr("Vignette Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"vigAmount", tr("Amount"), 0, -1, 1, 0.01, 2, ""},
                {"vigFeather", tr("Feather"), 0.5, 0, 1, 0.01, 2, ""},
                {"vigSize", tr("Size"), 0.5, 0, 1.5, 0.01, 2, ""},
                {"vigRoundness", tr("Roundness"), 0, -1, 1, 0.01, 2, ""},
                {"vigAspect", tr("Aspect"), 0, -1, 1, 0.01, 2, ""},
                {"vigX", tr("Center X"), 50, -50, 150, 0.2, 1, " %"},
                {"vigY", tr("Center Y"), 50, -50, 150, 0.2, 1, " %"},
                {"vigAngle", tr("Angle"), 0, -180, 180, 0.5, 1, "°"},
                {"vigColor", tr("Color"), 0, 0, 1, 0.01, 2, ""},
                {"vigSoftness", tr("Softness"), 0.5, 0, 1, 0.01, 2, ""},
                {"vigOpacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                {"lookMute", tr("Look Muted"), 0, 0, 1, 1, 0, "", {}, false},
                {"lookAmount", tr("Look Intensity"), 100, 0, 200, 0.5, 1, " %"}};
            const double centers[] = {0, 30, 225, 270, 330};
            for (int i = 1; i <= 5; ++i) {
                const QString n = QString::number(i);
                params += QVector<ParamDef>{{"shHue" + n, tr("Color %1 Hue").arg(i), centers[i - 1], 0, 360, 1, 0, "°", {}, false},
                                            {"shWidth" + n, tr("Color %1 Range").arg(i), 40, 10, 120, 1, 0, "°"},
                                            {"shHueShift" + n, tr("Color %1 Color Shift").arg(i), 0, -90, 90, 0.5, 1, "°"},
                                            {"shSat" + n, tr("Color %1 Sat Shift").arg(i), 0, -1, 1, 0.01, 2, ""},
                                            {"shLum" + n, tr("Color %1 Lum Shift").arg(i), 0, -1, 1, 0.01, 2, ""}};
            }
            d.append({"colorStyle", tr("Style"), "", true, false, params,
                      {{"modules", tr("Modules"), "cc", "hidden"}, {"pins", tr("Pinned Controls"), "", "hidden"},
                       {"preset", tr("Preset"), "", "hidden"}, {"lookPath", tr("Look"), "", "hidden"}}});
        }
        // A mask of a Color Mode Adjustment (the colorMode before it): a
        // shape (Ellipse, Rectangle, a polygon from the Object Mask Tool, a
        // Pen path) or a key on hue and saturation (HSL) or brightness
        // (Luminance). The Adjustment's masks combine in order by their
        // Blend Mode. Made by the Color panel's mask tools, so it is not
        // in the Effects panel.
        d.append({"colorMask", tr("Mask"), "", true, false,
                  {{"maskKind", tr("Kind"), 0, 0, 2, 1, 0, "", {tr("Shape"), tr("HSL"), tr("Luminance")}, false},
                   {"maskShape", tr("Mask"), 1, 0, 4, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle"), tr("4-Point Polygon"), tr("Free Draw Bezier")}, false},
                   {"maskX", tr("Center X"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskY", tr("Center Y"), 50, -100, 200, 0.2, 1, " %"},
                   {"maskWidth", tr("Width"), 40, 0, 300, 0.2, 1, " %"},
                   {"maskHeight", tr("Height"), 50, 0, 300, 0.2, 1, " %"},
                   {"maskRotation", tr("Rotation"), 0, -36000, 36000, 0.5, 1, "°"},
                   {"hueCenter", tr("Hue"), 0, 0, 360, 1, 0, "°"},
                   {"hueRange", tr("Hue Range"), 40, 1, 360, 1, 0, "°"},
                   {"satMin", tr("Saturation Min"), 10, 0, 100, 0.5, 1, " %"},
                   {"satMax", tr("Saturation Max"), 100, 0, 100, 0.5, 1, " %"},
                   {"lumMin", tr("Luminance Min"), 0, 0, 100, 0.5, 1, " %"},
                   {"lumMax", tr("Luminance Max"), 100, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Softness"), 10, 0, 100, 0.5, 1, " %"},
                   {"maskFeather", tr("Feather"), 10, 0, 1000, 0.5, 1, ""},
                   {"maskOpacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   {"maskExpansion", tr("Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                   {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false},
                   {"blend", tr("Blend Mode"), 0, 0, 3, 1, 0, "", {tr("Add"), tr("Subtract"), tr("Intersect"), tr("Difference")}, false}},
                  {{"maskPoints", tr("Mask Points"), "", "hidden"}}});
        d.append({"crop", tr("Crop"), "Video Effects/Transform", true, false,
                  {{"left", tr("Left"), 0, 0, 100, 0.2, 1, " %"},
                   {"top", tr("Top"), 0, 0, 100, 0.2, 1, " %"},
                   {"right", tr("Right"), 0, 0, 100, 0.2, 1, " %"},
                   {"bottom", tr("Bottom"), 0, 0, 100, 0.2, 1, " %"}},
                  {}});
        // Stylize, Time, Transition, Video and the older effects (fx_stylize.cpp).
        stylize::appendCatalog(d);
        screenfx::appendCatalog(d);
        d.append({"blur", tr("Gaussian Blur"), "Video Effects/Blur & Sharpen", true, false,
                  {{"blurriness", tr("Blurriness"), 20, 0, 500, 0.5, 1, ""},
                   {"dimensions", tr("Blur Dimensions"), 0, 0, 3, 1, 0, "",
                    {tr("Horizontal and Vertical"), tr("Horizontal"), tr("Vertical"), tr("Custom Angle")}, false},
                   {"angle", tr("Blur Angle"), 0, -360, 360, 1, 0, "°"}}, {}});
        d.append({"brightness", tr("Brightness & Contrast"), "Video Effects/Color Correction", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""}}, {}});
        d.append({"gamma", tr("Gamma Correction"), "Video Effects/Image Control", true, false,
                  {{"gamma", tr("Gamma"), 10, 1, 28, 0.1, 1, ""}}, {}});
        d.append({"sharpen", tr("Sharpen"), "Video Effects/Blur & Sharpen", true, false,
                  {{"amount", tr("Sharpen Amount"), 30, 0, 400, 1, 0, ""}}, {}});
        d.append({"mosaic", tr("Mosaic"), "Video Effects/Stylize", true, false,
                  {{"horizontal", tr("Horizontal Blocks"), 10, 1, 4000, 1, 0, ""},
                   {"vertical", tr("Vertical Blocks"), 10, 1, 4000, 1, 0, ""}}, {}});
        d.append({"flipH", tr("Horizontal Flip"), "Video Effects/Transform", true, false, {}, {}});
        d.append({"flipV", tr("Vertical Flip"), "Video Effects/Transform", true, false, {}, {}});
        // Premiere's Roll and Crawl for graphics (Graphics Studio,
        // Responsive Design: Time): the whole graphic travels through the
        // frame over the clip's length.
        d.append({"roll", tr("Roll/Crawl"), "Video Effects/Generate", true, false,
                  {{"mode", tr("Direction"), 0, 0, 2, 1, 0, "", {tr("Roll"), tr("Crawl Left"), tr("Crawl Right")}, false},
                   {"startOff", tr("Start Off Screen"), 1, 0, 1, 1, 0, "", {}, false},
                   {"endOff", tr("End Off Screen"), 1, 0, 1, 1, 0, "", {}, false},
                   {"preroll", tr("Preroll"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"postroll", tr("Postroll"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"easeIn", tr("Ease In"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   {"easeOut", tr("Ease Out"), 0, 0, 600, 1, 0, tr(" frames"), {}, false},
                   // Soften: the roll fades in and out over this much of the
                   // frame at the edges it enters and leaves by.
                   {"soften", tr("Soften"), 0, 0, 50, 0.5, 1, " %", {}, false}}, {}});
        d.append({"levels", tr("Levels"), "Video Effects/Adjust", true, false,
                  {{"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"gamma", tr("Gamma"), 100, 10, 1000, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"colorBalance", tr("Color Balance"), "Video Effects/Color Correction", true, false,
                  {{"shadowRed", tr("Shadow Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"shadowGreen", tr("Shadow Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"shadowBlue", tr("Shadow Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midRed", tr("Midtone Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midGreen", tr("Midtone Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"midBlue", tr("Midtone Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highRed", tr("Highlight Red Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highGreen", tr("Highlight Green Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"highBlue", tr("Highlight Blue Balance"), 0, -100, 100, 0.5, 1, ""},
                   {"preserve", tr("Preserve Luminosity"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"changeColor", tr("Change to Color"), "Video Effects/Obsolete", true, false,
                  {{"tolerance", tr("Hue Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Softness"), 10, 0, 100, 0.5, 1, " %"}},
                  {{"from", tr("From"), "#d03030", "color"}, {"to", tr("To"), "#3060d0", "color"}}});
        d.append({"posterize", tr("Posterize"), "Video Effects/Stylize", true, false,
                  {{"levels", tr("Level"), 7, 2, 64, 1, 0, ""}}, {}});
        // Color effects that work on each pixel alone. They are folded into
        // the clip's color table (colorlut.cpp), so both renderers apply them
        // the same way and a stack of them costs one lookup.
        d.append({"procAmp", tr("ProcAmp"), "Video Effects/Adjust", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 100, 0, 200, 0.5, 1, ""},
                   {"hue", tr("Hue"), 0, -180, 180, 0.5, 1, "°"},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""}}, {}});
        d.append({"extract", tr("Extract"), "Video Effects/Adjust", true, false,
                  {{"black", tr("Black Input Level"), 0, 0, 255, 1, 0, ""},
                   {"white", tr("White Input Level"), 255, 0, 255, 1, 0, ""},
                   {"softness", tr("Softness"), 0, 0, 100, 0.5, 1, ""},
                   {"invert", tr("Invert"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"ascCdl", tr("ASC CDL"), "Video Effects/Color Correction", true, false,
                  {{"redSlope", tr("Red Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"redOffset", tr("Red Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"redPower", tr("Red Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"greenSlope", tr("Green Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"greenOffset", tr("Green Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"greenPower", tr("Green Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"blueSlope", tr("Blue Slope"), 1, 0, 10, 0.01, 3, ""},
                   {"blueOffset", tr("Blue Offset"), 0, -1, 1, 0.005, 3, ""},
                   {"bluePower", tr("Blue Power"), 1, 0.01, 10, 0.01, 3, ""},
                   {"saturation", tr("Saturation"), 1, 0, 10, 0.01, 3, ""}}, {}});
        d.append({"videoLimiter", tr("Video Limiter"), "Video Effects/Color Correction", true, false,
                  {{"axis", tr("Reduction Axis"), 3, 0, 3, 1, 0, "",
                    {tr("Luma"), tr("Chroma"), tr("Luma and Chroma"), tr("Smart Limit")}, false},
                   {"min", tr("Signal Min"), 0, -10, 50, 0.5, 1, " %"},
                   {"max", tr("Signal Max"), 100, 50, 110, 0.5, 1, " %"},
                   {"chroma", tr("Chroma Max"), 100, 0, 150, 0.5, 1, " %"},
                   {"method", tr("Reduction Method"), 3, 0, 3, 1, 0, "",
                    {tr("Compress Highlights"), tr("Compress Shadows"), tr("Compress Highlights and Shadows"), tr("Compress All")}, false}},
                  {}});
        d.append({"broadcastColors", tr("Broadcast Colors"), "Video Effects/Color Correction", true, false,
                  {{"locale", tr("Broadcast Locale"), 0, 0, 1, 1, 0, "", {tr("NTSC"), tr("PAL")}, false},
                   {"method", tr("How to Make Color Safe"), 0, 0, 1, 1, 0, "", {tr("Reduce Luminance"), tr("Reduce Saturation")}, false},
                   {"max", tr("Maximum Signal Amplitude (IRE)"), 110, 90, 120, 0.5, 1, ""}}, {}});
        d.append({"colorPass", tr("Color Pass"), "Video Effects/Image Control", true, false,
                  {{"similarity", tr("Similarity"), 20, 0, 100, 0.5, 1, ""},
                   {"reverse", tr("Reverse"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Color"), "#d03030", "color"}}});
        d.append({"colorReplace", tr("Color Replace"), "Video Effects/Image Control", true, false,
                  {{"similarity", tr("Similarity"), 20, 0, 100, 0.5, 1, ""},
                   {"solid", tr("Solid Colors"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"target", tr("Target Color"), "#d03030", "color"}, {"replace", tr("Replace Color"), "#3060d0", "color"}}});
        d.append({"sdrConform", tr("SDR Conform"), "Video Effects/Video", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"softKnee", tr("Soft Knee"), 50, 0, 100, 0.5, 1, ""}}, {}});
        d.append({"cineon", tr("Cineon Converter"), "Video Effects/Utility", true, false,
                  {{"conversion", tr("Conversion Type"), 0, 0, 2, 1, 0, "", {tr("Log to Linear"), tr("Linear to Log"), tr("Log to Log")}, false},
                   {"black", tr("10 Bit Black Point"), 95, 0, 1023, 1, 0, ""},
                   {"internalBlack", tr("Internal Black Point"), 0, 0, 100, 0.5, 1, " %"},
                   {"white", tr("10 Bit White Point"), 685, 0, 1023, 1, 0, ""},
                   {"internalWhite", tr("Internal White Point"), 100, 0, 100, 0.5, 1, " %"},
                   {"gamma", tr("Gamma"), 1.7, 0.1, 5, 0.01, 2, ""},
                   {"rolloff", tr("Highlight Rolloff"), 0, 0, 100, 0.5, 1, ""}}, {}});
        // Premiere 25.x keeps the older color tools in Obsolete.
        d.append({"changeColorHls", tr("Change Color"), "Video Effects/Obsolete", true, false,
                  {{"hue", tr("Hue Transform"), 0, -180, 180, 0.5, 1, "°"},
                   {"lightness", tr("Lightness Transform"), 0, -100, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation Transform"), 0, -100, 100, 0.5, 1, ""},
                   {"tolerance", tr("Matching Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Matching Softness"), 0, 0, 100, 0.5, 1, " %"},
                   {"match", tr("Match Colors"), 1, 0, 2, 1, 0, "", {tr("Using RGB"), tr("Using Hue"), tr("Using Chroma")}, false},
                   {"invert", tr("Invert Color Correction Mask"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Color To Change"), "#d03030", "color"}}});
        // Color Mixer (Premiere 27's name for Channel Mixer; the type stays,
        // so older projects open with it): the rows mix in RGB, HSV or YUV.
        d.append({"channelMixer", tr("Color Mixer"), "Video Effects/Color Correction", true, false,
                  {{"rr", tr("Red-Red"), 100, -200, 200, 0.5, 0, ""},
                   {"rg", tr("Red-Green"), 0, -200, 200, 0.5, 0, ""},
                   {"rb", tr("Red-Blue"), 0, -200, 200, 0.5, 0, ""},
                   {"rc", tr("Red-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"gr", tr("Green-Red"), 0, -200, 200, 0.5, 0, ""},
                   {"gg", tr("Green-Green"), 100, -200, 200, 0.5, 0, ""},
                   {"gb", tr("Green-Blue"), 0, -200, 200, 0.5, 0, ""},
                   {"gc", tr("Green-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"br", tr("Blue-Red"), 0, -200, 200, 0.5, 0, ""},
                   {"bg", tr("Blue-Green"), 0, -200, 200, 0.5, 0, ""},
                   {"bb", tr("Blue-Blue"), 100, -200, 200, 0.5, 0, ""},
                   {"bc", tr("Blue-Const"), 0, -200, 200, 0.5, 0, ""},
                   {"mono", tr("Monochrome"), 0, 0, 1, 1, 0, "", {}, false},
                   {"space", tr("Color Space"), 0, 0, 2, 1, 0, "", {tr("RGB"), tr("HSV"), tr("YUV")}, false}}, {}});
        d.append({"hueSaturation", tr("Hue/Saturation"), "Video Effects/Color Correction", true, false,
                  {{"hue", tr("Hue"), 0, -180, 180, 0.5, 1, "°"},
                   {"saturation", tr("Saturation"), 0, -100, 100, 0.5, 1, ""},
                   {"lightness", tr("Lightness"), 0, -100, 100, 0.5, 1, ""},
                   {"colorize", tr("Colorize"), 0, 0, 1, 1, 0, "", {}, false},
                   {"colorizeHue", tr("Colorize Hue"), 30, 0, 360, 0.5, 1, "°"},
                   {"colorizeSaturation", tr("Colorize Saturation"), 40, 0, 100, 0.5, 1, ""}}, {}});
        d.append({"fastColor", tr("Fast Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"hueAngle", tr("Hue Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"balanceAngle", tr("Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"balanceMagnitude", tr("Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"balanceGain", tr("Balance Gain"), 50, 0, 100, 0.5, 1, ""},
                   {"saturation", tr("Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inGray", tr("Input Gray Level"), 1, 0.1, 10, 0.01, 2, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"leaveColor", tr("Leave Color"), "Video Effects/Obsolete", true, false,
                  {{"amount", tr("Amount to Decolor"), 100, 0, 100, 0.5, 1, " %"},
                   {"tolerance", tr("Tolerance"), 15, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Edge Softness"), 0, 0, 100, 0.5, 1, " %"},
                   {"match", tr("Match Colors"), 0, 0, 1, 1, 0, "", {tr("Using RGB"), tr("Using Hue")}, false}},
                  {{"color", tr("Color To Leave"), "#d03030", "color"}}});
        d.append({"lumaCorrector", tr("Luma Corrector"), "Video Effects/Obsolete", true, false,
                  {{"brightness", tr("Brightness"), 0, -100, 100, 0.5, 1, ""},
                   {"contrast", tr("Contrast"), 0, -100, 100, 0.5, 1, ""},
                   {"contrastLevel", tr("Contrast Level"), 50, 0, 100, 0.5, 1, ""},
                   {"gamma", tr("Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"pedestal", tr("Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"gain", tr("Gain"), 100, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"lumaCurve", tr("Luma Curve"), "Video Effects/Obsolete", true, false, {},
                  {{"curveLuma", tr("Luma Curve"), "0,0;1,1", "curve"}}});
        d.append({"rgbCurves", tr("RGB Curves"), "Video Effects/Obsolete", true, false, {},
                  {{"curveMaster", tr("Master"), "0,0;1,1", "curve"},
                   {"curveRed", tr("Red"), "0,0;1,1", "curve"},
                   {"curveGreen", tr("Green"), "0,0;1,1", "curve"},
                   {"curveBlue", tr("Blue"), "0,0;1,1", "curve"}}});
        d.append({"rgbCorrector", tr("RGB Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"range", tr("Tonal Range"), 0, 0, 3, 1, 0, "", {tr("Master"), tr("Highlights"), tr("Midtones"), tr("Shadows")}, false},
                   {"gamma", tr("Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"pedestal", tr("Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"gain", tr("Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"redGamma", tr("Red Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"redPedestal", tr("Red Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"redGain", tr("Red Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"greenGamma", tr("Green Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"greenPedestal", tr("Green Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"greenGain", tr("Green Gain"), 100, 0, 500, 0.5, 1, ""},
                   {"blueGamma", tr("Blue Gamma"), 1, 0.1, 10, 0.01, 2, ""},
                   {"bluePedestal", tr("Blue Pedestal"), 0, -100, 100, 0.5, 1, ""},
                   {"blueGain", tr("Blue Gain"), 100, 0, 500, 0.5, 1, ""}}, {}});
        d.append({"threeWay", tr("Three-Way Color Corrector"), "Video Effects/Obsolete", true, false,
                  {{"shadowAngle", tr("Shadow Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"shadowMagnitude", tr("Shadow Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"midAngle", tr("Midtone Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"midMagnitude", tr("Midtone Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"highAngle", tr("Highlight Balance Angle"), 0, -180, 180, 0.5, 1, "°"},
                   {"highMagnitude", tr("Highlight Balance Magnitude"), 0, 0, 100, 0.5, 1, ""},
                   {"saturation", tr("Master Saturation"), 100, 0, 200, 0.5, 1, ""},
                   {"inBlack", tr("Input Black Level"), 0, 0, 255, 1, 0, ""},
                   {"inGray", tr("Input Gray Level"), 1, 0.1, 10, 0.01, 2, ""},
                   {"inWhite", tr("Input White Level"), 255, 0, 255, 1, 0, ""},
                   {"outBlack", tr("Output Black Level"), 0, 0, 255, 1, 0, ""},
                   {"outWhite", tr("Output White Level"), 255, 0, 255, 1, 0, ""}}, {}});
        d.append({"threshold", tr("Threshold"), "Video Effects/Obsolete", true, false,
                  {{"level", tr("Level"), 128, 0, 255, 1, 0, ""}}, {}});
        d.append({"solarize", tr("Solarize"), "Video Effects/Obsolete", true, false,
                  {{"threshold", tr("Threshold"), 50, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"mirror", tr("Mirror"), "Video Effects/Distort", true, false,
                  {{"x", tr("Reflection Center X"), 0, -8000, 8000, 1, 1, ""},
                   {"y", tr("Reflection Center Y"), 0, -8000, 8000, 1, 1, ""},
                   {"angle", tr("Reflection Angle"), 0, -360, 360, 0.5, 1, "°"}}, {}});
        d.append({"lensDistortion", tr("Lens Distortion"), "Video Effects/Distort", true, false,
                  {{"curvature", tr("Curvature"), -30, -100, 100, 0.5, 1, ""}}, {}});
        d.append({"noise", tr("Noise"), "Video Effects/Noise & Grain", true, false,
                  {{"amount", tr("Amount of Noise"), 10, 0, 100, 0.5, 1, " %"},
                   {"color", tr("Use Color Noise"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"directionalBlur", tr("Directional Blur"), "Video Effects/Blur & Sharpen", true, false,
                  {{"direction", tr("Direction"), 0, -360, 360, 0.5, 1, "°"},
                   {"length", tr("Blur Length"), 10, 0, 500, 0.5, 1, ""}}, {}});
        // Pixel Motion Blur: footage blurred along each pixel's own motion,
        // found by block matching, over the time a shutter would stay open
        // (pixelblur.cpp). It renders once in the background like Warp
        // Stabilizer and plays the render; its settings are not
        // keyframable because each value is a whole new render.
        d.append({"pixelMotionBlur", tr("Pixel Motion Blur"), "Video Effects/Blur & Sharpen", true, false,
                  {{"useSequence", tr("Use Sequence Shutter Angle"), 1, 0, 1, 1, 0, "", {}, false},
                   {"shutterAngle", tr("Shutter Angle"), 180, 0, 720, 1, 0, "°", {}, false},
                   {"samples", tr("Shutter Samples"), 1, 0, 1, 1, 0, "", {tr("Draft"), tr("Full")}, false},
                   {"detail", tr("Vector Detail"), 1, 0, 2, 1, 0, "", {tr("Low"), tr("Medium"), tr("High")}, false}}, {}});
        d.append({"vignette", tr("Vignette"), "Video Effects/Stylize", true, false,
                  {{"amount", tr("Amount"), -40, -100, 100, 0.5, 1, ""},
                   {"midpoint", tr("Midpoint"), 50, 0, 100, 0.5, 1, ""},
                   {"feather", tr("Feather"), 50, 0, 100, 0.5, 1, ""}}, {}});
        d.append({"ultraKey", tr("Ultra Key"), "Video Effects/Keying", true, false,
                  {{"tolerance", tr("Tolerance"), 30, 0, 100, 0.5, 1, " %"},
                   {"softness", tr("Softness"), 12, 0, 100, 0.5, 1, " %"},
                   {"spill", tr("Spill Suppression"), 50, 0, 100, 0.5, 1, " %"}},
                  {{"color", tr("Key Color"), "#00b140", "color"}}});
        // Anchor Point: what Rotation turns about, from the layer's center
        // (sequence pixels), as Motion's.
        d.append({"transform", tr("Transform"), "Video Effects/Distort", true, false,
                  {{"anchorX", tr("Anchor Point X"), 0, -20000, 20000, 1, 1, ""},
                   {"anchorY", tr("Anchor Point Y"), 0, -20000, 20000, 1, 1, ""},
                   {"x", tr("Position X"), 0, -20000, 20000, 1, 1, ""},
                   {"y", tr("Position Y"), 0, -20000, 20000, 1, 1, ""},
                   {"scale", tr("Scale"), 100, 0, 2000, 1, 1, " %"},
                   {"rotation", tr("Rotation"), 0, -36000, 36000, 1, 1, "°"},
                   {"opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"},
                   // Shutter-angle motion blur on the move this effect
                   // makes (motionblur.cpp); off unless I turn it on, so
                   // older projects render as they did.
                   {"compShutter", tr("Use Composition's Shutter Angle"), 0, 0, 1, 1, 0, "", {}, false},
                   {"shutterAngle", tr("Shutter Angle"), 0, 0, 360, 1, 1, "°"}}, {}});
        d.append({"unsharpMask", tr("Unsharp Mask"), "Video Effects/Blur & Sharpen", true, false,
                  {{"amount", tr("Amount"), 50, 0, 500, 1, 0, " %"},
                   {"radius", tr("Radius"), 1, 0.1, 250, 0.1, 1, ""},
                   {"threshold", tr("Threshold"), 0, 0, 255, 1, 0, ""}}, {}});
        d.append({"dropShadow", tr("Drop Shadow"), "Video Effects/Perspective", true, false,
                  {{"opacity", tr("Opacity"), 50, 0, 100, 0.5, 1, " %"},
                   {"direction", tr("Direction"), 135, -36000, 36000, 1, 1, "°"},
                   {"distance", tr("Distance"), 5, 0, 4000, 0.5, 1, ""},
                   {"softness", tr("Softness"), 0, 0, 1000, 0.5, 1, ""},
                   {"shadowOnly", tr("Shadow Only"), 0, 0, 1, 1, 0, "", {}, false}},
                  {{"color", tr("Shadow Color"), "#000000", "color"}}});
        // Track Matte Key: another video track's picture decides where this
        // clip shows. Matte counts video tracks from the bottom, 0 is none.
        d.append({"trackMatte", tr("Track Matte Key"), "Video Effects/Keying", true, false,
                  {{"matte", tr("Matte"), 0, 0, 12, 1, 0, "",
                    {tr("None"), tr("Video 1"), tr("Video 2"), tr("Video 3"), tr("Video 4"), tr("Video 5"), tr("Video 6"),
                     tr("Video 7"), tr("Video 8"), tr("Video 9"), tr("Video 10"), tr("Video 11"), tr("Video 12")}, false},
                   {"composite", tr("Composite Using"), 0, 0, 1, 1, 0, "", {tr("Matte Alpha"), tr("Matte Luma")}, false},
                   {"reverse", tr("Reverse"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        // Warp Stabilizer runs ffmpeg's vid.stab in the background (analysis,
        // then the stabilized render) and plays the result once it is ready.
        // I offer three of Premiere's four framings: vid.stab has no way to
        // crop without scaling back up, so "Stabilize, Crop" has no honest
        // equivalent here.
        d.append({"warpStabilizer", tr("Warp Stabilizer"), "Video Effects/Distort", true, false,
                  {{"result", tr("Result"), 0, 0, 1, 1, 0, "", {tr("Smooth Motion"), tr("No Motion")}, false},
                   {"smoothness", tr("Smoothness"), 50, 0, 1000, 1, 0, " %", {}, false},
                   {"framing", tr("Framing"), 1, 0, 2, 1, 0, "",
                    {tr("Stabilize Only"), tr("Stabilize, Crop, Auto-scale"), tr("Stabilize, Synthesize Edges")}, false},
                   {"scale", tr("Additional Scale"), 100, 50, 200, 1, 0, " %", {}, false}}, {}});
        // Volume and Channel Volume keep Premiere's Bypass, a switch I can
        // keyframe like any audio effect's (held between keys).
        d.append({"volume", tr("Volume"), "", false, true,
                  {{"bypass", tr("Bypass"), 0, 0, 1, 1, 0, "", {}, true},
                   {"level", tr("Level"), 0, -96, 15, 0.1, 1, " dB"},
                   // The Clip Mixer's Mute: silence, keyframable (held between keys).
                   {"mute", tr("Mute"), 0, 0, 1, 1, 0, "", {}, true}}, {}});
        // The fixed Channel Volume: each side's level, between Volume and Panner.
        d.append({"channelGain", tr("Channel Volume"), "", false, true,
                  {{"bypass", tr("Bypass"), 0, 0, 1, 1, 0, "", {}, true},
                   {"left", tr("Left"), 0, -96, 15, 0.1, 1, " dB"},
                   {"right", tr("Right"), 0, -96, 15, 0.1, 1, " dB"}}, {}});
        d.append({"panner", tr("Panner"), "", false, true,
                  {{"pan", tr("Balance"), 0, -100, 100, 0.5, 1, ""}}, {}});
        // Rack effects (audiorack.h): each runs as its own node with its own state.
        d.append({"audioChannelMixer", tr("Channel Mixer"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"ll", tr("Left-Left"), 100, -100, 100, 1, 0, " %"},
                   {"lr", tr("Left-Right"), 0, -100, 100, 1, 0, " %"},
                   {"rl", tr("Right-Left"), 0, -100, 100, 1, 0, " %"},
                   {"rr", tr("Right-Right"), 100, -100, 100, 1, 0, " %"}}, {}});
        d.append({"channelVolume", tr("Channel Volume"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"bypass", tr("Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"left", tr("Left"), 0, -96, 6, 0.1, 1, " dB"},
                   {"right", tr("Right"), 0, -96, 6, 0.1, 1, " dB"}}, {}});
        d.append({"dynamics", tr("Dynamics"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"gateOn", tr("AutoGate"), 0, 0, 1, 1, 0, "", {}, false},
                   {"gateThreshold", tr("Gate Threshold"), -40, -60, 0, 0.1, 1, " dB"},
                   {"gateAttack", tr("Gate Attack"), 2, 0.1, 10, 0.1, 1, " ms"},
                   {"gateRelease", tr("Gate Release"), 100, 50, 500, 1, 0, " ms"},
                   {"gateHold", tr("Gate Hold"), 50, 1, 1000, 1, 0, " ms"},
                   {"gateRange", tr("Gate Range"), -96, -96, 0, 0.5, 1, " dB"},
                   {"compOn", tr("Compressor"), 1, 0, 1, 1, 0, "", {}, false},
                   {"compThreshold", tr("Comp Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"compRatio", tr("Comp Ratio"), 2, 1, 8, 0.1, 1, ":1"},
                   {"compAttack", tr("Comp Attack"), 10, 0.1, 100, 0.1, 1, " ms"},
                   {"compRelease", tr("Comp Release"), 100, 10, 500, 1, 0, " ms"},
                   {"compAuto", tr("Comp Auto Makeup"), 0, 0, 1, 1, 0, "", {}, false},
                   {"compMakeup", tr("Comp Makeup"), 0, 0, 6, 0.1, 1, " dB"},
                   {"expOn", tr("Expander"), 0, 0, 1, 1, 0, "", {}, false},
                   {"expThreshold", tr("Exp Threshold"), -40, -60, 0, 0.1, 1, " dB"},
                   {"expRatio", tr("Exp Ratio"), 2, 1, 5, 0.1, 1, ":1"},
                   {"expKnee", tr("Exp Knee"), 0, 0, 24, 0.5, 1, " dB"},
                   {"expRange", tr("Exp Range"), 96, 0, 96, 0.5, 1, " dB"},
                   {"limOn", tr("Limiter"), 0, 0, 1, 1, 0, "", {}, false},
                   {"limThreshold", tr("Limiter Threshold"), 0, -12, 0, 0.1, 1, " dB"},
                   {"limRelease", tr("Limiter Release"), 50, 0.1, 500, 0.5, 1, " ms"},
                   {"limLookahead", tr("Limiter Lookahead"), 0, 0, 10, 0.1, 1, " ms", {}, false},
                   {"softClip", tr("SoftClip"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"singleBand", tr("Single-band Compressor"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"ratio", tr("Ratio"), 4, 1, 30, 0.1, 1, ":1"},
                   {"attack", tr("Attack"), 10, 0, 500, 0.5, 1, " ms"},
                   {"release", tr("Release"), 100, 0, 5000, 1, 0, " ms"},
                   {"output", tr("Output Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"detector", tr("Detector"), 0, 0, 1, 1, 0, "", {tr("Peak"), tr("RMS")}, false},
                   {"knee", tr("Knee"), 0, 0, 24, 0.1, 1, " dB"}}, {}});
        d.append({"tubeCompressor", tr("Tube-modeled Compressor"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"input", tr("Input Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"threshold", tr("Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"ratio", tr("Ratio"), 4, 1, 30, 0.1, 1, ":1"},
                   {"attack", tr("Attack"), 10, 0, 500, 0.5, 1, " ms"},
                   {"release", tr("Release"), 100, 0, 5000, 1, 0, " ms"},
                   {"output", tr("Output Gain"), 0, -30, 30, 0.1, 1, " dB"}}, {}});
        d.append({"analogDelay", tr("Analog Delay"), "Audio Effects/Delay and Echo", false, false,
                  {{"mode", tr("Mode"), 0, 0, 2, 1, 0, "", {tr("Tape"), tr("Tape/Tube"), tr("Analog")}, false},
                   {"dry", tr("Dry Out"), 100, 0, 200, 1, 0, " %"},
                   {"wet", tr("Wet Out"), 50, 0, 200, 1, 0, " %"},
                   {"delay", tr("Delay"), 300, 0, 8000, 1, 0, " ms"},
                   {"feedback", tr("Feedback"), 40, 0, 200, 1, 0, " %"},
                   {"trash", tr("Trash"), 0, 0, 200, 1, 0, " %"},
                   {"spread", tr("Spread"), 0, 0, 200, 1, 0, " %"}}, {}});
        d.append({"multitapDelay", tr("Multitap Delay"), "Audio Effects/Delay and Echo", false, false,
                  {{"delay1", tr("Delay 1"), 0.5, 0, 2, 0.01, 2, " s"},
                   {"feedback1", tr("Feedback 1"), 0, 0, 100, 0.5, 1, " %"},
                   {"level1", tr("Level 1"), -6, -96, 6, 0.1, 1, " dB"},
                   {"pan1", tr("Pan 1"), 0, -100, 100, 0.5, 0, ""},
                   {"delay2", tr("Delay 2"), 1.0, 0, 2, 0.01, 2, " s"},
                   {"feedback2", tr("Feedback 2"), 0, 0, 100, 0.5, 1, " %"},
                   {"level2", tr("Level 2"), -9, -96, 6, 0.1, 1, " dB"},
                   {"pan2", tr("Pan 2"), 0, -100, 100, 0.5, 0, ""},
                   {"delay3", tr("Delay 3"), 1.5, 0, 2, 0.01, 2, " s"},
                   {"feedback3", tr("Feedback 3"), 0, 0, 100, 0.5, 1, " %"},
                   {"level3", tr("Level 3"), -12, -96, 6, 0.1, 1, " dB"},
                   {"pan3", tr("Pan 3"), 0, -100, 100, 0.5, 0, ""},
                   {"delay4", tr("Delay 4"), 2.0, 0, 2, 0.01, 2, " s"},
                   {"feedback4", tr("Feedback 4"), 0, 0, 100, 0.5, 1, " %"},
                   {"level4", tr("Level 4"), -15, -96, 6, 0.1, 1, " dB"},
                   {"pan4", tr("Pan 4"), 0, -100, 100, 0.5, 0, ""},
                   {"lowCut", tr("Low Cut"), 10, 10, 2000, 1, 0, " Hz"},
                   {"highCut", tr("High Cut"), 20000, 500, 20000, 10, 0, " Hz"},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"bandpass", tr("Bandpass"), "Audio Effects/Filter and EQ", false, false,
                  {{"center", tr("Center"), 1000, 20, 20000, 1, 0, " Hz"},
                   {"q", tr("Q"), 1, 0.1, 100, 0.05, 2, ""}}, {}});
        d.append({"bass", tr("Bass"), "Audio Effects/Filter and EQ", false, false,
                  {{"boost", tr("Boost"), 0, -24, 24, 0.1, 1, " dB"},
                   {"frequency", tr("Frequency"), 160, 40, 500, 1, 0, " Hz"},
                   {"warmth", tr("Harmonic Warmth"), 0, 0, 100, 1, 0, " %"}}, {}});
        d.append({"treble", tr("Treble"), "Audio Effects/Filter and EQ", false, false,
                  {{"boost", tr("Boost"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"simpleNotch", tr("Simple Notch Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"center", tr("Center"), 60, 20, 20000, 1, 0, " Hz"},
                   {"q", tr("Q"), 10, 0.1, 100, 0.05, 2, ""},
                   {"notchOnly", tr("Output Notch Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"notch", tr("Notch Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"width", tr("Notch Width"), 0, 0, 2, 1, 0, "", {tr("Narrow"), tr("Very Narrow"), tr("Super Narrow")}, false},
                   {"notch1", tr("Notch 1"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency1", tr("Frequency 1"), 60, 20, 20000, 1, 0, " Hz"},
                   {"gain1", tr("Gain 1"), -30, -96, 0, 0.5, 1, " dB"},
                   {"notch2", tr("Notch 2"), 0, 0, 1, 1, 0, "", {}, false},
                   {"frequency2", tr("Frequency 2"), 120, 20, 20000, 1, 0, " Hz"},
                   {"gain2", tr("Gain 2"), -30, -96, 0, 0.5, 1, " dB"},
                   {"notch3", tr("Notch 3"), 0, 0, 1, 1, 0, "", {}, false},
                   {"frequency3", tr("Frequency 3"), 180, 20, 20000, 1, 0, " Hz"},
                   {"gain3", tr("Gain 3"), -30, -96, 0, 0.5, 1, " dB"},
                   {"notch4", tr("Notch 4"), 0, 0, 1, 1, 0, "", {}, false},
                   {"frequency4", tr("Frequency 4"), 240, 20, 20000, 1, 0, " Hz"},
                   {"gain4", tr("Gain 4"), -30, -96, 0, 0.5, 1, " dB"},
                   {"notch5", tr("Notch 5"), 0, 0, 1, 1, 0, "", {}, false},
                   {"frequency5", tr("Frequency 5"), 300, 20, 20000, 1, 0, " Hz"},
                   {"gain5", tr("Gain 5"), -30, -96, 0, 0.5, 1, " dB"},
                   {"notch6", tr("Notch 6"), 0, 0, 1, 1, 0, "", {}, false},
                   {"frequency6", tr("Frequency 6"), 360, 20, 20000, 1, 0, " Hz"},
                   {"gain6", tr("Gain 6"), -30, -96, 0, 0.5, 1, " dB"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        const QStringList bandTypes{tr("Bell"), tr("Low Shelf"), tr("High Shelf"), tr("Notch"), tr("Low Pass"), tr("High Pass"), tr("Band Pass")};
        d.append({"parametricEq", tr("Parametric Equalizer"), "Audio Effects/Filter and EQ", false, false,
                  {{"master", tr("Master Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"autoGain", tr("Auto Gain"), 0, 0, 1, 1, 0, "", {}, false},
                   {"propQ", tr("Proportional Q"), 0, 0, 1, 1, 0, "", {}, false},
                   {"phase", tr("Phase"), 0, 0, 1, 1, 0, "", {tr("Minimum (zero latency)"), tr("Linear (no phase shift)")}, false},
                   {"hpOn", tr("HP Enable"), 0, 0, 1, 1, 0, "", {}, false},
                   {"hpFrequency", tr("HP Frequency"), 60, 10, 20000, 1, 0, " Hz"},
                   {"hpSlope", tr("HP Slope"), 1, 0, 5, 1, 0, "", {tr("6 dB/Octave"), tr("12 dB/Octave"), tr("18 dB/Octave"), tr("24 dB/Octave"), tr("36 dB/Octave"), tr("48 dB/Octave")}, false},
                   {"lowOn", tr("Low Shelf Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"lowFrequency", tr("Low Shelf Frequency"), 100, 10, 20000, 1, 0, " Hz"},
                   {"lowGain", tr("Low Shelf Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"lowQ", tr("Low Shelf Q"), 0.71, 0.1, 10, 0.01, 2, ""},
                   {"band1", tr("Band 1 Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency1", tr("Band 1 Frequency"), 200, 10, 20000, 1, 0, " Hz"},
                   {"gain1", tr("Band 1 Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"q1", tr("Band 1 Q"), 2, 0.1, 100, 0.05, 2, ""},
                   {"type1", tr("Band 1 Type"), 0, 0, 6, 1, 0, "", bandTypes, false},
                   {"channel1", tr("Band 1 Channel"), 0, 0, 2, 1, 0, "", {tr("Stereo"), tr("Mid"), tr("Side")}, false},
                   {"dynamic1", tr("Band 1 Dynamic"), 0, 0, 1, 1, 0, "", {}, false},
                   {"threshold1", tr("Band 1 Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"band2", tr("Band 2 Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency2", tr("Band 2 Frequency"), 500, 10, 20000, 1, 0, " Hz"},
                   {"gain2", tr("Band 2 Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"q2", tr("Band 2 Q"), 2, 0.1, 100, 0.05, 2, ""},
                   {"type2", tr("Band 2 Type"), 0, 0, 6, 1, 0, "", bandTypes, false},
                   {"channel2", tr("Band 2 Channel"), 0, 0, 2, 1, 0, "", {tr("Stereo"), tr("Mid"), tr("Side")}, false},
                   {"dynamic2", tr("Band 2 Dynamic"), 0, 0, 1, 1, 0, "", {}, false},
                   {"threshold2", tr("Band 2 Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"band3", tr("Band 3 Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency3", tr("Band 3 Frequency"), 1000, 10, 20000, 1, 0, " Hz"},
                   {"gain3", tr("Band 3 Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"q3", tr("Band 3 Q"), 2, 0.1, 100, 0.05, 2, ""},
                   {"type3", tr("Band 3 Type"), 0, 0, 6, 1, 0, "", bandTypes, false},
                   {"channel3", tr("Band 3 Channel"), 0, 0, 2, 1, 0, "", {tr("Stereo"), tr("Mid"), tr("Side")}, false},
                   {"dynamic3", tr("Band 3 Dynamic"), 0, 0, 1, 1, 0, "", {}, false},
                   {"threshold3", tr("Band 3 Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"band4", tr("Band 4 Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency4", tr("Band 4 Frequency"), 3000, 10, 20000, 1, 0, " Hz"},
                   {"gain4", tr("Band 4 Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"q4", tr("Band 4 Q"), 2, 0.1, 100, 0.05, 2, ""},
                   {"type4", tr("Band 4 Type"), 0, 0, 6, 1, 0, "", bandTypes, false},
                   {"channel4", tr("Band 4 Channel"), 0, 0, 2, 1, 0, "", {tr("Stereo"), tr("Mid"), tr("Side")}, false},
                   {"dynamic4", tr("Band 4 Dynamic"), 0, 0, 1, 1, 0, "", {}, false},
                   {"threshold4", tr("Band 4 Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"band5", tr("Band 5 Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"frequency5", tr("Band 5 Frequency"), 7000, 10, 20000, 1, 0, " Hz"},
                   {"gain5", tr("Band 5 Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"q5", tr("Band 5 Q"), 2, 0.1, 100, 0.05, 2, ""},
                   {"type5", tr("Band 5 Type"), 0, 0, 6, 1, 0, "", bandTypes, false},
                   {"channel5", tr("Band 5 Channel"), 0, 0, 2, 1, 0, "", {tr("Stereo"), tr("Mid"), tr("Side")}, false},
                   {"dynamic5", tr("Band 5 Dynamic"), 0, 0, 1, 1, 0, "", {}, false},
                   {"threshold5", tr("Band 5 Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"highOn", tr("High Shelf Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"highFrequency", tr("High Shelf Frequency"), 10000, 10, 20000, 1, 0, " Hz"},
                   {"highGain", tr("High Shelf Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"highQ", tr("High Shelf Q"), 0.71, 0.1, 10, 0.01, 2, ""},
                   {"lpOn", tr("LP Enable"), 0, 0, 1, 1, 0, "", {}, false},
                   {"lpFrequency", tr("LP Frequency"), 15000, 10, 20000, 1, 0, " Hz"},
                   {"lpSlope", tr("LP Slope"), 1, 0, 5, 1, 0, "", {tr("6 dB/Octave"), tr("12 dB/Octave"), tr("18 dB/Octave"), tr("24 dB/Octave"), tr("36 dB/Octave"), tr("48 dB/Octave")}, false},
                   // Solo a band: hear only the part of the sound it works on.
                   {"listen", tr("Listen"), 0, 0, 9, 1, 0, "", {tr("Off"), tr("HP"), tr("Low Shelf"), tr("Band 1"), tr("Band 2"), tr("Band 3"), tr("Band 4"), tr("Band 5"), tr("High Shelf"), tr("LP")}, false},
                   // Premiere's footer: Constant Q or Width (the editor holds
                   // a band's width in Hz as its frequency moves), Ultra-Quiet
                   // (filters glide every sample, no zipper on moves) and the
                   // graph's Range.
                   {"constantWidth", tr("Constant"), 0, 0, 1, 1, 0, "", {tr("Q"), tr("Width")}, false},
                   {"ultraQuiet", tr("Ultra-Quiet"), 0, 0, 1, 1, 0, "", {}, false},
                   {"range", tr("Range"), 0, 0, 1, 1, 0, "", {tr("30 dB"), tr("96 dB")}, false}}, {}});
        d.append({"loudnessContour", tr("Loudness Contour"), "Audio Effects/Filter and EQ", false, false,
                  {{"level", tr("Listening Level Below Reference"), 20, 0, 40, 0.5, 1, " dB"},
                   {"amount", tr("Amount"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"autoFilter", tr("Auto Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"mode", tr("Filter"), 0, 0, 2, 1, 0, "", {tr("Low Pass"), tr("Band Pass"), tr("High Pass")}, false},
                   {"cutoff", tr("Cutoff"), 400, 20, 20000, 1, 0, " Hz"},
                   {"resonance", tr("Resonance"), 4, 0.5, 20, 0.05, 2, ""},
                   {"envelope", tr("Envelope"), 3, -6, 6, 0.05, 2, " oct"},
                   {"attack", tr("Attack"), 5, 0.1, 500, 0.5, 1, " ms"},
                   {"release", tr("Release"), 150, 1, 3000, 1, 0, " ms"},
                   {"lfoRate", tr("LFO Rate"), 1, 0.01, 20, 0.01, 2, " Hz"},
                   {"lfoDepth", tr("LFO Depth"), 0, 0, 4, 0.05, 2, " oct"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"graphicEq10", tr("Graphic Equalizer (10 Bands)"), "Audio Effects/Filter and EQ", false, false,
                  {{"master", tr("Master Gain"), 0, -20, 20, 0.1, 1, " dB"},
                   {"range", tr("Range"), 48, 1, 96, 1, 0, " dB", {}, false},
                   {"accuracy", tr("Band Response"), 1, 0, 1, 1, 0, "", {tr("Classic (bands add up)"), tr("Matched (sliders exact)")}, false},
                   {"band1", tr("31.25 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band2", tr("62.5 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band3", tr("125 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band4", tr("250 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band5", tr("500 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band6", tr("1 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band7", tr("2 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band8", tr("4 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band9", tr("8 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band10", tr("16 kHz"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"graphicEq20", tr("Graphic Equalizer (20 Bands)"), "Audio Effects/Filter and EQ", false, false,
                  {{"master", tr("Master Gain"), 0, -20, 20, 0.1, 1, " dB"},
                   {"range", tr("Range"), 48, 1, 96, 1, 0, " dB", {}, false},
                   {"accuracy", tr("Band Response"), 1, 0, 1, 1, 0, "", {tr("Classic (bands add up)"), tr("Matched (sliders exact)")}, false},
                   {"band1", tr("31 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band2", tr("44 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band3", tr("63 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band4", tr("88 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band5", tr("125 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band6", tr("180 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band7", tr("250 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band8", tr("355 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band9", tr("500 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band10", tr("710 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band11", tr("1 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band12", tr("1.4 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band13", tr("2 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band14", tr("2.8 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band15", tr("4 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band16", tr("5.6 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band17", tr("8 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band18", tr("11 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band19", tr("16 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band20", tr("20 kHz"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"graphicEq30", tr("Graphic Equalizer (30 Bands)"), "Audio Effects/Filter and EQ", false, false,
                  {{"master", tr("Master Gain"), 0, -20, 20, 0.1, 1, " dB"},
                   {"range", tr("Range"), 48, 1, 96, 1, 0, " dB", {}, false},
                   {"accuracy", tr("Band Response"), 1, 0, 1, 1, 0, "", {tr("Classic (bands add up)"), tr("Matched (sliders exact)")}, false},
                   {"band1", tr("25 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band2", tr("31.5 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band3", tr("40 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band4", tr("50 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band5", tr("63 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band6", tr("80 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band7", tr("100 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band8", tr("125 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band9", tr("160 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band10", tr("200 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band11", tr("250 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band12", tr("315 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band13", tr("400 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band14", tr("500 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band15", tr("630 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band16", tr("800 Hz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band17", tr("1 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band18", tr("1.25 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band19", tr("1.6 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band20", tr("2 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band21", tr("2.5 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band22", tr("3.15 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band23", tr("4 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band24", tr("5 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band25", tr("6.3 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band26", tr("8 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band27", tr("10 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band28", tr("12.5 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band29", tr("16 kHz"), 0, -24, 24, 0.1, 1, " dB"},
                   {"band30", tr("20 kHz"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"scientificFilter", tr("Scientific Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"type", tr("Type"), 1, 0, 3, 1, 0, "", {tr("Bessel"), tr("Butterworth"), tr("Chebyshev"), tr("Elliptical")}, false},
                   {"mode", tr("Mode"), 0, 0, 3, 1, 0, "", {tr("Low Pass"), tr("High Pass"), tr("Band Pass"), tr("Band Stop")}, false},
                   {"order", tr("Order"), 6, 1, 12, 1, 0, "", {}, false},
                   {"cutoff", tr("Cutoff"), 1000, 10, 20000, 1, 0, " Hz"},
                   {"highCutoff", tr("High Cutoff"), 4000, 10, 20000, 1, 0, " Hz"},
                   {"ripple", tr("Passband Ripple"), 1, 0.01, 10, 0.01, 2, " dB", {}, false},
                   {"attenuation", tr("Stopband Attenuation"), 60, 10, 120, 1, 0, " dB", {}, false},
                   {"gain", tr("Master Gain"), 0, -30, 30, 0.1, 1, " dB"}}, {}});
        d.append({"fftFilter", tr("FFT Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"fftSize", tr("FFT Size"), 1, 0, 3, 1, 0, "", {tr("1024"), tr("2048"), tr("4096"), tr("8192")}, false},
                   {"point1", tr("30 Hz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point2", tr("80 Hz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point3", tr("200 Hz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point4", tr("500 Hz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point5", tr("1.2 kHz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point6", tr("3 kHz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point7", tr("7 kHz"), 0, -60, 20, 0.1, 1, " dB"},
                   {"point8", tr("16 kHz"), 0, -60, 20, 0.1, 1, " dB"}}, {}});
        d.append({"filterCurve", tr("Filter Curve EQ"), "Audio Effects/Audacity", false, false,
                  {{"length", tr("Filter Length"), 1, 0, 3, 1, 0, "", {tr("2048 taps"), tr("4096 taps"), tr("8192 taps"), tr("16384 taps")}, false},
                   {"scale", tr("Frequency Scale"), 0, 0, 1, 1, 0, "", {tr("Logarithmic"), tr("Linear")}, false},
                   {"range", tr("Curve Range"), 24, 6, 60, 1, 0, " dB", {}, false},
                   {"output", tr("Output Gain"), 0, -30, 30, 0.1, 1, " dB"}},
                  {{"curve", tr("Curve"), "0,0.5;1,0.5", "curve"}}});
        d.append({"phaser", tr("Phaser"), "Audio Effects/Modulation", false, false,
                  {{"stages", tr("Stages"), 8, 1, 12, 1, 0, "", {}, false},
                   {"intensity", tr("Intensity"), 100, 0, 100, 0.5, 1, " %"},
                   {"depth", tr("Depth"), 70, 0, 100, 0.5, 1, " %"},
                   {"rate", tr("Mod Rate"), 0.3, 0.01, 10, 0.01, 2, " Hz"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"phase", tr("Phase Difference"), 90, 0, 180, 1, 0, " °"},
                   {"startPhase", tr("LFO Start Phase"), 0, 0, 360, 1, 0, " °"},
                   {"wave", tr("LFO Shape"), 0, 0, 1, 1, 0, "", {tr("Sine"), tr("Triangle")}, false},
                   {"upper", tr("Upper Frequency"), 3000, 100, 20000, 10, 0, " Hz"},
                   {"feedback", tr("Feedback"), 0, -95, 95, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 1, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"tape", tr("Tape"), "Audio Effects/Modulation", false, false,
                  {{"wow", tr("Wow"), 30, 0, 100, 1, 0, " %"},
                   {"wowRate", tr("Wow Rate"), 0.6, 0.1, 4, 0.01, 2, " Hz"},
                   {"flutter", tr("Flutter"), 20, 0, 100, 1, 0, " %"},
                   {"flutterRate", tr("Flutter Rate"), 7, 3, 20, 0.1, 1, " Hz"},
                   {"drive", tr("Saturation"), 30, 0, 100, 1, 0, " %"},
                   {"bump", tr("Head Bump"), 2, 0, 6, 0.1, 1, " dB"},
                   {"highCut", tr("High Cut"), 15000, 3000, 20000, 10, 0, " Hz"},
                   {"hiss", tr("Hiss"), -90, -90, -30, 0.5, 1, " dB"},
                   {"mix", tr("Mix"), 100, 0, 100, 1, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"flanger", tr("Flanger"), "Audio Effects/Modulation", false, false,
                  {{"initial", tr("Initial Delay Time"), 0.5, 0.1, 20, 0.05, 2, " ms"},
                   {"final", tr("Final Delay Time"), 3, 0.1, 20, 0.05, 2, " ms"},
                   {"stereoPhase", tr("Stereo Phasing"), 90, 0, 360, 1, 0, " °"},
                   {"feedback", tr("Feedback"), 50, 0, 98, 0.5, 1, " %"},
                   {"rate", tr("Modulation Rate"), 0.5, 0.01, 10, 0.01, 2, " Hz"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"inverted", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false},
                   {"special", tr("Special Effects"), 0, 0, 1, 1, 0, "", {}, false},
                   {"sinusoidal", tr("Sinusoidal"), 1, 0, 1, 1, 0, "", {}, false},
                   {"throughZero", tr("Through-Zero"), 0, 0, 1, 1, 0, "", {}, false},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 1, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"adaptiveNoise", tr("Adaptive Noise Reduction"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"reduce", tr("Reduce Noise By"), 10, 0, 60, 0.5, 1, " dB"},
                   {"noisiness", tr("Noisiness"), 30, 0, 100, 0.5, 1, " %"},
                   {"noiseFloor", tr("Fine Tune Noise Floor"), 0, -10, 10, 0.1, 1, " dB"},
                   {"threshold", tr("Signal Threshold"), 0, -10, 10, 0.1, 1, " dB"},
                   {"decay", tr("Spectral Decay Rate"), 150, 0, 1000, 1, 0, " ms"},
                   {"broadband", tr("Broadband Preservation"), 100, 0, 500, 1, 0, " Hz"},
                   {"fftSize", tr("FFT Size"), 1, 0, 3, 1, 0, "", {tr("512"), tr("1024"), tr("2048"), tr("4096")}, false},
                   {"highQuality", tr("High Quality Mode"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"convolutionReverb", tr("Convolution Reverb"), "Audio Effects/Reverb", false, false,
                  {{"impulse", tr("Impulse"), 1, 0, 6, 1, 0, "", {tr("Small Room"), tr("Medium Room"), tr("Large Room"), tr("Concert Hall"), tr("Cathedral"), tr("Plate"), tr("Custom (Impulse File)")}, false},
                   {"mix", tr("Mix"), 40, 0, 100, 0.5, 1, " %"},
                   {"roomSize", tr("Room Size"), 100, 25, 200, 1, 0, " %", {}, false},
                   {"dampLow", tr("Damping LF"), 0, 0, 100, 1, 0, " %", {}, false},
                   {"dampHigh", tr("Damping HF"), 30, 0, 100, 1, 0, " %", {}, false},
                   {"preDelay", tr("Pre-Delay"), 10, 0, 200, 1, 0, " ms", {}, false},
                   {"width", tr("Width"), 100, 0, 300, 1, 0, " %"},
                   {"gain", tr("Gain"), 0, -30, 30, 0.1, 1, " dB"}},
                  {{"impulseFile", tr("Impulse File"), "", "file"}}});
        d.append({"doppler", tr("Doppler"), "Audio Effects/Stereo Imagery", false, false,
                  {{"speed", tr("Speed"), 25, 1, 150, 0.5, 1, " m/s"},
                   {"distance", tr("Closest Distance"), 8, 0.5, 100, 0.5, 1, " m"},
                   {"passAt", tr("Passes At"), 2, 0, 600, 0.05, 2, " s", {}, false},
                   {"direction", tr("Direction"), 0, 0, 1, 1, 0, "", {tr("Left to Right"), tr("Right to Left")}, false},
                   {"width", tr("Pan Width"), 80, 0, 100, 1, 0, " %"},
                   {"attenuation", tr("Distance Fade"), 100, 0, 100, 1, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 1, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"upmix51", tr("Upmix to 5.1"), "Audio Effects/Stereo Imagery", false, false,
                  {{"center", tr("Center"), 50, 0, 100, 0.5, 0, " %"},
                   {"front", tr("Front Extraction"), 100, 0, 100, 0.5, 0, " %"},
                   {"surround", tr("Surround Level"), -3, -30, 6, 0.1, 1, " dB"},
                   {"lfe", tr("LFE Level"), -6, -60, 6, 0.1, 1, " dB"}}, {}});
        d.append({"surroundReverb", tr("Surround Reverb"), "Audio Effects/Reverb", false, false,
                  {{"decay", tr("Decay Time"), 1500, 100, 10000, 10, 0, " ms"},
                   {"preDelay", tr("Pre-Delay"), 20, 0, 200, 1, 0, " ms"},
                   {"diffusion", tr("Diffusion"), 80, 0, 100, 0.5, 0, " %"},
                   {"perception", tr("Perception"), 50, 0, 100, 0.5, 0, " %"},
                   {"roomSize", tr("Room Size"), 50, 0, 100, 0.5, 0, " %"},
                   {"dimension", tr("Dimension"), 1, 0.2, 4, 0.05, 2, ""},
                   {"location", tr("Left/Right Location"), 0, -100, 100, 1, 0, ""},
                   {"highPass", tr("High Pass Cutoff"), 40, 10, 2000, 1, 0, " Hz"},
                   {"lowPass", tr("Low Pass Cutoff"), 8000, 200, 20000, 10, 0, " Hz"},
                   {"dry", tr("Dry"), 100, 0, 100, 0.5, 0, " %"},
                   {"wet", tr("Wet"), 30, 0, 100, 0.5, 0, " %"},
                   {"width", tr("Width"), 100, 0, 200, 1, 0, " %"}}, {}});
        d.append({"fillLeft", tr("Fill Left with Right"), "Audio Effects/Special", false, false, {}, {}});
        d.append({"fillRight", tr("Fill Right with Left"), "Audio Effects/Special", false, false, {}, {}});
        d.append({"audioInvert", tr("Invert"), "Audio Effects/Special", false, false, {}, {}});
        d.append({"swapChannels", tr("Swap Channels"), "Audio Effects/Special", false, false, {}, {}});
        d.append({"guitarSuite", tr("Guitar Suite"), "Audio Effects/Special", false, false,
                  {{"compressor", tr("Compressor"), 30, 0, 100, 0.5, 0, " %"},
                   {"distortion", tr("Distortion"), 40, 0, 100, 0.5, 0, " %"},
                   {"distortionType", tr("Distortion Type"), 1, 0, 2, 1, 0, "", {tr("Fuzz"), tr("Overdrive"), tr("Tube")}, false},
                   {"amp", tr("Amp"), 2, 0, 4, 1, 0, "", {tr("None"), tr("Small Combo"), tr("British Stack"), tr("American Combo"), tr("Bass Cabinet")}, false},
                   {"filter", tr("Filter"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Low Pass"), tr("High Pass"), tr("Band Pass"), tr("Formant")}, false},
                   {"frequency", tr("Filter Frequency"), 1000, 50, 15000, 10, 0, " Hz"},
                   {"resonance", tr("Filter Resonance"), 20, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -30, 30, 0.1, 1, " dB"}}, {}});
        d.append({"loudnessMeter", tr("Loudness Meter"), "Audio Effects/Special", false, false,
                  {{"target", tr("Target Loudness"), -23, -40, -5, 0.5, 1, " LUFS", {}, false},
                   {"peakMax", tr("True Peak Maximum"), -1, -10, 0, 0.1, 1, " dBTP", {}, false}}, {}});
        d.append({"loudnessRadar", tr("Loudness Radar"), "Audio Effects/Special", false, false,
                  {{"target", tr("Target Loudness"), -23, -40, -5, 0.5, 1, " LUFS", {}, false},
                   {"speed", tr("Radar Speed"), 1, 0, 6, 1, 0, "", {tr("10 Seconds"), tr("1 Minute"), tr("5 Minutes"), tr("10 Minutes"), tr("15 Minutes"), tr("30 Minutes"), tr("1 Hour")}, false},
                   {"resolution", tr("Radar Resolution"), 1, 0, 2, 1, 0, "", {tr("1 LU"), tr("3 LU"), tr("6 LU")}, false},
                   {"momentaryRange", tr("Momentary Range"), 0, 0, 1, 1, 0, "", {tr("EBU +9"), tr("EBU +18")}, false},
                   {"lowLevel", tr("Low Level Below"), -20, -40, 0, 1, 0, " LU", {}, false},
                   {"unit", tr("Loudness Unit"), 0, 0, 2, 1, 0, "", {tr("LUFS"), tr("LU"), tr("LKFS")}, false},
                   {"peakMax", tr("Peak Indicator"), -2, -10, 0, 0.1, 1, " dBTP", {}, false}}, {}});
        d.append({"mastering", tr("Mastering"), "Audio Effects/Special", false, false,
                  {{"lowOn", tr("Low Shelf Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"lowFrequency", tr("Low Shelf Frequency"), 100, 20, 1000, 1, 0, " Hz"},
                   {"lowGain", tr("Low Shelf Gain"), 0, -15, 15, 0.1, 1, " dB"},
                   {"peakOn", tr("Peak Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"peakFrequency", tr("Peak Frequency"), 1000, 100, 10000, 5, 0, " Hz"},
                   {"peakGain", tr("Peak Gain"), 0, -15, 15, 0.1, 1, " dB"},
                   {"peakQ", tr("Peak Q"), 1, 0.1, 10, 0.05, 2, ""},
                   {"highOn", tr("High Shelf Enable"), 1, 0, 1, 1, 0, "", {}, false},
                   {"highFrequency", tr("High Shelf Frequency"), 8000, 1000, 20000, 10, 0, " Hz"},
                   {"highGain", tr("High Shelf Gain"), 0, -15, 15, 0.1, 1, " dB"},
                   {"reverb", tr("Reverb Amount"), 0, 0, 100, 0.5, 0, " %"},
                   {"exciterMode", tr("Exciter Mode"), 1, 0, 2, 1, 0, "", {tr("Retro"), tr("Tape"), tr("Tube")}, false},
                   {"exciter", tr("Exciter Amount"), 0, 0, 100, 0.5, 0, " %"},
                   {"widener", tr("Widener"), 50, 0, 100, 0.5, 0, ""},
                   {"maximizer", tr("Loudness Maximizer"), 0, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"vocalEnhancer", tr("Vocal Enhancer"), "Audio Effects/Special", false, false,
                  {{"mode", tr("Mode"), 0, 0, 2, 1, 0, "", {tr("Low Tone"), tr("High Tone"), tr("Music")}, false}}, {}});
        d.append({"pannerAmbisonics", tr("Panner - Ambisonics"), "Audio Effects/Special", false, false,
                  {{"pan", tr("Pan"), 0, -180, 180, 1, 0, " °"},
                   {"elevation", tr("Elevation"), 0, -90, 90, 1, 0, " °"},
                   {"spread", tr("Spread"), 60, 0, 180, 1, 0, " °"}}, {}});
        d.append({"binauralizer", tr("Binauralizer - Ambisonics"), "Audio Effects/Special", false, false,
                  {{"pan", tr("Pan"), 0, -180, 180, 1, 0, " °"},
                   {"tilt", tr("Tilt"), 0, -90, 90, 1, 0, " °"},
                   {"roll", tr("Roll"), 0, -180, 180, 1, 0, " °"}}, {}});
        d.append({"gain", tr("Amplify"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"gain", tr("Gain"), 6, -96, 30, 0.1, 1, " dB"}}, {}});
        d.append({"compressor", tr("Dynamics Processing"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"ratio", tr("Ratio"), 4, 1, 100, 0.1, 1, ":1"},
                   {"knee", tr("Knee"), 6, 0, 30, 0.5, 1, " dB"},
                   {"attack", tr("Attack"), 10, 0, 500, 0.5, 1, " ms"},
                   {"release", tr("Release"), 150, 1, 3000, 1, 0, " ms"},
                   {"autoRelease", tr("Auto Release"), 0, 0, 1, 1, 0, "", {}, false},
                   {"makeup", tr("Makeup Gain"), 0, -12, 30, 0.1, 1, " dB"},
                   {"autoMakeup", tr("Auto Makeup"), 0, 0, 1, 1, 0, "", {}, false},
                   {"detect", tr("Detection"), 0, 0, 1, 1, 0, "", {tr("RMS"), tr("Peak")}, false},
                   {"link", tr("Channel Link"), 100, 0, 100, 1, 0, " %"},
                   {"sidechainHp", tr("Sidechain High Pass"), 0, 0, 500, 1, 0, " Hz"},
                   {"lookahead", tr("Lookahead"), 0, 0, 20, 0.5, 1, " ms", {}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"sidechain", tr("Sidechain"), 0, 0, 16, 1, 0, "", sidechainChoices(), false},
                   // The Clip Fx Editor's Dynamics and Settings tabs: a drawn
                   // transfer curve (the "curve" text, see audiorack) takes
                   // over Threshold, Ratio and Knee.
                   {"spline", tr("Spline Curves"), 0, 0, 1, 1, 0, "", {}, false},
                   {"inputGain", tr("Input Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"detAttack", tr("Detector Attack"), 0, 0, 500, 0.1, 1, " ms"},
                   {"detRelease", tr("Detector Release"), 10, 1, 5000, 1, 0, " ms"},
                   {"sidechainLp", tr("Sidechain Low Pass"), 0, 0, 20000, 10, 0, " Hz"}},
                  {{"curve", tr("Transfer Curve"), "", "hidden"}}});
        d.append({"autoDuck", tr("Auto Duck"), "Audio Effects/Audacity", false, false,
                  {{"sidechain", tr("Duck Under"), 1, 0, 16, 1, 0, "", sidechainChoices(), false},
                   {"amount", tr("Duck Amount"), -12, -60, 0, 0.5, 1, " dB"},
                   {"threshold", tr("Threshold"), -30, -70, 0, 0.5, 1, " dB"},
                   {"maxPause", tr("Maximum Pause"), 1, 0, 5, 0.05, 2, " s"},
                   {"fadeDown", tr("Fade Down"), 200, 0, 3000, 10, 0, " ms"},
                   {"fadeUp", tr("Fade Up"), 500, 0, 5000, 10, 0, " ms"}}, {}});
        d.append({"multiband", tr("Multiband Compressor"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"low", tr("Low Crossover"), 120, 20, 1000, 1, 0, " Hz"},
                   {"mid", tr("Mid Crossover"), 1000, 200, 8000, 1, 0, " Hz"},
                   {"high", tr("High Crossover"), 5000, 1000, 18000, 1, 0, " Hz"},
                   {"thresh1", tr("Band 1 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain1", tr("Band 1 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio1", tr("Band 1 Ratio"), 2, 0.5, 100, 0.1, 1, ":1"},
                   {"attack1", tr("Band 1 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release1", tr("Band 1 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo1", tr("Band 1 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass1", tr("Band 1 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"link1", tr("Band 1 Stereo Link"), 100, 0, 100, 1, 0, " %"},
                   {"thresh2", tr("Band 2 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain2", tr("Band 2 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio2", tr("Band 2 Ratio"), 2, 0.5, 100, 0.1, 1, ":1"},
                   {"attack2", tr("Band 2 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release2", tr("Band 2 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo2", tr("Band 2 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass2", tr("Band 2 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"link2", tr("Band 2 Stereo Link"), 100, 0, 100, 1, 0, " %"},
                   {"thresh3", tr("Band 3 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain3", tr("Band 3 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio3", tr("Band 3 Ratio"), 2, 0.5, 100, 0.1, 1, ":1"},
                   {"attack3", tr("Band 3 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release3", tr("Band 3 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo3", tr("Band 3 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass3", tr("Band 3 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"link3", tr("Band 3 Stereo Link"), 100, 0, 100, 1, 0, " %"},
                   {"thresh4", tr("Band 4 Threshold"), -20, -60, 0, 0.1, 1, " dB"},
                   {"gain4", tr("Band 4 Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"ratio4", tr("Band 4 Ratio"), 2, 0.5, 100, 0.1, 1, ":1"},
                   {"attack4", tr("Band 4 Attack"), 1, 0, 500, 0.5, 1, " ms"},
                   {"release4", tr("Band 4 Release"), 100, 1, 5000, 1, 0, " ms"},
                   {"solo4", tr("Band 4 Solo"), 0, 0, 1, 1, 0, "", {}, false},
                   {"bypass4", tr("Band 4 Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"link4", tr("Band 4 Stereo Link"), 100, 0, 100, 1, 0, " %"},
                   {"output", tr("Output Gain"), 0, -18, 18, 0.1, 1, " dB"},
                   {"limitBypass", tr("Limiter Bypass"), 0, 0, 1, 1, 0, "", {}, false},
                   {"limitThresh", tr("Limiter Threshold"), -10, -30, 0, 0.1, 1, " dB"},
                   {"margin", tr("Margin"), -0.1, -12, 0, 0.1, 1, " dB"},
                   {"limitAttack", tr("Limiter Attack"), 5, 0, 100, 0.5, 1, " ms"},
                   {"limitRelease", tr("Limiter Release"), 500, 1, 5000, 1, 0, " ms"},
                   {"spectrumInput", tr("Spectrum on Input"), 0, 0, 1, 1, 0, "", {}, false},
                   {"brickwall", tr("Brickwall Limiter"), 1, 0, 1, 1, 0, "", {}, false},
                   {"link", tr("Link Band Controls"), 0, 0, 1, 1, 0, "", {}, false},
                   {"knee", tr("Knee"), 6, 0, 24, 0.5, 1, " dB"},
                   {"detect", tr("Detection"), 0, 0, 1, 1, 0, "", {tr("RMS"), tr("Peak")}, false},
                   {"lookahead", tr("Lookahead"), 0, 0, 20, 0.5, 1, " ms", {}, false},
                   {"msMode", tr("Stereo Mode"), 0, 0, 1, 1, 0, "", {tr("Left/Right"), tr("Mid/Side")}, false},
                   {"autoMakeup", tr("Auto Makeup (per band)"), 0, 0, 1, 1, 0, "", {}, false},
                   {"truePeak", tr("True Peak Limiting"), 0, 0, 1, 1, 0, "", {}, false},
                   {"sidechain", tr("Sidechain"), 0, 0, 16, 1, 0, "", sidechainChoices(), false}}, {}});
        d.append({"limiter", tr("Hard Limiter"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"ceiling", tr("Maximum Amplitude"), -1, -100, 0, 0.1, 1, " dB"},
                   {"inputBoost", tr("Input Boost"), 0, -100, 50, 0.1, 1, " dB"},
                   {"lookahead", tr("Look-Ahead Time"), 7, 0, 20, 0.1, 1, " ms", {}, false},
                   {"release", tr("Release Time"), 100, 1, 1000, 1, 0, " ms"},
                   {"truePeak", tr("Peak Mode"), 0, 0, 1, 1, 0, "", {tr("Peak"), tr("True Peak")}, false},
                   {"hold", tr("Hold"), 0, 0, 50, 0.5, 1, " ms"},
                   {"knee", tr("Knee Width"), 0, 0, 10, 0.1, 1, " dB"},
                   {"makeup", tr("Apply Makeup Gain"), 0, 0, 1, 1, 0, "", {}, false},
                   {"link", tr("Link Channels"), 1, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"loudnessMaximizer", tr("Loudness Maximizer"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -6, -30, 0, 0.1, 1, " dB"},
                   {"ceiling", tr("Output Ceiling"), -1, -12, 0, 0.1, 1, " dB"},
                   {"release", tr("Release"), 100, 1, 1000, 1, 0, " ms"},
                   {"clip", tr("Soft Clip"), 30, 0, 100, 1, 0, " %"},
                   {"lookahead", tr("Lookahead"), 5, 0.5, 20, 0.1, 1, " ms", {}, false}}, {}});
        d.append({"expander", tr("Expander"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -40, -80, 0, 0.5, 1, " dB"},
                   {"ratio", tr("Ratio"), 2, 1, 20, 0.1, 1, ":1"},
                   {"knee", tr("Knee"), 6, 0, 24, 0.5, 1, " dB"},
                   {"range", tr("Range"), 30, 0, 96, 0.5, 1, " dB"},
                   {"attack", tr("Attack"), 2, 0, 200, 0.5, 1, " ms"},
                   {"release", tr("Release"), 150, 1, 3000, 1, 0, " ms"},
                   {"detect", tr("Detection"), 0, 0, 1, 1, 0, "", {tr("RMS"), tr("Peak")}, false}}, {}});
        d.append({"noiseGate", tr("Noise Gate"), "Audio Effects/Audacity", false, false,
                  {{"threshold", tr("Threshold"), -40, -96, 0, 0.5, 1, " dB"},
                   {"reduction", tr("Level Reduction"), -24, -100, 0, 0.5, 1, " dB"},
                   {"attack", tr("Attack"), 10, 0, 1000, 1, 0, " ms"},
                   {"hold", tr("Hold"), 50, 0, 2000, 1, 0, " ms"},
                   {"decay", tr("Decay"), 100, 1, 4000, 1, 0, " ms"},
                   {"above", tr("Gate Frequencies Above"), 0, 0, 10, 0.1, 1, " kHz", {}, false},
                   {"link", tr("Stereo Link"), 1, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"eq", tr("Simple Parametric EQ"), "Audio Effects/Filter and EQ", false, false,
                  {{"low", tr("Low Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"lowFrequency", tr("Low Frequency"), 200, 20, 1000, 1, 0, " Hz"},
                   {"mid", tr("Mid Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"midFrequency", tr("Mid Frequency"), 1000, 100, 10000, 5, 0, " Hz"},
                   {"midQ", tr("Mid Q"), 1, 0.1, 10, 0.05, 2, ""},
                   {"high", tr("High Gain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"highFrequency", tr("High Frequency"), 5000, 1000, 20000, 10, 0, " Hz"}}, {}});
        d.append({"highpass", tr("Highpass"), "Audio Effects/Filter and EQ", false, false,
                  {{"cutoff", tr("Cutoff"), 120, 10, 10000, 1, 0, " Hz"},
                   {"slope", tr("Slope"), 1, 0, 5, 1, 0, "", {tr("6 dB/Octave"), tr("12 dB/Octave"), tr("18 dB/Octave"), tr("24 dB/Octave"), tr("36 dB/Octave"), tr("48 dB/Octave")}, false},
                   {"resonance", tr("Resonance"), 0, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"lowpass", tr("Lowpass"), "Audio Effects/Filter and EQ", false, false,
                  {{"cutoff", tr("Cutoff"), 8000, 20, 20000, 10, 0, " Hz"},
                   {"slope", tr("Slope"), 1, 0, 5, 1, 0, "", {tr("6 dB/Octave"), tr("12 dB/Octave"), tr("18 dB/Octave"), tr("24 dB/Octave"), tr("36 dB/Octave"), tr("48 dB/Octave")}, false},
                   {"resonance", tr("Resonance"), 0, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"bassTreble", tr("Bass and Treble"), "Audio Effects/Audacity", false, false,
                  {{"bass", tr("Bass"), 0, -30, 30, 0.1, 1, " dB"},
                   {"treble", tr("Treble"), 0, -30, 30, 0.1, 1, " dB"},
                   {"volume", tr("Volume"), 0, -30, 30, 0.1, 1, " dB"},
                   {"link", tr("Link Volume Sliders"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"shelf", tr("Shelf Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"kind", tr("Type"), 0, 0, 1, 1, 0, "", {tr("Low Shelf"), tr("High Shelf")}, false},
                   {"frequency", tr("Frequency"), 200, 20, 20000, 1, 0, " Hz"},
                   {"gain", tr("Gain"), 0, -30, 30, 0.1, 1, " dB"},
                   {"slope", tr("Slope"), 0.71, 0.1, 2, 0.01, 2, ""}}, {}});
        d.append({"graphicPhase", tr("Graphic Phase Shifter"), "Audio Effects/Stereo Imagery", false, false,
                  {{"phase1", tr("60 Hz"), 0, -180, 180, 1, 0, "°"},
                   {"phase2", tr("250 Hz"), 0, -180, 180, 1, 0, "°"},
                   {"phase3", tr("1 kHz"), 0, -180, 180, 1, 0, "°"},
                   {"phase4", tr("4 kHz"), 0, -180, 180, 1, 0, "°"},
                   {"phase5", tr("12 kHz"), 0, -180, 180, 1, 0, "°"},
                   {"channel", tr("Channel"), 1, 0, 2, 1, 0, "", {tr("Both"), tr("Left"), tr("Right")}, false},
                   {"fftSize", tr("FFT Size"), 1, 0, 2, 1, 0, "", {"1024", "2048", "4096"}, false}}, {}});
        d.append({"tiltEq", tr("Tilt EQ"), "Audio Effects/Filter and EQ", false, false,
                  {{"tilt", tr("Tilt"), 0, -12, 12, 0.1, 1, " dB"},
                   {"pivot", tr("Pivot Frequency"), 1000, 100, 10000, 10, 0, " Hz"}}, {}});
        d.append({"reverb", tr("Studio Reverb"), "Audio Effects/Reverb", false, false,
                  {{"roomSize", tr("Room Size"), 50, 0, 100, 0.5, 1, " %"},
                   {"decay", tr("Decay"), 1.8, 0.1, 30, 0.05, 2, " s"},
                   {"preDelay", tr("Pre-Delay"), 10, 0, 250, 0.5, 1, " ms"},
                   {"early", tr("Early Reflections"), 30, 0, 100, 0.5, 1, " %"},
                   {"diffusion", tr("Diffusion"), 70, 0, 100, 0.5, 1, " %"},
                   {"damping", tr("High Frequency Damping"), 50, 0, 100, 0.5, 1, " %"},
                   {"lowCut", tr("Low Frequency Cut"), 80, 10, 1000, 1, 0, " Hz"},
                   {"highCut", tr("High Frequency Cut"), 9000, 1000, 20000, 10, 0, " Hz"},
                   {"width", tr("Width"), 100, 0, 200, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 25, 0, 100, 0.5, 1, " %"},
                   {"freeze", tr("Freeze"), 0, 0, 1, 1, 0, "", {}, false},
                   {"output", tr("Output"), 0, 0, 2, 1, 0, "", {tr("Full Reverb"), tr("Early Reflections Only"), tr("Tail Only")}, false}}, {}});
        d.append({"fullReverb", tr("Full Reverb"), "Audio Effects/Reverb", false, false,
                  {{"decay", tr("Decay Time"), 1800, 100, 30000, 10, 0, " ms"},
                   {"preDelay", tr("Pre-Decay Time"), 20, 0, 250, 0.5, 1, " ms"},
                   {"diffusion", tr("Diffusion"), 75, 0, 100, 0.5, 1, " %"},
                   {"perception", tr("Perception"), 40, 0, 100, 0.5, 1, " %"},
                   {"roomSize", tr("Room Size"), 60, 0, 100, 0.5, 1, " %"},
                   {"dimension", tr("Dimension"), 100, 0, 200, 0.5, 1, " %"},
                   {"lowCut", tr("Low Frequency Cut"), 60, 10, 1000, 1, 0, " Hz"},
                   {"highCut", tr("High Frequency Cut"), 10000, 1000, 20000, 10, 0, " Hz"},
                   {"dry", tr("Dry"), 100, 0, 200, 0.5, 1, " %"},
                   {"reverb", tr("Reverberation"), 40, 0, 200, 0.5, 1, " %"},
                   {"early", tr("Early Reflections"), 30, 0, 200, 0.5, 1, " %"}}, {}});
        d.append({"springReverb", tr("Spring Reverb"), "Audio Effects/Reverb", false, false,
                  {{"decay", tr("Decay"), 2, 0.2, 10, 0.05, 2, " s"},
                   {"tension", tr("Tension"), 45, 20, 120, 0.5, 1, " ms"},
                   {"dispersion", tr("Dispersion"), 70, 0, 100, 0.5, 0, " %"},
                   {"tone", tr("Tone"), 4500, 1000, 10000, 10, 0, " Hz"},
                   {"drip", tr("Drip"), 40, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 30, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"plateReverb", tr("Plate Reverb"), "Audio Effects/Reverb", false, false,
                  {{"size", tr("Size"), 100, 50, 150, 0.5, 1, " %"},
                   {"decay", tr("Decay"), 2.5, 0.2, 30, 0.05, 2, " s"},
                   {"preDelay", tr("Pre-Delay"), 0, 0, 250, 0.5, 1, " ms"},
                   {"bandwidth", tr("Bandwidth"), 95, 0, 100, 0.5, 1, " %"},
                   {"damping", tr("Damping"), 30, 0, 100, 0.5, 1, " %"},
                   {"modulation", tr("Modulation"), 50, 0, 100, 0.5, 1, " %"},
                   {"width", tr("Width"), 100, 0, 200, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 25, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"gatedReverb", tr("Gated Reverb"), "Audio Effects/Reverb", false, false,
                  {{"roomSize", tr("Room Size"), 80, 0, 100, 0.5, 1, " %"},
                   {"decay", tr("Decay"), 3, 0.3, 10, 0.05, 2, " s"},
                   {"threshold", tr("Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"hold", tr("Hold"), 250, 10, 2000, 1, 0, " ms"},
                   {"release", tr("Release"), 30, 1, 1000, 1, 0, " ms"},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"shimmerReverb", tr("Shimmer Reverb"), "Audio Effects/Reverb", false, false,
                  {{"roomSize", tr("Room Size"), 80, 0, 100, 0.5, 1, " %"},
                   {"decay", tr("Decay"), 6, 0.5, 30, 0.05, 2, " s"},
                   {"pitch", tr("Pitch"), 12, -12, 24, 1, 0, " st"},
                   {"shimmer", tr("Shimmer"), 40, 0, 100, 0.5, 1, " %"},
                   {"damping", tr("Damping"), 40, 0, 100, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 40, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"audacityReverb", tr("Reverb"), "Audio Effects/Audacity", false, false,
                  {{"roomSize", tr("Room Size"), 75, 0, 100, 0.5, 0, " %"},
                   {"preDelay", tr("Pre-delay"), 10, 0, 200, 0.5, 0, " ms"},
                   {"reverberance", tr("Reverberance"), 50, 0, 100, 0.5, 0, " %"},
                   {"damping", tr("Damping"), 50, 0, 100, 0.5, 0, " %"},
                   {"toneLow", tr("Tone Low"), 100, 0, 100, 0.5, 0, " %"},
                   {"toneHigh", tr("Tone High"), 100, 0, 100, 0.5, 0, " %"},
                   {"wetGain", tr("Wet Gain"), -1, -20, 10, 0.1, 1, " dB"},
                   {"dryGain", tr("Dry Gain"), -1, -20, 10, 0.1, 1, " dB"},
                   {"width", tr("Stereo Width"), 100, 0, 100, 0.5, 0, " %"},
                   {"wetOnly", tr("Wet Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"audioEcho", tr("Echo"), "Audio Effects/Audacity", false, false,
                  {{"delay", tr("Delay Time"), 1, 0.001, 10, 0.001, 3, " s", {}, false},
                   {"decay", tr("Decay Factor"), 0.5, 0, 0.99, 0.01, 2, ""}}, {}});
        d.append({"denoise", tr("DeNoise"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"amount", tr("Amount"), 40, 0, 100, 0.5, 0, " %"},
                   {"focus", tr("Processing Focus"), 0, 0, 4, 1, 0, "",
                    {tr("All Frequencies"), tr("Lower Frequencies"), tr("Middle Frequencies"), tr("Low and High Frequencies"), tr("Higher Frequencies")}, false},
                   {"noiseOnly", tr("Output Noise Only"), 0, 0, 1, 1, 0, "", {}, false},
                   {"gain", tr("Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"dehummer", tr("DeHummer"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"frequency", tr("Frequency"), 1, 0, 2, 1, 0, "", {tr("50 Hz"), tr("60 Hz"), tr("Auto")}, false},
                   {"harmonics", tr("Harmonics"), 4, 1, 8, 1, 0, ""},
                   {"reduction", tr("Reduction"), 30, 0, 60, 0.5, 1, " dB"},
                   {"width", tr("Notch Width"), 2, 0.2, 20, 0.1, 1, " Hz"},
                   {"widthMode", tr("Harmonic Width"), 0, 0, 1, 1, 0, "", {tr("Constant (Hz)"), tr("Proportional (Q)")}, false},
                   {"filter", tr("Filter"), 0, 0, 1, 1, 0, "", {tr("Notch"), tr("Comb")}, false},
                   {"track", tr("Track Drift"), 0, 0, 1, 1, 0, "", {}, false},
                   {"humOnly", tr("Output Hum Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"declick", tr("Automatic Click Remover"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"width", tr("Max Click Width"), 1.5, 0.1, 5, 0.1, 1, " ms"},
                   {"detector", tr("Detector"), 0, 0, 1, 1, 0, "", {tr("AR Model"), tr("Difference")}, false},
                   {"complexity", tr("Complexity"), 100, 0, 100, 1, 0, ""},
                   {"clicksOnly", tr("Output Clicks Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"deesser", tr("DeEsser"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"frequency", tr("Center Frequency"), 5000, 1000, 16000, 50, 0, " Hz"},
                   {"bandwidth", tr("Bandwidth"), 3000, 200, 10000, 50, 0, " Hz"},
                   {"reduction", tr("Max Reduction"), 12, 0, 30, 0.5, 1, " dB"},
                   {"mode", tr("Mode"), 0, 0, 1, 1, 0, "", {tr("Multiband"), tr("Broadband")}, false},
                   {"listen", tr("Output Sibilance Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"upwardCompressor", tr("Upward Compressor"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"threshold", tr("Threshold"), -30, -80, 0, 0.5, 1, " dB"},
                   {"ratio", tr("Ratio"), 2, 1, 10, 0.1, 1, ":1"},
                   {"maxGain", tr("Max Gain"), 12, 0, 40, 0.5, 1, " dB"},
                   {"floor", tr("Noise Floor"), -60, -100, -20, 0.5, 1, " dB"},
                   {"attack", tr("Attack"), 5, 0, 200, 0.5, 1, " ms"},
                   {"release", tr("Release"), 200, 1, 3000, 1, 0, " ms"}}, {}});
        d.append({"transientShaper", tr("Transient Shaper"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"attack", tr("Attack"), 0, -24, 24, 0.1, 1, " dB"},
                   {"sustain", tr("Sustain"), 0, -24, 24, 0.1, 1, " dB"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"leveler", tr("Leveler"), "Audio Effects/Audacity", false, false,
                  {{"target", tr("Target Level"), -18, -40, 0, 0.5, 1, " dB"},
                   {"maxBoost", tr("Max Boost"), 12, 0, 30, 0.5, 1, " dB"},
                   {"maxCut", tr("Max Cut"), 12, 0, 30, 0.5, 1, " dB"},
                   {"speed", tr("Speed"), 1000, 10, 10000, 10, 0, " ms"},
                   {"gate", tr("Gate Below"), -50, -90, -10, 0.5, 1, " dB"}}, {}});
        d.append({"clipper", tr("Clipper"), "Audio Effects/Amplitude and Compression", false, false,
                  {{"input", tr("Input Gain"), 0, -24, 36, 0.1, 1, " dB"},
                   {"ceiling", tr("Ceiling"), -0.3, -30, 0, 0.1, 1, " dB"},
                   {"mode", tr("Shape"), 1, 0, 1, 1, 0, "", {tr("Hard"), tr("Soft")}, false},
                   {"oversample", tr("Oversampling"), 2, 0, 2, 1, 0, "", {tr("Off"), tr("2x"), tr("4x")}, false},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"noiseReduction", tr("Noise Reduction"), "Audio Effects/Audacity", false, false,
                  {{"reduction", tr("Noise Reduction"), 12, 0, 48, 0.5, 1, " dB"},
                   {"sensitivity", tr("Sensitivity"), 6, 0, 24, 0.25, 2, " dB"},
                   {"smoothing", tr("Frequency Smoothing"), 3, 0, 12, 1, 0, " bands", {}, false},
                   {"attack", tr("Attack"), 20, 0, 120, 1, 0, " ms", {}, false},
                   {"release", tr("Release"), 100, 10, 1000, 5, 0, " ms"},
                   {"mode", tr("Output"), 0, 0, 1, 1, 0, "", {tr("Reduce"), tr("Residue")}, false}},
                  {{"profile", tr("Noise Profile"), "", "noiseProfile"}}});
        d.append({"mouthDeclick", tr("Mouth De-click"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"sensitivity", tr("Sensitivity"), 60, 0, 100, 0.5, 0, ""},
                   {"width", tr("Max Click Width"), 2, 0.1, 5, 0.1, 1, " ms"},
                   {"clicksOnly", tr("Output Clicks Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"decrackle", tr("DeCrackle"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"crackleOnly", tr("Output Crackle Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"dehiss", tr("DeHiss"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"reduction", tr("Reduction"), 12, 0, 40, 0.5, 1, " dB"},
                   {"frequency", tr("Frequency"), 3000, 500, 16000, 10, 0, " Hz"},
                   {"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"hissOnly", tr("Output Hiss Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"windReduction", tr("Wind Noise Reduction"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"reduction", tr("Reduction"), 24, 0, 40, 0.5, 1, " dB"},
                   {"frequency", tr("Frequency"), 200, 40, 500, 1, 0, " Hz"},
                   {"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"removedOnly", tr("Output Wind Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"deplosive", tr("DePlosive"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"reduction", tr("Reduction"), 18, 0, 40, 0.5, 1, " dB"},
                   {"frequency", tr("Frequency"), 150, 40, 500, 1, 0, " Hz"},
                   {"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"removedOnly", tr("Output Plosives Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"debreath", tr("DeBreath"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"reduction", tr("Reduction"), 12, 0, 40, 0.5, 1, " dB"},
                   {"sensitivity", tr("Sensitivity"), 50, 0, 100, 0.5, 0, ""},
                   {"breathsOnly", tr("Output Breaths Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"dereverb", tr("DeReverb"), "Audio Effects/Noise Reduction/Restoration", false, false,
                  {{"amount", tr("Amount"), 40, 0, 100, 0.5, 0, " %"},
                   {"decay", tr("Room Reverb Time"), 1, 0.1, 8, 0.05, 2, " s"},
                   {"gain", tr("Output Gain"), 0, -12, 12, 0.1, 1, " dB"},
                   {"reverbOnly", tr("Output Reverb Only"), 0, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"octaver", tr("Octaver"), "Audio Effects/Modulation", false, false,
                  {{"sub1", tr("One Octave Down"), 70, 0, 200, 1, 0, " %"},
                   {"sub2", tr("Two Octaves Down"), 0, 0, 200, 1, 0, " %"},
                   {"up", tr("One Octave Up"), 0, 0, 200, 1, 0, " %"},
                   {"dry", tr("Dry"), 100, 0, 100, 1, 0, " %"},
                   {"tone", tr("Tone"), 800, 100, 5000, 10, 0, " Hz"}}, {}});
        d.append({"tapeStop", tr("Tape Stop"), "Audio Effects/Time and Pitch", false, false,
                  {{"speed", tr("Tape Speed"), 100, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"vocoder", tr("Vocoder"), "Audio Effects/Audacity", false, false,
                  {{"carrier", tr("Carrier"), 0, 0, 2, 1, 0, "", {tr("Sawtooth"), tr("Noise"), tr("Sidechain Track")}, false},
                   {"sidechain", tr("Sidechain"), 0, 0, 16, 1, 0, "", sidechainChoices(), false},
                   {"pitch", tr("Carrier Pitch"), 110, 20, 2000, 1, 1, " Hz"},
                   {"bands", tr("Bands"), 16, 4, 32, 1, 0, "", {}, false},
                   {"release", tr("Release"), 30, 1, 500, 1, 0, " ms"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"comb", tr("Comb Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"frequency", tr("Frequency"), 200, 20, 5000, 1, 1, " Hz"},
                   {"feedback", tr("Amount"), 70, -95, 95, 0.5, 1, " %"},
                   {"mode", tr("Mode"), 1, 0, 1, 1, 0, "", {tr("Feedforward"), tr("Feedback")}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"formantFilter", tr("Formant Filter"), "Audio Effects/Filter and EQ", false, false,
                  {{"vowel", tr("Vowel (A E I O U)"), 0, 0, 4, 0.01, 2, ""},
                   {"shift", tr("Formant Shift"), 0, -12, 12, 0.1, 1, " st"},
                   {"resonance", tr("Resonance"), 1, 0.25, 4, 0.05, 2, "×"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"phaseRotator", tr("Phase Rotator"), "Audio Effects/Filter and EQ", false, false,
                  {{"stages", tr("Stages"), 4, 0, 8, 1, 0, "", {}, false},
                   {"frequency", tr("Frequency"), 150, 20, 2000, 1, 0, " Hz"}}, {}});
        d.append({"voiceFilter", tr("Voice Filter"), "Audio Effects/Special", false, false,
                  {{"type", tr("Type"), 0, 0, 4, 1, 0, "", {tr("Telephone"), tr("AM Radio"), tr("Megaphone"), tr("Walkie-Talkie"), tr("Lo-Fi")}, false},
                   {"amount", tr("Amount"), 50, 0, 100, 0.5, 0, " %"},
                   {"noise", tr("Line Noise"), 0, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"tapeSaturation", tr("Tape Saturation"), "Audio Effects/Special", false, false,
                  {{"drive", tr("Drive"), 30, 0, 100, 0.5, 0, " %"},
                   {"warmth", tr("Warmth"), 40, 0, 100, 0.5, 0, " %"},
                   {"wowFlutter", tr("Wow and Flutter"), 0, 0, 100, 0.5, 0, " %"},
                   {"hiss", tr("Hiss"), 0, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"tubeSaturation", tr("Tube Saturation"), "Audio Effects/Special", false, false,
                  {{"drive", tr("Drive"), 30, 0, 100, 0.5, 0, " %"},
                   {"bias", tr("Bias (Even Harmonics)"), 40, 0, 100, 0.5, 0, " %"},
                   {"tone", tr("Tone"), 12000, 1000, 20000, 50, 0, " Hz"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"exciter", tr("Exciter"), "Audio Effects/Special", false, false,
                  {{"frequency", tr("Frequency"), 3000, 500, 15000, 10, 0, " Hz"},
                   {"drive", tr("Drive"), 50, 0, 100, 0.5, 0, " %"},
                   {"amount", tr("Amount"), 30, 0, 200, 0.5, 0, " %"},
                   {"mode", tr("Harmonics"), 0, 0, 2, 1, 0, "", {tr("Odd (tape)"), tr("Even (tube)"), tr("Both (warm)")}, false},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"haas", tr("Haas Widener"), "Audio Effects/Stereo Imagery", false, false,
                  {{"delay", tr("Delay"), 15, 0, 40, 0.1, 1, " ms"},
                   {"side", tr("Delayed Side"), 0, 0, 1, 1, 0, "", {tr("Right"), tr("Left")}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"monoSum", tr("Stereo to Mono"), "Audio Effects/Audacity", false, false,
                  {{"mode", tr("Mode"), 0, 0, 3, 1, 0, "", {tr("Sum"), tr("Left Only"), tr("Right Only"), tr("Phase-Aligned Sum")}, false}}, {}});
        d.append({"polarity", tr("Polarity (Phase Invert)"), "Audio Effects/Stereo Imagery", false, false,
                  {{"invertLeft", tr("Invert Left"), 0, 0, 1, 1, 0, "", {}, false},
                   {"invertRight", tr("Invert Right"), 1, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"phaseAlign", tr("Automatic Phase Correction"), "Audio Effects/Stereo Imagery", false, false,
                  {{"range", tr("Max Time Offset"), 2, 0.1, 5, 0.1, 1, " ms"},
                   {"polarity", tr("Auto Polarity"), 1, 0, 1, 1, 0, "", {}, false}}, {}});
        d.append({"midSide", tr("Mid/Side"), "Audio Effects/Stereo Imagery", false, false,
                  {{"mode", tr("Mode"), 2, 0, 2, 1, 0, "", {tr("Encode (L/R to M/S)"), tr("Decode (M/S to L/R)"), tr("Adjust Mid and Side")}, false},
                   {"midGain", tr("Mid Level"), 0, -60, 12, 0.1, 1, " dB"},
                   {"sideGain", tr("Side Level"), 0, -60, 12, 0.1, 1, " dB"}}, {}});
        d.append({"stereoRotation", tr("Stereo Rotation"), "Audio Effects/Stereo Imagery", false, false,
                  {{"angle", tr("Angle"), 0, -90, 90, 0.5, 1, "°"}}, {}});
        d.append({"vocalReduction", tr("Vocal Reduction and Isolation"), "Audio Effects/Audacity", false, false,
                  {{"action", tr("Action"), 0, 0, 3, 1, 0, "", {tr("Remove Vocals"), tr("Isolate Vocals"), tr("Remove Vocals to Mono"), tr("Remove Center Classic (Mono)")}, false},
                   {"strength", tr("Strength"), 2, 0.1, 50, 0.1, 1, ""},
                   {"lowCut", tr("Low Cut for Vocals"), 120, 0, 2000, 1, 0, " Hz"},
                   {"highCut", tr("High Cut for Vocals"), 9000, 500, 24000, 10, 0, " Hz"}}, {}});
        d.append({"chorusVoices", tr("Chorus"), "Audio Effects/Modulation", false, false,
                  {{"voices", tr("Voices"), 4, 1, 12, 1, 0, "", {}, false},
                   {"delayTime", tr("Delay Time"), 20, 1, 100, 0.5, 1, " ms"},
                   {"delayRate", tr("Delay Rate"), 0.3, 0.01, 10, 0.01, 2, " Hz"},
                   {"feedback", tr("Feedback"), 10, 0, 90, 0.5, 1, " %"},
                   {"spread", tr("Spread"), 40, 0, 200, 0.5, 1, " ms"},
                   {"depth", tr("Modulation Depth"), 30, 0, 100, 0.5, 1, " %"},
                   {"width", tr("Stereo Width"), 80, 0, 100, 0.5, 1, " %"},
                   {"dry", tr("Dry"), 80, 0, 100, 0.5, 1, " %"},
                   {"wet", tr("Wet"), 50, 0, 100, 0.5, 1, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"chorus", tr("Chorus/Flanger"), "Audio Effects/Modulation", false, false,
                  {{"mode", tr("Mode"), 0, 0, 1, 1, 0, "", {tr("Chorus"), tr("Flanger")}, false},
                   {"voices", tr("Voices"), 3, 1, 6, 1, 0, "", {}, false},
                   {"delay", tr("Delay"), 15, 1, 40, 0.5, 1, " ms"},
                   {"rate", tr("Speed"), 0.8, 0.05, 10, 0.05, 2, " Hz"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"depth", tr("Depth"), 50, 0, 100, 0.5, 0, " %"},
                   {"feedback", tr("Feedback"), 20, 0, 90, 0.5, 0, " %"},
                   {"spread", tr("Stereo Spread"), 80, 0, 100, 0.5, 0, " %"},
                   {"wave", tr("LFO Shape"), 0, 0, 1, 1, 0, "", {tr("Sine"), tr("Triangle")}, false},
                   {"mix", tr("Mix"), 50, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"ensemble", tr("Ensemble"), "Audio Effects/Modulation", false, false,
                  {{"rate", tr("Sweep Rate"), 0.6, 0.05, 5, 0.01, 2, " Hz"},
                   {"shimmerRate", tr("Shimmer Rate"), 6, 2, 12, 0.05, 2, " Hz"},
                   {"depth", tr("Depth"), 60, 0, 100, 0.5, 0, " %"},
                   {"spread", tr("Stereo Spread"), 100, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 60, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"rotary", tr("Rotary Speaker"), "Audio Effects/Modulation", false, false,
                  {{"speed", tr("Speed"), 0, 0, 2, 1, 0, "", {tr("Slow (Chorale)"), tr("Fast (Tremolo)"), tr("Brake")}, false},
                   {"horn", tr("Horn Level"), 80, 0, 100, 0.5, 0, " %"},
                   {"drum", tr("Drum Level"), 80, 0, 100, 0.5, 0, " %"},
                   {"spread", tr("Microphone Spread"), 120, 0, 180, 1, 0, " °"},
                   {"drive", tr("Drive"), 0, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"stereo", tr("Stereo Expander"), "Audio Effects/Stereo Imagery", false, false,
                  {{"width", tr("Stereo Width"), 100, 0, 300, 1, 0, " %"},
                   {"center", tr("Center Channel Pan"), 0, -100, 100, 0.5, 0, ""},
                   {"bassMono", tr("Bass Mono Below"), 0, 0, 500, 1, 0, " Hz", {}, false}}, {}});
        d.append({"distortion", tr("Distortion"), "Audio Effects/Special", false, false,
                  {{"type", tr("Distortion Type"), 2, 0, 10, 1, 0, "",
                    {tr("Hard Clipping"), tr("Soft Clipping"), tr("Soft Overdrive"), tr("Medium Overdrive"), tr("Hard Overdrive"),
                     tr("Cubic Curve (odd harmonics)"), tr("Even Harmonics"), tr("Expand and Compress"), tr("Leveller"),
                     tr("Rectifier Distortion"), tr("Hard Limiter 1413")}, false},
                   {"drive", tr("Drive / Parameter 1"), 30, 0, 100, 0.5, 0, " %"},
                   {"positive", tr("Positive Curve"), 100, 0, 100, 0.5, 0, " %"},
                   {"negative", tr("Negative Curve"), 100, 0, 100, 0.5, 0, " %"},
                   {"param2", tr("Parameter 2"), 50, 0, 100, 0.5, 0, " %"},
                   {"threshold", tr("Threshold"), -6, -100, 0, 0.5, 1, " dB"},
                   {"noiseFloor", tr("Noise Floor"), -70, -80, -20, 0.5, 1, " dB", {}, false},
                   {"repeats", tr("Repeat Processing"), 1, 1, 5, 1, 0, "", {}, false},
                   {"dcBlock", tr("DC Blocking Filter"), 0, 0, 1, 1, 0, "", {}, false},
                   {"oversample", tr("Oversampling"), 2, 0, 3, 1, 0, "", {tr("Off"), tr("2x"), tr("4x"), tr("8x")}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -24, 24, 0.1, 1, " dB"}}, {}});
        d.append({"bitCrusher", tr("Bit Crusher"), "Audio Effects/Special", false, false,
                  {{"bits", tr("Bit Depth"), 8, 1, 24, 0.1, 1, " bits"},
                   {"rate", tr("Sample Rate"), 11025, 100, 48000, 1, 0, " Hz"},
                   {"dither", tr("Dither"), 0, 0, 1, 1, 0, "", {}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"tremolo", tr("Tremolo"), "Audio Effects/Audacity", false, false,
                  {{"wave", tr("Waveform"), 0, 0, 4, 1, 0, "", {tr("Sine"), tr("Triangle"), tr("Sawtooth"), tr("Inverse Sawtooth"), tr("Square")}, false},
                   {"phase", tr("Starting Phase"), 0, 0, 360, 1, 0, " °"},
                   {"stereoPhase", tr("Stereo Phase"), 0, 0, 180, 1, 0, " °"},
                   {"wet", tr("Wet Level"), 40, 0, 100, 0.5, 0, " %"},
                   {"frequency", tr("Frequency"), 4, 0.1, 30, 0.05, 2, " Hz"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"}}, {}});
        d.append({"wahwah", tr("Wahwah"), "Audio Effects/Audacity", false, false,
                  {{"frequency", tr("LFO Frequency"), 1.5, 0.1, 4, 0.05, 2, " Hz"},
                   {"phase", tr("LFO Start Phase"), 0, 0, 360, 1, 0, " °"},
                   {"depth", tr("Depth"), 70, 0, 100, 0.5, 0, " %"},
                   {"resonance", tr("Resonance"), 2.5, 0.1, 10, 0.05, 2, ""},
                   {"offset", tr("Wah Frequency Offset"), 30, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), -6, -30, 30, 0.1, 1, " dB"}}, {}});
        d.append({"autoWah", tr("Auto-Wah"), "Audio Effects/Modulation", false, false,
                  {{"sensitivity", tr("Sensitivity"), 12, -12, 36, 0.5, 1, " dB"},
                   {"depth", tr("Depth"), 80, 0, 100, 0.5, 0, " %"},
                   {"resonance", tr("Resonance"), 3, 0.1, 10, 0.05, 2, ""},
                   {"offset", tr("Base Frequency"), 10, 0, 100, 0.5, 0, " %"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"},
                   {"output", tr("Output Gain"), 0, -30, 30, 0.1, 1, " dB"}}, {}});
        d.append({"vibrato", tr("Vibrato"), "Audio Effects/Modulation", false, false,
                  {{"frequency", tr("Rate"), 5, 0.1, 20, 0.05, 2, " Hz"},
                   {"depth", tr("Depth"), 30, 0, 200, 0.5, 0, " cents"},
                   {"phase", tr("Stereo Phase"), 0, 0, 180, 1, 0, " °"}}, {}});
        d.append({"autoPan", tr("Auto-Pan"), "Audio Effects/Stereo Imagery", false, false,
                  {{"wave", tr("Waveform"), 0, 0, 4, 1, 0, "", {tr("Sine"), tr("Triangle"), tr("Sawtooth"), tr("Inverse Sawtooth"), tr("Square")}, false},
                   {"frequency", tr("Rate"), 0.5, 0.01, 20, 0.01, 2, " Hz"},
                   {"depth", tr("Depth"), 80, 0, 100, 0.5, 0, " %"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"}}, {}});
        d.append({"ringModulator", tr("Ring Modulator"), "Audio Effects/Modulation", false, false,
                  {{"frequency", tr("Frequency"), 440, 1, 5000, 1, 0, " Hz"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"frequencyShifter", tr("Frequency Shifter"), "Audio Effects/Modulation", false, false,
                  {{"shift", tr("Shift"), 100, -5000, 5000, 0.5, 1, " Hz"},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        // Premiere's Obsolete Audio Effects, for projects that still use
        // them: each plays through its replacement (modernize()).
        d.append({"denoiser", tr("DeNoiser (Legacy)"), "Audio Effects/Obsolete", false, false,
                  {{"reduction", tr("Reduction"), -20, -40, 0, 0.5, 1, " dB"},
                   {"offset", tr("Offset"), 0, -10, 10, 0.5, 1, " dB"}}, {}});
        d.append({"reverbLegacy", tr("Reverb (Legacy)"), "Audio Effects/Obsolete", false, false,
                  {{"size", tr("Size"), 50, 0, 100, 0.5, 1, " %"},
                   {"absorption", tr("Absorption"), 50, 0, 100, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 25, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"pitchShifterLegacy", tr("PitchShifter (Legacy)"), "Audio Effects/Obsolete", false, false,
                  {{"pitch", tr("Pitch"), 0, -12, 12, 1, 0, " semitones"},
                   {"fineTune", tr("Fine Tune"), 0, -50, 50, 1, 0, " cents"}}, {}});
        d.append({"dynamicsLegacy", tr("Dynamics (Legacy)"), "Audio Effects/Obsolete", false, false,
                  {{"threshold", tr("Compressor Threshold"), -20, -60, 0, 0.5, 1, " dB"},
                   {"ratio", tr("Ratio"), 4, 1, 30, 0.1, 1, ":1"},
                   {"attack", tr("Attack"), 10, 0.1, 100, 0.1, 1, " ms"},
                   {"release", tr("Release"), 100, 10, 1000, 1, 0, " ms"},
                   {"makeup", tr("Make-up Gain"), 0, 0, 30, 0.5, 1, " dB"}}, {}});
        d.append({"pitchCorrect", tr("Pitch Correction"), "Audio Effects/Time and Pitch", false, false,
                  {{"key", tr("Key"), 0, 0, 11, 1, 0, "", {"C", "C♯/D♭", "D", "D♯/E♭", "E", "F", "F♯/G♭", "G", "G♯/A♭", "A", "A♯/B♭", "B"}, false},
                   {"scale", tr("Scale"), 0, 0, 5, 1, 0, "", {tr("Chromatic"), tr("Major"), tr("Minor"), tr("Major Pentatonic"), tr("Minor Pentatonic"), tr("Blues")}, false},
                   {"speed", tr("Retune Speed"), 40, 0, 400, 1, 0, " ms"},
                   {"amount", tr("Amount"), 100, 0, 100, 1, 0, " %"},
                   {"reference", tr("Reference A4"), 440, 400, 480, 0.1, 1, " Hz", {}, false},
                   {"formant", tr("Preserve Formants"), 0, 0, 1, 1, 0, "", {}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 1, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"formantShift", tr("Formant Shifter"), "Audio Effects/Time and Pitch", false, false,
                  {{"shift", tr("Formant Shift"), 0, -12, 12, 0.1, 1, " st"},
                   {"mix", tr("Mix"), 100, 0, 100, 1, 0, " %"},
                   {"output", tr("Output Gain"), 0, -20, 20, 0.1, 1, " dB"}}, {}});
        d.append({"pitch", tr("Pitch Shifter"), "Audio Effects/Time and Pitch", false, false,
                  {{"semitones", tr("Semitones"), 0, -24, 24, 1, 0, ""},
                   {"cents", tr("Cents"), 0, -100, 100, 1, 0, ""},
                   {"formant", tr("Preserve Formants"), 0, 0, 1, 1, 0, "", {}, false},
                   {"precision", tr("Precision"), 1, 0, 2, 1, 0, "", {tr("Low Latency"), tr("Normal"), tr("High Quality")}, false},
                   {"mix", tr("Mix"), 100, 0, 100, 0.5, 0, " %"}}, {}});
        d.append({"stereoDelay", tr("Stereo Delay"), "Audio Effects/Delay and Echo", false, false,
                  {{"leftTime", tr("Left Delay"), 250, 1, 2000, 1, 0, " ms"},
                   {"rightTime", tr("Right Delay"), 375, 1, 2000, 1, 0, " ms"},
                   {"leftSync", tr("Left Sync"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"rightSync", tr("Right Sync"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"feedback", tr("Feedback"), 30, 0, 95, 0.5, 1, " %"},
                   {"crossFeedback", tr("Cross Feedback"), 0, 0, 95, 0.5, 1, " %"},
                   {"lowCut", tr("Low Cut"), 20, 10, 2000, 1, 0, " Hz"},
                   {"highCut", tr("High Cut"), 20000, 500, 20000, 10, 0, " Hz"},
                   {"mix", tr("Mix"), 30, 0, 100, 0.5, 1, " %"}}, {}});
        d.append({"delay", tr("Delay"), "Audio Effects/Delay and Echo", false, false,
                  {{"time", tr("Delay"), 250, 1, 2000, 1, 0, " ms"},
                   {"sync", tr("Sync to Tempo"), 0, 0, 12, 1, 0, "", noteChoices(), false},
                   {"bpm", tr("Tempo"), 120, 20, 300, 0.1, 1, " BPM"},
                   {"duck", tr("Ducking"), 0, 0, 30, 0.5, 1, " dB"},
                   {"feedback", tr("Feedback"), 30, 0, 95, 0.5, 1, " %"},
                   {"mix", tr("Mix"), 30, 0, 100, 0.5, 1, " %"},
                   {"pingPong", tr("Ping-Pong"), 0, 0, 1, 1, 0, "", {}, false},
                   {"lowCut", tr("Feedback Low Cut"), 20, 10, 2000, 1, 0, " Hz"},
                   {"highCut", tr("Feedback High Cut"), 20000, 500, 20000, 10, 0, " Hz"}}, {}});
        // Behaviors (behaviors.cpp): keyframe-free animation blocks.
        d += behaviors::definitions();
        d += typewriterfx::effectDefs();
        // Layout (compositor.cpp): Spacer lays a graphic's text and shape
        // layers out in a row or column with even gaps; Auto Align puts
        // the clip's content (a graphic's layers, or the picture) at a
        // corner, an edge or the center of the frame, a margin in.
        d.append({"spacer", tr("Spacer"), "Video Effects/Transform", true, false,
                  {{"direction", tr("Direction"), 0, 0, 1, 1, 0, "", {tr("Vertical"), tr("Horizontal")}, false},
                   {"gap", tr("Spacing"), 24, -2000, 2000, 1, 0, " px"},
                   {"align", tr("Align"), 1, 0, 2, 1, 0, "", {tr("Start"), tr("Center"), tr("End")}, false}}, {}});
        d.append({"autoAlign", tr("Auto Align"), "Video Effects/Transform", true, false,
                  {{"position", tr("Position"), 7, 0, 8, 1, 0, "",
                    {tr("Top Left"), tr("Top"), tr("Top Right"), tr("Left"), tr("Center"), tr("Right"), tr("Bottom Left"),
                     tr("Bottom"), tr("Bottom Right")}, false},
                   {"marginX", tr("Horizontal Margin"), 5, 0, 50, 0.1, 1, " %"},
                   {"marginY", tr("Vertical Margin"), 8, 0, 50, 0.1, 1, " %"},
                   {"axis", tr("Align"), 0, 0, 2, 1, 0, "", {tr("Both"), tr("Horizontally"), tr("Vertically")}, false}}, {}});
        d += expressions::controlDefinitions();
        // Remove Background and the other matte tools (bgremove.cpp).
        d += bgremove::effectDefs();
        d += generators::effectDefs();
        // The modern effects (fx_modern.cpp), and the ones they replace:
        // kept for old projects, as in Premiere 26 and 27, in a Legacy
        // folder and each named "(Legacy)".
        d += modernfx::effectDefs();
        {
            static const QSet<QString> legacy{"channelBlur", "compoundBlur", "sharpen", "magnify", "mosaic", "posterize",
                                              "strobeLight", "emboss", "bevelAlpha", "lensFlare", "ramp", "lightning"};
            // Premiere 26's Color Correction folder.
            static const QSet<QString> colorCorrection{"ascCdl", "alphaAdjust", "bw", "brightness", "channelMixer", "colorPass",
                                                       "colorReplace", "gamma", "gradientTint", "hueSaturation", "invert",
                                                       "levels", "lumetri", "procAmp", "tint", "videoLimiter", "vignette"};
            for (EffectDef &def : d)
                if (colorCorrection.contains(def.type))
                    def.category = QStringLiteral("Video Effects/Color Correction");
            for (EffectDef &def : d)
                if (legacy.contains(def.type)) {
                    def.name = tr("%1 (Legacy)").arg(def.name);
                    def.category = QStringLiteral("Video Effects/Legacy");
                }
        }
        // Masks on the effects that run as passes of their own (and the
        // blurs, which run as one when masked) and on the color effects:
        // the effect changes the picture only inside the mask, as in
        // Premiere. The color effects grade as one, so the first masked
        // one's mask holds the whole grade.
        for (EffectDef &def : d) {
            if (!layerfx::handles(def.type) && !stylize::handles(def.type) && !masksAsStyle(def.type) && def.type != "blur"
                && def.type != "fastBlur" && !gradesColor(def.type))
                continue;
            // Puppet redraws the picture through its mesh: there is no
            // "outside the mask" left to keep.
            if (puppet::handles(def.type))
                continue;
            if (std::any_of(def.params.begin(), def.params.end(), [](const ParamDef &p) { return p.key == "maskShape"; }))
                continue;
            def.params += QVector<ParamDef>{
                {"maskShape", tr("Mask"), 0, 0, 4, 1, 0, "", {tr("None"), tr("Ellipse"), tr("Rectangle"), tr("4-Point Polygon"), tr("Free Draw Bezier")}, false},
                {"maskX", tr("Mask Center X"), 50, -100, 200, 0.2, 1, " %"},
                {"maskY", tr("Mask Center Y"), 50, -100, 200, 0.2, 1, " %"},
                {"maskWidth", tr("Mask Width"), 50, 0, 300, 0.2, 1, " %"},
                {"maskHeight", tr("Mask Height"), 50, 0, 300, 0.2, 1, " %"},
                {"maskRotation", tr("Mask Rotation"), 0, -36000, 36000, 0.5, 1, "°"},
                {"maskFeather", tr("Mask Feather"), 10, 0, 1000, 0.5, 1, ""},
                {"maskOpacity", tr("Mask Opacity"), 100, 0, 100, 0.5, 1, " %"},
                {"maskExpansion", tr("Mask Expansion"), 0, -1000, 1000, 0.5, 1, ""},
                {"maskInvert", tr("Inverted"), 0, 0, 1, 1, 0, "", {}, false}};
            def.strings.append({"maskPoints", tr("Mask Points"), "", "hidden"});
        }
        // Masks (2) to (4): the same rows under their numbered keys, and a
        // name for each (Rename on the mask's heading).
        for (EffectDef &def : d) {
            if (def.type == "colorMask")
                continue;
            static const QStringList keys{"maskShape", "maskX", "maskY", "maskWidth", "maskHeight", "maskRotation",
                                          "maskFeather", "maskOpacity", "maskExpansion", "maskInvert", "maskRoundness", "maskBlend"};
            // Premiere 26's mask rows every mask has: Rounded Corners (on
            // rectangle and pen masks) and Mask Blend Mode, how a mask
            // joins the masks above it.
            if (std::any_of(def.params.begin(), def.params.end(), [](const ParamDef &p) { return p.key == QLatin1String("maskShape"); })
                && std::none_of(def.params.begin(), def.params.end(), [](const ParamDef &p) { return p.key == QLatin1String("maskBlend"); }))
                def.params += QVector<ParamDef>{
                    {"maskRoundness", tr("Rounded Corners"), 0, 0, 1000, 0.5, 1, ""},
                    {"maskBlend", tr("Mask Blend Mode"), 0, 0, 3, 1, 0, "", {tr("Add"), tr("Subtract"), tr("Intersect"), tr("Difference")}, false}};
            QVector<ParamDef> more;
            for (const ParamDef &p : def.params)
                if (keys.contains(p.key))
                    more.append(p);
            if (std::none_of(more.begin(), more.end(), [](const ParamDef &p) { return p.key == QLatin1String("maskShape"); }))
                continue;
            if (more.isEmpty())
                continue;
            for (int slot = 2; slot <= kMaxMasks; ++slot)
                for (ParamDef p : more) {
                    p.key = maskKey(slot, QLatin1StringView(p.key.toLatin1().mid(4)));
                    def.params.append(p);
                }
            def.strings.append({"maskName", tr("Mask Name"), "", "hidden"});
            for (int slot = 2; slot <= kMaxMasks; ++slot) {
                def.strings.append({maskKey(slot, QLatin1String("Points")), tr("Mask Points"), "", "hidden"});
                def.strings.append({maskKey(slot, QLatin1String("Name")), tr("Mask Name"), "", "hidden"});
            }
        }
        // A graphic layer's own name (Rename Layer in Properties and
        // Graphics Studio); empty shows its text or shape kind.
        for (EffectDef &def : d)
            if (def.layer)
                def.strings.append({"layerName", tr("Layer Name"), "", "hidden"});
        for (EffectDef &def : d)
            addAudioRouting(def);
        return d;
    }();
    return list;
}

namespace {
struct ParamMap {
    const char *from, *to;
    double scale, offset;
};
struct Obsolete {
    const char *from, *to;
    QVector<ParamMap> params;
};
const QVector<Obsolete> &obsoleteAudio()
{
    static const QVector<Obsolete> list{
        {"denoiser", "denoise", {{"reduction", "amount", -2.5, 0}}},
        {"reverbLegacy", "reverb", {{"size", "roomSize", 1, 0}, {"absorption", "damping", 1, 0}, {"mix", "mix", 1, 0}}},
        {"pitchShifterLegacy", "pitch", {{"pitch", "semitones", 1, 0}, {"fineTune", "cents", 1, 0}}},
        {"dynamicsLegacy", "compressor", {{"threshold", "threshold", 1, 0}, {"ratio", "ratio", 1, 0}, {"attack", "attack", 1, 0},
                                           {"release", "release", 1, 0}, {"makeup", "makeup", 1, 0}}},
    };
    return list;
}
}

QString missingName(const QString &stored)
{
    // An OpenFX plug-in that isn't loaded: the last part of its
    // reverse-domain identifier ("ofx:com.maker.GlowPro" -> "Glow Pro").
    const bool plugin = stored.startsWith(QLatin1String("ofx:"));
    const QString type = plugin ? stored.mid(stored.lastIndexOf('.') + 1).remove(QLatin1String("ofx:")) : stored;
    QString words;
    for (int i = 0; i < type.size(); ++i) {
        const QChar c = type.at(i);
        if (c == '_' || c == '-' || c == '.') {
            words += ' ';
            continue;
        }
        if (i > 0 && c.isUpper() && !type.at(i - 1).isUpper() && !words.endsWith(' '))
            words += ' ';
        words += i == 0 || words.endsWith(' ') ? c.toUpper() : c;
    }
    words = words.simplified();
    if (words.isEmpty())
        words = QCoreApplication::translate("Effects", "Unknown Effect");
    if (plugin)
        return QCoreApplication::translate("Effects", "%1 (plug-in off, will not render)").arg(words);
    return QCoreApplication::translate("Effects", "%1 (will not render)").arg(words);
}

bool isObsoleteAudio(const QString &type)
{
    for (const Obsolete &o : obsoleteAudio())
        if (type == QLatin1String(o.from))
            return true;
    return false;
}

bool modernize(const Effect &effect, Effect *modern)
{
    for (const Obsolete &o : obsoleteAudio()) {
        if (effect.type != QLatin1String(o.from))
            continue;
        Effect out = make(o.to);
        out.enabled = effect.enabled;
        const EffectDef *def = find(o.to);
        for (const ParamMap &m : o.params) {
            if (!effect.params.contains(m.from))
                continue;
            double low = -1e9, high = 1e9;
            if (def)
                for (const ParamDef &p : def->params)
                    if (p.key == QLatin1String(m.to)) {
                        low = p.min;
                        high = p.max;
                    }
            Param param = effect.params.value(m.from);
            param.value = std::clamp(param.value * m.scale + m.offset, low, high);
            for (Keyframe &key : param.keys)
                key.value = std::clamp(key.value * m.scale + m.offset, low, high);
            out.params[m.to] = param;
        }
        if (modern)
            *modern = out;
        return true;
    }
    return false;
}

bool isLayer(const QString &type)
{
    const EffectDef *def = find(type);
    return def && def->layer;
}

QString maskKey(int slot, QLatin1StringView suffix)
{
    return slot <= 1 ? QLatin1String("mask") + suffix : QLatin1String("mask") + QString::number(slot) + suffix;
}

QString formatShapeKeys(const QVector<QPair<double, QString>> &keys)
{
    QStringList parts;
    for (const auto &[time, points] : keys)
        parts << QString::number(time, 'g', 10) + '=' + points;
    return parts.join('|');
}

QVector<QPair<double, QString>> parseShapeKeys(const QString &text)
{
    QVector<QPair<double, QString>> keys;
    for (const QStringView part : QStringView(text).split(u'|', Qt::SkipEmptyParts)) {
        const qsizetype at = part.indexOf(u'=');
        bool ok = false;
        const double time = at > 0 ? part.left(at).toDouble(&ok) : 0;
        if (ok)
            keys.append({time, part.mid(at + 1).toString()});
    }
    std::sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    return keys;
}

namespace {

// A shape-key text indexed: each key's time and where its points sit, so a
// read parses only the two keys around it (a tracked clip has a key on
// every frame, megabytes of text).
struct ShapeIndex {
    QString text;
    QVector<double> times;
    QVector<QPair<qsizetype, qsizetype>> spans; // offset, length of the points
    // The keys parsed so far (a few: the frames being drawn).
    struct Parsed { int key; QVector<QPointF> points, handles; };
    QList<Parsed> parsed;
};

ShapeIndex indexShapes(const QString &text)
{
    ShapeIndex index;
    index.text = text;
    const QStringView all(text);
    QVector<std::tuple<double, qsizetype, qsizetype>> keys;
    qsizetype from = 0;
    while (from < all.size()) {
        qsizetype end = all.indexOf(u'|', from);
        if (end < 0)
            end = all.size();
        const QStringView part = all.mid(from, end - from);
        const qsizetype at = part.indexOf(u'=');
        bool ok = false;
        const double t = at > 0 ? part.left(at).toDouble(&ok) : 0;
        if (ok)
            keys.append({t, from + at + 1, part.size() - at - 1});
        from = end + 1;
    }
    std::stable_sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return std::get<0>(a) < std::get<0>(b); });
    for (const auto &[t, offset, length] : keys) {
        index.times.append(t);
        index.spans.append({offset, length});
    }
    return index;
}

const ShapeIndex::Parsed &shapeKey(ShapeIndex &index, int key)
{
    for (const ShapeIndex::Parsed &p : index.parsed)
        if (p.key == key)
            return p;
    const QString pts = index.text.mid(index.spans[key].first, index.spans[key].second);
    index.parsed.prepend({key, maskshape::parsePoints(pts), maskshape::parseHandles(pts)});
    if (index.parsed.size() > 6)
        index.parsed.removeLast();
    return index.parsed.front();
}

}

QVector<double> shapeKeyTimes(const QString &text)
{
    return text.isEmpty() ? QVector<double>() : indexShapes(text).times;
}

void maskShapeAt(const Effect &effect, int slot, double time, QVector<QPointF> *points, QVector<QPointF> *handles)
{
    const QString keysText = effect.strings.value(maskKey(slot, QLatin1String("Shapes"))).toString();
    if (!keysText.isEmpty()) {
        // Indexed once per text (a mask is read on every frame drawn); the
        // last few kept per thread, found by the text: the same shared
        // string by its data pointer, else compared.
        thread_local QList<ShapeIndex> recent;
        auto hit = std::find_if(recent.begin(), recent.end(), [&](const ShapeIndex &p) {
            return p.text.size() == keysText.size() && (p.text.constData() == keysText.constData() || p.text == keysText);
        });
        if (hit == recent.end()) {
            recent.prepend(indexShapes(keysText));
            if (recent.size() > 8)
                recent.removeLast();
            hit = recent.begin();
        }
        ShapeIndex &index = *hit;
        if (!index.times.isEmpty()) {
            // The key at or before `time` (the first before the first).
            const auto after = std::upper_bound(index.times.cbegin(), index.times.cend(), time);
            const int b = int(after - index.times.cbegin());
            const int a = std::max(0, b - 1);
            const ShapeIndex::Parsed &first = shapeKey(index, a);
            if (b > 0 && b < index.times.size() && index.times[b] > index.times[a]) {
                // Copied: parsing the second may push the first out.
                const QVector<QPointF> ap = first.points, ah = first.handles;
                const ShapeIndex::Parsed &second = shapeKey(index, b);
                if (second.points.size() == ap.size() && second.handles.size() == ah.size()) {
                    const double f = (time - index.times[a]) / (index.times[b] - index.times[a]);
                    points->resize(ap.size());
                    for (int i = 0; i < ap.size(); ++i)
                        (*points)[i] = ap[i] + (second.points[i] - ap[i]) * f;
                    if (handles) {
                        handles->resize(ah.size());
                        for (int i = 0; i < ah.size(); ++i)
                            (*handles)[i] = ah[i] + (second.handles[i] - ah[i]) * f;
                    }
                    return;
                }
                *points = ap;
                if (handles)
                    *handles = ah;
                return;
            }
            *points = first.points;
            if (handles)
                *handles = first.handles;
            return;
        }
    }
    // No keys: the one shape, parsed once per text.
    struct Plain { QString text; QVector<QPointF> points, handles; };
    thread_local QList<Plain> plain;
    const QString text = effect.strings.value(maskKey(slot, QLatin1String("Points"))).toString();
    auto hit = std::find_if(plain.begin(), plain.end(), [&](const Plain &p) {
        return p.text.size() == text.size() && (p.text.constData() == text.constData() || p.text == text);
    });
    if (hit == plain.end()) {
        plain.prepend({text, maskshape::parsePoints(text), maskshape::parseHandles(text)});
        if (plain.size() > 16)
            plain.removeLast();
        hit = plain.begin();
    }
    *points = hit->points;
    if (handles)
        *handles = hit->handles;
}

void setMaskShape(Effect &effect, int slot, double time, const QString &points)
{
    effect.strings[maskKey(slot, QLatin1String("Points"))] = points;
    const QString key = maskKey(slot, QLatin1String("Shapes"));
    const QString text = effect.strings.value(key).toString();
    if (text.isEmpty())
        return;
    // The key at `time` replaced in place (or a new one put in order):
    // the rest of the text, megabytes on a tracked clip, is copied as is.
    const ShapeIndex index = indexShapes(text);
    const auto at = std::lower_bound(index.times.cbegin(), index.times.cend(), time - 1e-6);
    const int i = int(at - index.times.cbegin());
    QString out;
    if (i < index.times.size() && std::abs(index.times[i] - time) < 1e-6) {
        out = text.left(index.spans[i].first) + points + QStringView(text).mid(index.spans[i].first + index.spans[i].second);
    } else {
        QVector<QPair<double, QString>> keys = parseShapeKeys(text);
        keys.append({time, points});
        std::sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        out = formatShapeKeys(keys);
    }
    effect.strings[key] = out;
}

bool hasMask(const Effect &effect, double time)
{
    // The keys made once (this runs per effect per frame).
    static const QVector<QString> shapeKeys = [] {
        QVector<QString> keys;
        for (int slot = 1; slot <= kMaxMasks; ++slot)
            keys.append(maskKey(slot, QLatin1String("Shape")));
        return keys;
    }();
    if (effect.param(shapeKeys[0], time) >= 1)
        return true;
    // The other masks are stored only once made, so most effects skip the
    // definition's defaults here.
    for (int slot = 2; slot <= kMaxMasks; ++slot)
        if (const QString &key = shapeKeys[slot - 1]; effect.params.contains(key) && effect.param(key, time) >= 1)
            return true;
    return false;
}

bool masksAsStyle(const QString &type)
{
    static const QSet<QString> types{"sharpen", "unsharpMask", "mosaic", "noise", "vignette", "directionalBlur", "mirror"};
    return types.contains(type);
}

bool gradesColor(const QString &type)
{
    static const QStringList simple{"brightness", "bw", "gamma", "invert", "tint"};
    return lumetri::isColorEffect(type) || simple.contains(type);
}

QString colorAwareness(const QString &type, QString *note)
{
    const EffectDef *def = find(type);
    if (!def || !def->video || def->intrinsic || def->layer || type == QLatin1String("masks"))
        return {};
    // Matches compositor gradePixel() and shaders/fx.frag: only Lumetri's
    // Exposure scales linear light; everything else is display-referred.
    if (type == QLatin1String("lumetri")) {
        if (note)
            *note = QObject::tr("Exposure works in linear light; the other controls on display values");
        return QStringLiteral("partial");
    }
    if (note)
        *note = QString();
    return QStringLiteral("none");
}

QVector<int> adjustmentMasks(const QVector<Effect> &list, int index)
{
    QVector<int> out;
    const auto operation = [](const Effect &e) { return e.type == QLatin1String("colorMode") || e.type == QLatin1String("colorStyle"); };
    if (index < 0 || index >= list.size() || !operation(list[index]))
        return out;
    for (int i = index + 1; i < list.size() && !operation(list[i]); ++i)
        if (list[i].type == QLatin1String("colorMask"))
            out.append(i);
    return out;
}

const EffectDef *find(const QString &type)
{
    return findIndex()->value(type, nullptr);
}

Effect make(const QString &type)
{
    Effect effect;
    effect.type = type;
    if (const EffectDef *def = find(type)) {
        for (const ParamDef &p : def->params)
            effect.params.insert(p.key, Param{p.defaultValue, {}});
        for (const StringDef &s : def->strings)
            effect.strings.insert(s.key, s.defaultValue);
    }
    // Preferences > Graphics > Default font for new text.
    if (type == "text" && !graphicsOptions().defaultFont.isEmpty())
        effect.strings.insert("font", graphicsOptions().defaultFont);
    return effect;
}

namespace {
QMutex &graphicsMutex()
{
    static QMutex mutex;
    return mutex;
}
GraphicsOptions &graphicsStorage()
{
    static GraphicsOptions options;
    return options;
}
std::atomic<int> g_graphicsGeneration{0};
}

GraphicsOptions graphicsOptions()
{
    QMutexLocker lock(&graphicsMutex());
    return graphicsStorage();
}

void setGraphicsOptions(const GraphicsOptions &options)
{
    {
        QMutexLocker lock(&graphicsMutex());
        graphicsStorage() = options;
    }
    ++g_graphicsGeneration;
}

int graphicsGeneration() { return g_graphicsGeneration.load(); }

QString shapeText(const QString &text)
{
    const GraphicsOptions &o = graphicsOptions();
    if (!o.smartQuotes && !o.hindiDigits)
        return text;
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        // A quote opens after a space, a line break or an opening bracket.
        const bool opening = i == 0 || text[i - 1].isSpace() || QStringLiteral("([{").contains(text[i - 1]);
        if (o.smartQuotes && c == '"')
            out += opening ? QChar(0x201C) : QChar(0x201D);
        else if (o.smartQuotes && c == '\'')
            out += opening ? QChar(0x2018) : QChar(0x2019);
        else if (o.hindiDigits && c >= '0' && c <= '9')
            out += QChar(0x0660 + (c.unicode() - '0'));
        else
            out += c;
    }
    return out;
}

// Names other editors use for the same effect, so the Effects panel search finds
// them: mostly Audacity's menu names, a few common synonyms.
QStringList searchAliases(const QString &type)
{
    static const QHash<QString, QStringList> table = {
        // Audition's and Audacity's names for what is here under another.
        {"leveler", {"Speech Volume Leveler"}},
        {"dehiss", {"Hiss Reduction"}},
        {"doppler", {"Doppler Shifter"}},
        {"scientificFilter", {"Classic Filters"}},
        {"shelf", {"Low Shelf", "High Shelf", "Bass Shelf", "Treble Shelf"}},
        {"graphicPhase", {"Phase Shifter"}},
        {"fullReverb", {"Hall", "Room"}},
        {"chorusVoices", {"Multi-voice Chorus"}},
        {"gain", {"Normalize", "Volume"}},
        {"compressor", {"Compressor"}},
        {"singleBand", {"Compressor"}},
        {"limiter", {"Limiter"}},
        {"loudnessMaximizer", {"Limiter", "Loudness Normalization"}},
        {"noiseGate", {"Gate"}},
        {"denoise", {"Noise Reduction", "Noise Removal"}},
        {"noiseReduction", {"Noise Removal", "Denoise"}},
        {"adaptiveNoise", {"Noise Reduction"}},
        {"declick", {"Click Removal", "Repair", "DeClicker", "Click/Pop Eliminator"}},
        {"mouthDeclick", {"Click Removal", "DeClicker"}},
        {"decrackle", {"Click Removal"}},
        {"dehummer", {"Hum Removal", "Notch Filter"}},
        {"clipper", {"Clip Fix", "Hard Clip"}},
        {"distortion", {"Overdrive", "Fuzz"}},
        {"pitch", {"Change Pitch"}},
        {"pitchCorrect", {"Auto-Tune", "Pitch Correction", "Automatic Pitch Correction"}},
        {"formantShift", {"Change Pitch"}},
        {"filterCurve", {"Draw Curve", "Equalization"}},
        {"graphicEq10", {"Graphic EQ", "Equalization"}},
        {"graphicEq20", {"Graphic EQ", "Equalization"}},
        {"graphicEq30", {"Graphic EQ", "Equalization"}},
        {"parametricEq", {"Equalization", "EQ"}},
        {"highpass", {"High-Pass Filter", "Low Cut"}},
        {"lowpass", {"Low-Pass Filter", "High Cut"}},
        {"bassTreble", {"Bass Boost", "Tone"}},
        {"audioInvert", {"Phase Invert", "Polarity"}},
        {"polarity", {"Invert"}},
        {"monoSum", {"Mono", "Mix Stereo Down"}},
        {"vocalReduction", {"Karaoke", "Vocal Remover", "Center Channel", "Center Channel Extractor"}},
        {"audacityReverb", {"Freeverb"}},
        {"audioEcho", {"Repeat", "Delay"}},
        {"multitapDelay", {"Echo"}},
        {"wahwah", {"Wah-Wah"}},
        {"tremolo", {"Amplitude Modulation"}},
        {"stereo", {"Stereo Widener", "Width"}},
        {"autoDuck", {"Ducking", "Sidechain"}},
        {"multiband", {"Multiband"}},
        {"tapeStop", {"Slow Down"}},
        {"bitCrusher", {"Lo-fi", "Decimator"}},
        {"vocoder", {"Robot"}},
        // Video: the words people search for (Premiere 27's synonyms).
        {"blur", {"Soften", "Defocus", "Gaussian"}},
        {"fastBlur", {"Soften"}},
        {"bokehBlur", {"Defocus", "Lens Blur", "Depth of Field", "Iris"}},
        {"cameraBlur", {"Defocus", "Lens Blur"}},
        {"focusBlur", {"Depth of Field", "Tilt Shift", "Miniature", "Vignette Blur"}},
        {"radialBlur", {"Spin Blur", "Rotation Blur"}},
        {"zoomBlur", {"Motion Blur", "Speed", "Radial"}},
        {"directionalBlur", {"Motion Blur", "Streak"}},
        {"compoundBlurModern", {"Depth Map", "Variable Blur"}},
        {"channelBlurModern", {"Color Blur", "RGB Blur"}},
        {"sharpenModern", {"Detail", "Crisp", "Clarity", "Unsharp"}},
        {"unsharpMask", {"Sharpen", "Detail"}},
        {"lumetri", {"Grade", "Color Grading", "LUT", "Look", "Color Correction"}},
        {"hueSaturation", {"Colorize", "Hue", "Saturation", "Desaturate", "Vibrance"}},
        {"channelMixer", {"Channel Mixer", "Channel Mix", "Swap Channels"}},
        {"gradientTint", {"Gradient Map", "Duotone", "Color Overlay"}},
        {"bw", {"Grayscale", "Greyscale", "Monochrome", "Desaturate"}},
        {"tint", {"Monochrome", "Sepia", "Duotone"}},
        {"invert", {"Negative"}},
        {"brightness", {"Exposure", "Contrast"}},
        {"fill", {"Solid", "Color Overlay", "Silhouette"}},
        {"gradient", {"Ramp", "Gradient Fill", "Background"}},
        {"fourColorGradient", {"Gradient", "Background"}},
        {"rgbSplit", {"Chromatic Aberration", "Glitch", "Color Fringe", "Anaglyph"}},
        {"glow", {"Bloom", "Halo"}},
        {"wonderGlow", {"Bloom", "Halo", "Dreamy"}},
        {"echoGlow", {"Trail", "Bloom"}},
        {"edgeGlow", {"Neon", "Outline Glow"}},
        {"glint", {"Sparkle", "Star", "Twinkle", "Cross Screen"}},
        {"lensFlareModern", {"Sun", "Flare", "Anamorphic"}},
        {"lightLeaks", {"Film Burn", "Light Leak", "Vintage"}},
        {"volumetricRays", {"God Rays", "Light Rays", "Sunbeams"}},
        {"longShadow", {"Shadow", "Flat Shadow"}},
        {"dropShadow", {"Shadow"}},
        {"stroke", {"Outline", "Border", "Edge"}},
        {"roundedCrop", {"Rounded Corners", "Corner Radius", "Crop"}},
        {"crop", {"Trim", "Letterbox"}},
        {"rotate3D", {"Flip", "Perspective", "Tilt", "3D"}},
        {"basic3D", {"Perspective", "Tilt", "3D"}},
        {"motionTile", {"Repeat", "Tile", "Clone", "Clone To Transform"}},
        {"behaviorCameraShake", {"Handheld", "Shake", "Wobble", "Earthquake"}},
        {"behaviorWiggle", {"Shake", "Jiggle", "Random Motion"}},
        {"behaviorSpin", {"Rotate", "Turn"}},
        {"behaviorGrow", {"Scale Up", "Zoom In", "Pop"}},
        {"behaviorShrink", {"Scale Down", "Zoom Out"}},
        {"behaviorMove", {"Slide", "Position"}},
        {"mosaicModern", {"Pixelate", "Censor", "Blur Face", "Hexagon"}},
        {"posterizeModern", {"Cartoon", "Flat Color", "Banding"}},
        {"strobeLightModern", {"Flash", "Flicker", "Blink"}},
        {"embossModern", {"Relief", "Texture"}},
        {"bevelEmboss", {"Bevel", "3D Text", "Relief"}},
        {"bevelAlphaModern", {"Bevel", "Edge"}},
        {"magnifyModern", {"Zoom", "Loupe", "Lens"}},
        {"warpStabilizer", {"Stabilize", "Shaky"}},
        {"pixelMotionBlur", {"Motion Blur", "Shutter", "Optical Flow", "Cinematic", "RSMB"}},
        {"ultraKey", {"Green Screen", "Chroma Key", "Blue Screen", "Keying"}},
        {"vignette", {"Darken Edges"}},
        {"crossDissolve", {"Fade", "Mix", "Blend"}},
        {"dipBlack", {"Fade to Black", "Fade Out", "Fade In"}},
        {"dipWhite", {"Flash", "Fade to White"}},
        {"morphCut", {"Jump Cut", "Smooth Cut"}},
        {"whipModern", {"Swish", "Whip Pan"}},
        {"glitch", {"Digital", "Distort"}},
        {"vhsDamage", {"Retro", "Tape", "VHS"}},
    };
    return table.value(type);
}

bool accelerated(const QString &type)
{
    static const QSet<QString> cpuDrawn{"fractalNoise", "audiogram", "progressBar", "lightning", "particles"};
    const EffectDef *def = find(type);
    // OpenFX plug-ins render on the CPU (applyOpenFx), as the badges say.
    return def && def->video && !def->intrinsic && !cpuDrawn.contains(type) && !bgremove::handles(type) && !type.startsWith(u"ofx:");
}

QVariantMap defForQml(const QString &type)
{
    const EffectDef *def = find(type);
    if (!def)
        return {};
    QVariantList params, strings;
    for (const ParamDef &p : def->params)
        params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"defaultValue", p.defaultValue}, {"min", p.min},
                                  {"max", p.max}, {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                                  {"choices", p.choices}, {"animatable", p.animatable}});
    for (const StringDef &s : def->strings)
        strings.append(QVariantMap{{"key", s.key}, {"label", s.label}, {"defaultValue", s.defaultValue},
                                   {"kind", s.kind}, {"choices", s.choices}});
    QVariantMap out{{"type", def->type}, {"name", def->name}, {"category", def->category}, {"task", taskFolder(*def)}, {"video", def->video},
                    {"intrinsic", def->intrinsic}, {"layer", def->layer}, {"params", params}, {"strings", strings},
                    {"aliases", searchAliases(def->type)}};
    // Badges are for video only, as Premiere's columns: audio effects carry none.
    if (def->video)
        out.insert("accelerated", accelerated(def->type));
    return out;
}

QString taskFolder(const EffectDef &def)
{
    if (!def.video || !def.category.startsWith(QLatin1String("Video Effects/")))
        return {};
    if (def.category.endsWith(QLatin1String("/Obsolete")) || def.category.endsWith(QLatin1String("/Legacy")))
        return QCoreApplication::translate("Effects", "Legacy");
    // A few effects sit in a folder for what they are, not what they're for.
    static const QHash<QString, const char *> byType{
        {"warpStabilizer", QT_TRANSLATE_NOOP("Effects", "Fix and Stabilize")},
        {"rollingShutter", QT_TRANSLATE_NOOP("Effects", "Fix and Stabilize")},
        {"lensDistortion", QT_TRANSLATE_NOOP("Effects", "Fix and Stabilize")},
        {"timecode", QT_TRANSLATE_NOOP("Effects", "Text and Overlays")},
        {"clipName", QT_TRANSLATE_NOOP("Effects", "Text and Overlays")},
    };
    if (const auto it = byType.constFind(def.type); it != byType.cend())
        return QCoreApplication::translate("Effects", it.value());
    static const QHash<QString, const char *> byFolder{
        {"Color Correction", QT_TRANSLATE_NOOP("Effects", "Correct Color")},
        {"Adjust", QT_TRANSLATE_NOOP("Effects", "Correct Color")},
        {"Image Control", QT_TRANSLATE_NOOP("Effects", "Correct Color")},
        {"Channel", QT_TRANSLATE_NOOP("Effects", "Correct Color")},
        {"Blur & Sharpen", QT_TRANSLATE_NOOP("Effects", "Blur and Sharpen")},
        {"Stylize", QT_TRANSLATE_NOOP("Effects", "Stylize and Looks")},
        {"Noise & Grain", QT_TRANSLATE_NOOP("Effects", "Stylize and Looks")},
        {"Lights & Glows", QT_TRANSLATE_NOOP("Effects", "Lights and Glows")},
        {"Transform", QT_TRANSLATE_NOOP("Effects", "Move and Animate")},
        {"Behaviors", QT_TRANSLATE_NOOP("Effects", "Move and Animate")},
        {"Perspective", QT_TRANSLATE_NOOP("Effects", "Move and Animate")},
        {"Distort", QT_TRANSLATE_NOOP("Effects", "Distort and Warp")},
        {"Keying", QT_TRANSLATE_NOOP("Effects", "Key and Composite")},
        {"Transition", QT_TRANSLATE_NOOP("Effects", "Key and Composite")},
        {"Generate", QT_TRANSLATE_NOOP("Effects", "Text and Overlays")},
        {"Video", QT_TRANSLATE_NOOP("Effects", "Text and Overlays")},
        {"Screen Recording", QT_TRANSLATE_NOOP("Effects", "Text and Overlays")},
        {"Time", QT_TRANSLATE_NOOP("Effects", "Time and Utility")},
        {"Utility", QT_TRANSLATE_NOOP("Effects", "Time and Utility")},
        {"Expression Controls", QT_TRANSLATE_NOOP("Effects", "Time and Utility")},
        {"Immersive Video", QT_TRANSLATE_NOOP("Effects", "Immersive Video")},
        {"Legacy", QT_TRANSLATE_NOOP("Effects", "Legacy")},
        {"Obsolete", QT_TRANSLATE_NOOP("Effects", "Legacy")},
    };
    const QString folder = def.category.section('/', 1, 1);
    if (const auto it = byFolder.constFind(folder); it != byFolder.cend())
        return QCoreApplication::translate("Effects", it.value());
    return folder; // OpenFX and other plug-in folders stay as they are
}

QVariantList listForQml()
{
    QVariantList list;
    for (const EffectDef &def : catalog())
        if (!def.intrinsic && !def.layer && def.type != QLatin1String("colorMask") && def.type != QLatin1String("masks")) {
            QVariantMap out{{"type", def.type}, {"name", def.name}, {"category", def.category}, {"task", taskFolder(def)},
                            {"video", def.video}, {"intrinsic", false}, {"layer", false}, {"aliases", searchAliases(def.type)}};
            if (def.video)
                out.insert("accelerated", accelerated(def.type));
            list.append(out);
        }
    for (const transitions::Info &info : transitions::all())
        if (info.listed) {
            QVariantMap entry{{"type", info.type}, {"name", transitionName(info.type)}, {"video", info.video},
                              {"transition", true}, {"category", transitionCategory(info.type)}, {"aliases", searchAliases(info.type)}};
            if (info.video)
                entry.insert("accelerated", true);
            list.append(entry);
        }
    return list;
}

QVariantList catalogForQml()
{
    QVariantList list;
    for (const EffectDef &def : catalog())
        if (!def.intrinsic && !def.layer && def.type != QLatin1String("colorMask") && def.type != QLatin1String("masks"))
            list.append(defForQml(def.type));
    for (const transitions::Info &info : transitions::all())
        if (info.listed) {
            QVariantMap entry{{"type", info.type}, {"name", transitionName(info.type)}, {"video", info.video},
                              {"transition", true}, {"category", transitionCategory(info.type)},
                              {"settings", transitions::settingsFor(info.type)}, {"aliases", searchAliases(info.type)}};
            // Video transitions all draw on the GPU; audio ones carry no badge.
            if (info.video)
                entry.insert("accelerated", true);
            list.append(entry);
        }
    return list;
}

QStringList transitionTypes(bool video)
{
    QStringList types;
    for (const transitions::Info &info : transitions::all())
        if (info.video == video)
            types.append(info.type);
    return types;
}

bool isTransitionType(const QString &type, bool video)
{
    // Both lists made once (the transitions don't change while running);
    // project load asked for a fresh QStringList twice per clip.
    static const QSet<QString> videoTypes = [] {
        const QStringList list = transitionTypes(true);
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    static const QSet<QString> audioTypes = [] {
        const QStringList list = transitionTypes(false);
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    return (video ? videoTypes : audioTypes).contains(type);
}

QString transitionCategory(const QString &type)
{
    const transitions::Info *info = transitions::find(type);
    return info ? QString::fromLatin1(info->category) : QStringLiteral("Video Transitions/Dissolve");
}

QString transitionName(const QString &type)
{
    const transitions::Info *info = transitions::find(type);
    return info ? tr(info->name) : tr("Cross Dissolve");
}

}

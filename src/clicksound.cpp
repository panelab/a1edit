#include "clicksound.h"

#include "effects.h"
#include "screenfx.h"
#include "timelinestate.h"

#include <QByteArray>
#include <QMutex>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <map>

namespace clicksound {

namespace {

constexpr double kTicksPerSecond = 100000;

// A small deterministic noise source, so a sound is the same every time it
// is made (and in every export).
struct Noise {
    quint32 state = 0x9e3779b9u;
    float next()
    {
        state = state * 1664525u + 1013904223u;
        return float(state >> 8) / float(1 << 23) - 1.0f;
    }
};

std::vector<float> synthesize(int sound, int rate)
{
    const double r = qMax(8000, rate);
    // Each sound is a few decaying partials and a burst of noise, the parts
    // a real click is made of: the snap (noise, a few milliseconds) and the
    // body that rings after it.
    struct Partial {
        double hz, gain, decay; // decay: seconds to fall by e
    };
    double length = 0.03, noiseGain = 0, noiseDecay = 0.002, noiseTone = 0.5;
    std::vector<Partial> partials;
    switch (sound) {
    case Mechanical:
        // A mouse button: a sharp snap and a hard plastic body.
        length = 0.045;
        noiseGain = 0.9, noiseDecay = 0.0025, noiseTone = 0.2;
        partials = {{1450, 0.55, 0.006}, {3900, 0.35, 0.004}, {6200, 0.2, 0.0025}};
        break;
    case TrackpadTap:
        // A trackpad's haptic tap: a low thump with a little click on top.
        length = 0.04;
        noiseGain = 0.15, noiseDecay = 0.0012, noiseTone = 0.7;
        partials = {{170, 0.9, 0.009}, {340, 0.3, 0.006}, {2300, 0.12, 0.002}};
        break;
    default:
        // Soft tick: a short, high and quiet tick that sits under a voice.
        length = 0.025;
        noiseGain = 0.35, noiseDecay = 0.0015, noiseTone = 0.6;
        partials = {{3100, 0.6, 0.0035}, {5200, 0.25, 0.002}};
        break;
    }
    const int n = int(std::ceil(length * r));
    std::vector<float> out(size_t(n), 0.0f);
    Noise noise;
    float low = 0;
    // A 0.3 ms attack, so the click starts without a step of its own.
    const double attack = 0.0003 * r;
    double peak = 0;
    for (int i = 0; i < n; ++i) {
        const double t = i / r;
        double v = 0;
        for (const Partial &p : partials)
            v += p.gain * std::exp(-t / p.decay) * std::sin(2 * M_PI * p.hz * t);
        // Noise darkened by a one-pole low-pass (noiseTone: how much).
        low += float((1 - noiseTone)) * (noise.next() - low);
        v += noiseGain * std::exp(-t / noiseDecay) * low;
        v *= std::min(1.0, i / attack);
        // The last fifth fades out, so a cut tail never clicks.
        v *= std::min(1.0, (n - i) / (0.2 * n));
        out[size_t(i)] = float(v);
        peak = std::max(peak, std::abs(v));
    }
    const float scale = peak > 0 ? float(0.7 / peak) : 1.0f;
    for (float &s : out)
        s *= scale;
    return out;
}

}

QString encodeTimes(const QVector<double> &seconds)
{
    QByteArray bytes(qsizetype(seconds.size()) * 4, Qt::Uninitialized);
    uchar *p = reinterpret_cast<uchar *>(bytes.data());
    for (const double s : seconds) {
        const double ticks = std::round(qMax(0.0, s) * kTicksPerSecond);
        qToLittleEndian<quint32>(quint32(std::min(ticks, 4294967295.0)), p);
        p += 4;
    }
    return QString::fromLatin1(bytes.toBase64());
}

std::shared_ptr<const std::vector<quint32>> decodeTimes(const QString &packed)
{
    // A few entries: one per click clip being played or exported at once.
    // Matching the shared text's pointer first makes the usual hit O(1).
    struct Entry {
        QString packed;
        std::shared_ptr<const std::vector<quint32>> ticks;
    };
    static QMutex mutex;
    static std::vector<Entry> cache;
    QMutexLocker lock(&mutex);
    for (const Entry &e : cache)
        if (e.packed.size() == packed.size() && (e.packed.constData() == packed.constData() || e.packed == packed))
            return e.ticks;
    const QByteArray bytes = QByteArray::fromBase64(packed.toLatin1());
    auto ticks = std::make_shared<std::vector<quint32>>(size_t(bytes.size() / 4));
    const uchar *p = reinterpret_cast<const uchar *>(bytes.constData());
    for (size_t i = 0; i < ticks->size(); ++i)
        (*ticks)[i] = qFromLittleEndian<quint32>(p + 4 * i);
    std::sort(ticks->begin(), ticks->end());
    if (cache.size() >= 8)
        cache.erase(cache.begin());
    cache.push_back({packed, ticks});
    return ticks;
}

const std::vector<float> &waveform(int sound, int rate)
{
    static QMutex mutex;
    static std::map<std::pair<int, int>, std::unique_ptr<std::vector<float>>> made;
    sound = std::clamp(sound, 0, SoundCount - 1);
    QMutexLocker lock(&mutex);
    auto &slot = made[{sound, rate}];
    if (!slot)
        slot = std::make_unique<std::vector<float>>(synthesize(sound, rate));
    return *slot;
}

void render(const std::vector<quint32> &ticks, int sound, int rate, double sourceSample, int frames, float *out)
{
    if (ticks.empty() || frames <= 0 || rate <= 0)
        return;
    const std::vector<float> &wave = waveform(sound, rate);
    const qint64 length = qint64(wave.size());
    const qint64 from = std::llround(sourceSample), to = from + frames;
    const auto sampleOf = [rate](quint32 t) { return std::llround(double(t) * rate / kTicksPerSecond); };
    // The first press whose sound reaches into the window.
    const double earliest = double(from - length) * kTicksPerSecond / rate;
    auto it = std::lower_bound(ticks.begin(), ticks.end(), earliest, [](quint32 t, double v) { return double(t) < v; });
    for (; it != ticks.end(); ++it) {
        const qint64 start = sampleOf(*it);
        if (start >= to)
            break;
        const qint64 a = std::max(from, start), b = std::min(to, start + length);
        for (qint64 s = a; s < b; ++s) {
            const float v = wave[size_t(s - start)];
            float *o = out + size_t(s - from) * 2;
            o[0] += v;
            o[1] += v;
        }
    }
}

void renderClip(const Clip &clip, int rate, double sourceSample, int frames, float *out)
{
    const QString packed = clip.item.value(QStringLiteral("clicks")).toString();
    if (packed.isEmpty())
        return;
    const auto ticks = decodeTimes(packed);
    render(*ticks, clip.item.value(QStringLiteral("sound")).toInt(), rate, sourceSample, frames, out);
}

const Clip *clipFor(const TimelineState &state, int videoId)
{
    const Clip *video = state.find(videoId);
    if (!video || video->link == 0)
        return nullptr;
    for (const Clip &c : state.clips)
        if (c.link == video->link && c.kind == QLatin1String("clicks"))
            return &c;
    return nullptr;
}

bool isSoundKey(const QString &key)
{
    return key == QLatin1String("clickSound") || key == QLatin1String("clickSoundType") || key == QLatin1String("clickVolume");
}

int place(TimelineState &state, int videoId, bool on, int sound, double volumeDb)
{
    const Clip *video = state.find(videoId);
    if (!video || !video->video || video->kind != QLatin1String("media"))
        return 0;
    const Clip *existing = clipFor(state, videoId);
    const int existingId = existing ? existing->id : 0;
    const auto removeExisting = [&] {
        if (existingId)
            state.clips.removeIf([existingId](const Clip &c) { return c.id == existingId; });
    };
    if (!on) {
        removeExisting();
        return 0;
    }
    const screenfx::Sidecar &data = screenfx::sidecar(video->path);
    QVector<double> seconds;
    seconds.reserve(data.clicks.size());
    for (const screenfx::CursorEvent &e : data.clicks)
        seconds.append(e.t);
    if (seconds.isEmpty()) {
        removeExisting();
        return 0;
    }
    const QVariantMap item{{QStringLiteral("clicks"), encodeTimes(seconds)},
                           {QStringLiteral("sound"), std::clamp(sound, 0, SoundCount - 1)}};
    volumeDb = std::clamp(volumeDb, -96.0, 15.0);
    // The click clip runs exactly as the recording does, so a press sounds
    // on the frame its ring appears; being linked, it then follows every
    // move, trim, split and speed change made to the recording.
    const auto follow = [](Clip &clip, const Clip &from) {
        clip.start = from.start;
        clip.duration = from.duration;
        clip.in = from.in;
        clip.sourceUs = from.sourceUs;
        clip.speed = from.speed;
        clip.reverse = from.reverse;
    };
    if (existingId) {
        Clip *clip = state.find(existingId);
        const Clip copy = *state.find(videoId);
        follow(*clip, copy);
        clip->item = item;
        if (Effect *volume = clip->effect(QStringLiteral("volume")))
            volume->params[QStringLiteral("level")].value = volumeDb;
        return int(seconds.size());
    }

    // A free audio track: the first, from the recording's own sound down,
    // with nothing where the recording is; a new one when all are busy.
    const qint64 from = video->start, to = video->end();
    int below = -1;
    if (video->link != 0)
        for (const Clip &c : state.clips)
            if (c.link == video->link && !c.video)
                below = std::max(below, c.track);
    QVector<bool> busy(state.tracks.size(), false);
    for (const Clip &c : state.clips)
        if (state.validTrack(c.track) && c.start < to && c.end() > from)
            busy[c.track] = true;
    int track = -1;
    const QVector<int> order = state.displayOrder();
    const int startAt = below >= 0 ? int(order.indexOf(below)) + 1 : 0;
    for (int pass = 0; pass < 2 && track < 0; ++pass)
        for (int i = pass == 0 ? startAt : 0; i < order.size(); ++i) {
            const int t = order[i];
            if (!state.tracks[t].video && !busy[t] && state.editable(t) && TimelineState::kindAccepts(state.tracks[t].kind, 2)) {
                track = t;
                break;
            }
        }
    if (track < 0) {
        if (!state.addTrack(false))
            return 0;
        track = int(state.tracks.size()) - 1;
    }

    Clip *recording = state.find(videoId);
    if (recording->link == 0)
        recording->link = state.nextLink++;
    Clip clip;
    clip.id = state.nextId++;
    clip.kind = QStringLiteral("clicks");
    clip.name = QStringLiteral("Click Sounds");
    clip.video = false;
    clip.track = track;
    clip.link = recording->link;
    clip.group = recording->group;
    clip.soundType = QStringLiteral("sfx");
    follow(clip, *recording);
    clip.item = item;
    // An audio clip's built-in effects, as every new audio clip gets.
    clip.transInType = clip.transOutType = QStringLiteral("crossfade");
    clip.effects = {effects::make(QStringLiteral("volume")), effects::make(QStringLiteral("channelGain")),
                    effects::make(QStringLiteral("panner"))};
    if (Effect *volume = clip.effect(QStringLiteral("volume")))
        volume->params[QStringLiteral("level")].value = volumeDb;
    state.clips.append(clip);
    return int(seconds.size());
}

int sync(TimelineState &state, int videoId)
{
    const Clip *video = state.find(videoId);
    const Effect *fx = video ? video->effect(QStringLiteral("cursorFx")) : nullptr;
    if (!fx)
        return place(state, videoId, false, 0, 0);
    return place(state, videoId, fx->param(QStringLiteral("clickSound"), 0) >= 0.5, int(fx->param(QStringLiteral("clickSoundType"), 0)),
                 fx->param(QStringLiteral("clickVolume"), 0));
}

}

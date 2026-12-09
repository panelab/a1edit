// ClipOps' Audacity-style sound editing: process a clip's audio in place
// (rendered to a new WAV), mark what it hears, show its statistics, and
// generate tones, noise and rhythms as new media.
#include "clipops.h"
#include <QSaveFile>

#include "audiodecoder.h"
#include "audiofx.h"
#include "exporter.h"
#include "audiodsp.h"
#include "audioprocess.h"
#include "compositor.h"
#include "effects.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QJsonObject>
#include <cmath>
#include <optional>

namespace {

QString freePath(const QString &folder, const QString &base, const QString &suffix)
{
    QString path = QDir(folder).filePath(base + '.' + suffix);
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1 %2.%3").arg(base).arg(n).arg(suffix));
    return path;
}

audioprocess::Curve curveOf(const QVariantMap &o)
{
    return audioprocess::Curve(std::clamp(o.value("curve", 0).toInt(), 0, 4));
}

// Where the clip's sound sits in its media (source samples at the
// sequence rate): [first, last) with up to `handle` frames either side,
// `before` of them ahead of the clip's own `body`. False when it has none
// to read (a reversed clip: the analyses here map samples forward).
bool clipWindow(const TimelineState &state, const Clip &clip, int64_t handle, int64_t *first, int64_t *last, int64_t *before, int64_t *body)
{
    if (clip.reverse)
        return false;
    const int rate = state.sampleRate();
    // The handle a whole number of frames, so the processed file's In lands
    // on a frame (48000 samples is 29.97 frames: 1.6 ms off its picture).
    if (handle > 0)
        handle = state.framesToSamples(qint64(std::ceil(state.samplesToFrames(double(handle)))));
    const int64_t start = state.framesToSamples(clip.in);
    // The source the clip plays: its length times its speed.
    const int64_t length = state.framesToSamples(qint64(std::ceil(double(clip.duration) * clip.speed)));
    const int64_t total = clip.sourceUs > 0 ? int64_t(double(clip.sourceUs) * rate / 1e6) : start + length + handle;
    *first = std::max<int64_t>(0, start - handle);
    *last = std::min(total, start + length + handle);
    if (*last <= *first)
        return false;
    *before = start - *first;
    *body = std::min(length, *last - start);
    return true;
}

// Samples [from, to) of the clip's media, folded or picked as it plays,
// handed to `block` 8,192 frames at a time (interleaved stereo): nothing
// the size of the clip is held.
bool readClipBlocks(const TimelineState &state, const Clip &clip, int64_t from, int64_t to,
                    const std::function<void(const float *, int)> &block)
{
    AudioDecoder decoder(clip.path, state.sampleRate());
    if (!decoder.isOpen())
        return false;
    if (clip.channels >= Clip::PairChannel)
        decoder.setPick(2 * (clip.channels - Clip::PairChannel), 2 * (clip.channels - Clip::PairChannel) + 1);
    else
        decoder.setPick(clip.channels >= Clip::PickChannel ? clip.channels - Clip::PickChannel : -1);
    decoder.setSurround(clip.channels == Clip::Surround51);
    std::vector<float> buffer(size_t(8192) * 2);
    for (int64_t at = from; at < to; at += 8192) {
        const int n = int(std::min<int64_t>(8192, to - at));
        decoder.read(at, n, buffer.data());
        block(buffer.data(), n);
    }
    return true;
}

// The clip's sound from its media (folded or picked as it plays), with up
// to `handle` frames either side; `before` gets how many came first. The
// processors and the whole-signal statistics take this; measurements that
// can run along the sound use readClipBlocks instead.
std::vector<float> readClip(const TimelineState &state, const Clip &clip, int64_t handle, int64_t *before, int64_t *body)
{
    int64_t first = 0, last = 0;
    if (!clipWindow(state, clip, handle, &first, &last, before, body))
        return {};
    std::vector<float> out;
    out.reserve(size_t(last - first) * 2);
    if (!readClipBlocks(state, clip, first, last, [&](const float *samples, int n) { out.insert(out.end(), samples, samples + size_t(n) * 2); }))
        return {};
    return out;
}

}

// What processing one batch made, worked out off the GUI thread; the
// timeline changes in applyProcessed.
struct ProcessedAudio {
    int id;
    QString original, made;
    qint64 oldIn, newIn, oldDuration, newDuration;
    QVariantList effects; // baked in
    qint64 madeUs = 0;    // the new file's length
};
struct ProcessedBatch {
    QVector<ProcessedAudio> done;
    QStringList skipped, failed;
};

namespace {

const QStringList &processOps()
{
    static const QStringList ops{"normalize", "loudness", "amplify", "reverse", "fadeIn", "fadeOut", "studioFadeOut", "adjustableFade",
                                 "silence", "repair", "clipFix", "dropouts", "removeDc", "truncateSilence", "applyEffects",
                                 "changeSpeed", "changeTempo", "changePitch", "paulstretch", "bleep", "mono", "resample", "reverseReverb", "matchEq", "spectralEdit",
                                 "wowFlutter", "spectralRepair", "drawSamples"};
    return ops;
}

// Reads, processes and writes each clip's audio; thread-safe (works on a
// copy of the state, touches no QObject). `progress` 0..1 returns false
// to stop.
ProcessedBatch processClips(const TimelineState &state, const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder,
                            const std::function<bool(double)> &progress)
{
    namespace ap = audioprocess;
    ProcessedBatch batch;
    const int rate = state.sampleRate();
    QDir().mkpath(folder);
    using Done = ProcessedAudio;
    QVector<Done> &done = batch.done;
    QStringList &skipped = batch.skipped;
    // Match EQ: the reference clip's sound, what the others are matched to.
    const int referenceId = op == "matchEq" ? o.value("reference", -1).toInt() : -1;
    ap::Buffer reference;
    if (op == "matchEq") {
        const Clip *ref = state.find(referenceId);
        if (!ref || ref->video || ref->kind != "media")
            return batch;
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, *ref, rate, &before, &body);
        if (body <= 0)
            return batch;
        reference.assign(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
    }
    for (qsizetype index = 0; index < ids.size(); ++index) {
        if (progress && !progress(double(index) / double(ids.size())))
            return {};
        // Progress within this clip.
        auto within = [&](double f) { return !progress || progress((double(index) + f) / double(ids.size())); };
        const Clip *clip = state.find(ids[index].toInt());
        if (!clip || clip->video || clip->kind != "media" || !state.editable(clip->track) || clip->id == referenceId)
            continue;
        if (std::abs(clip->speed - 1) > 1e-9 || clip->reverse || std::abs(MediaInfo::interpretation(clip->path) - 1) > 1e-6) {
            skipped << clip->name;
            continue;
        }
        int64_t first = 0, last = 0, before = 0, body = 0;
        if (!clipWindow(state, *clip, rate, &first, &last, &before, &body) || body <= 0)
            continue;
        // A range inside the clip: In/Out where they cover part of it.
        int64_t from = 0, to = body;
        if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
            const qint64 a = std::max(clip->start, state.inPoint), b = std::min(clip->end(), state.outPoint);
            if (b > a) {
                from = state.framesToSamples(a - clip->start);
                to = std::min(body, int64_t(state.framesToSamples(b - clip->start)));
            }
        }
        // An exact range in seconds into the clip (the Sample View's
        // selection, a Spectral Repair box) over In/Out.
        if (o.contains("fromSec")) {
            from = std::clamp<int64_t>(std::llround(o.value("fromSec").toDouble() * rate), 0, body);
            to = std::clamp<int64_t>(std::llround(o.value("toSec").toDouble() * rate), from, body);
        }
        const int64_t seconds = int64_t(o.value("seconds", 1.0).toDouble() * rate);
        const QString name = QFileInfo(clip->path).completeBaseName() + QCoreApplication::translate("ClipOps", " Processed");
        // The level and gain changes run along the sound: read in blocks
        // (twice where the whole signal is measured first: peak, loudness,
        // DC), processed and written as they go, so nothing the size of the
        // clip is held.
        std::optional<ap::BlockProcess> streamed;
        if (op == "normalize")
            streamed = ap::BlockProcess::normalize(o.value("peak", -1.0).toDouble(), o.value("removeDc", true).toBool(), o.value("independent", false).toBool());
        else if (op == "loudness") {
            // A standard, when chosen, sets the target: EBU R128, ATSC A/85,
            // the streaming services, podcasts, Netflix dialogue.
            static const double standards[] = {-23, -24, -14, -16, -27};
            const int standard = o.value("standard", 0).toInt();
            const double target = standard >= 1 && standard <= 5 && !o.value("rms", false).toBool() ? standards[standard - 1]
                                                                                                   : o.value("target", -23.0).toDouble();
            streamed = ap::BlockProcess::loudness(rate, target, o.value("rms", false).toBool());
        } else if (op == "amplify")
            streamed = ap::BlockProcess::amplify(o.value("gain", 0.0).toDouble());
        else if (op == "removeDc")
            streamed = ap::BlockProcess::removeDc();
        else if (op == "fadeIn")
            streamed = ap::BlockProcess::fade(0, std::min(body, seconds), true, curveOf(o));
        else if (op == "fadeOut")
            streamed = ap::BlockProcess::fade(std::max<int64_t>(0, body - seconds), body, false, curveOf(o));
        else if (op == "studioFadeOut")
            streamed = ap::BlockProcess::studioFadeOut(std::max<int64_t>(0, body - seconds), body, rate);
        else if (op == "adjustableFade")
            streamed = ap::BlockProcess::adjustableFade(from, to, o.value("start", 0.0).toDouble(), o.value("end", 100.0).toDouble(), curveOf(o));
        else if (op == "silence" && !o.contains("frameRanges"))
            streamed = ap::BlockProcess::silence(from, to);
        else if (op == "mono")
            streamed = ap::BlockProcess::mono();
        if (streamed) {
            ap::BlockProcess &p = *streamed;
            // The body's part of each block read over the window [first, last).
            auto bodyOf = [&](int64_t at, int n, int64_t *skip) {
                const int64_t a = std::clamp<int64_t>(first + before - at, 0, n), e = std::clamp<int64_t>(first + before + body - at, 0, n);
                *skip = a;
                return int(e - a);
            };
            const double passes = p.needsAnalysis() ? 2 : 1;
            bool stopped = false;
            int64_t at = first;
            if (p.needsAnalysis()) {
                const bool read = readClipBlocks(state, *clip, first, last, [&](const float *samples, int n) {
                    int64_t skip = 0;
                    if (const int count = bodyOf(at, n, &skip); count > 0)
                        p.analyse(samples + skip * 2, count);
                    at += n;
                    stopped = stopped || !within(0.5 * double(at - first) / double(last - first));
                });
                if (stopped)
                    return {};
                if (!read)
                    continue;
            }
            if (!p.prepare(body))
                continue;
            const QString path = freePath(folder, name, "wav");
            ap::WavWriter writer(path, rate, last - first);
            bool wrote = true;
            std::vector<float> block;
            at = first;
            const bool read = readClipBlocks(state, *clip, first, last, [&](const float *samples, int n) {
                if (stopped)
                    return;
                // Each block the decoder hands over is copied once, changed
                // in its body part and written.
                block.assign(samples, samples + size_t(n) * 2);
                int64_t skip = 0;
                if (const int count = bodyOf(at, n, &skip); count > 0)
                    p.apply(block.data() + skip * 2, count);
                wrote = writer.write(block.data(), n) && wrote;
                at += n;
                stopped = !within((passes - 1 + double(at - first) / double(last - first)) / passes);
            });
            if (stopped)
                return {};
            if (!read)
                continue; // the media went away: nothing written
            if (!wrote || !writer.commit()) {
                batch.failed << QFileInfo(path).fileName();
                continue;
            }
            done.append({clip->id, clip->path, path, clip->in, qint64(std::llround(state.samplesToFrames(double(before)))), clip->duration,
                         clip->duration, {}, qint64(double(last - first) * 1e6 / rate)});
            continue;
        }
        if (op == "reverse") {
            // Reversed through a scratch file: read forward in blocks, then
            // read back from its end a block at a time, so an hour-long clip
            // never sits in memory (it took three copies of it, 4 GB).
            // The whole window turns, handles too, so trimming still works.
            QTemporaryFile spill(QDir(folder).filePath(QStringLiteral(".reverse-XXXXXX.raw")));
            if (!spill.open())
                continue;
            bool stopped = false, spilled = true;
            int64_t at = first;
            const bool read = readClipBlocks(state, *clip, first, last, [&](const float *samples, int n) {
                if (stopped)
                    return;
                spilled = spill.write(reinterpret_cast<const char *>(samples), qint64(n) * 8) == qint64(n) * 8 && spilled;
                at += n;
                stopped = !within(0.5 * double(at - first) / double(last - first));
            });
            if (stopped)
                return {};
            if (!read || !spilled)
                continue;
            const int64_t total = spill.size() / 8;
            const QString path = freePath(folder, name, "wav");
            ap::WavWriter writer(path, rate, total);
            bool wrote = total > 0;
            std::vector<float> chunk;
            for (int64_t end = total; end > 0 && wrote;) {
                const int64_t n = std::min<int64_t>(65536, end), start = end - n;
                chunk.resize(size_t(n) * 2);
                wrote = spill.seek(start * 8) && spill.read(reinterpret_cast<char *>(chunk.data()), n * 8) == n * 8;
                ap::reverse(chunk);
                wrote = wrote && writer.write(chunk.data(), int(n));
                end = start;
                if (!within(0.5 + 0.5 * double(total - end) / double(total)))
                    return {};
            }
            if (!wrote || !writer.commit()) {
                batch.failed << QFileInfo(path).fileName();
                continue;
            }
            const int64_t newIn = total - before - body;
            done.append({clip->id, clip->path, path, clip->in, qint64(std::llround(state.samplesToFrames(double(newIn)))), clip->duration,
                         clip->duration, {}, qint64(double(total) * 1e6 / rate)});
            continue;
        }
        std::vector<float> all = readClip(state, *clip, rate, &before, &body);
        if (all.empty() || body <= 0)
            continue;
        ap::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
        QVariantList baked;
        int64_t newIn = before;
        if (op == "normalize") {
            ap::normalize(part, o.value("peak", -1.0).toDouble(), o.value("removeDc", true).toBool(), o.value("independent", false).toBool());
        } else if (op == "loudness") {
            // A standard, when chosen, sets the target: EBU R128, ATSC A/85,
            // the streaming services, podcasts, Netflix dialogue.
            static const double standards[] = {-23, -24, -14, -16, -27};
            const int standard = o.value("standard", 0).toInt();
            const double target = standard >= 1 && standard <= 5 && !o.value("rms", false).toBool() ? standards[standard - 1]
                                                                                                   : o.value("target", -23.0).toDouble();
            if (!ap::normalizeLoudness(part, rate, target, o.value("rms", false).toBool()))
                continue;
        } else if (op == "amplify") {
            ap::amplify(part, o.value("gain", 0.0).toDouble());
        } else if (op == "reverse") {
            // The whole read, handles too, so trimming still works after.
            ap::reverse(all);
            newIn = int64_t(all.size() / 2) - before - body;
            part.assign(all.begin() + ptrdiff_t(newIn) * 2, all.begin() + ptrdiff_t(newIn + body) * 2);
        } else if (op == "fadeIn") {
            ap::fade(part, 0, std::min(body, seconds), true, curveOf(o));
        } else if (op == "fadeOut") {
            ap::fade(part, std::max<int64_t>(0, body - seconds), body, false, curveOf(o));
        } else if (op == "studioFadeOut") {
            ap::studioFadeOut(part, std::max<int64_t>(0, body - seconds), body, rate);
        } else if (op == "adjustableFade") {
            ap::adjustableFade(part, from, to, o.value("start", 0.0).toDouble(), o.value("end", 100.0).toDouble(), curveOf(o));
        } else if ((op == "silence" || op == "bleep") && o.contains("frameRanges")) {
            // Censored words: each [start, end] sequence frame range over
            // this clip, bleeped or silenced in one pass.
            bool any = false;
            for (const QVariant &v : o.value("frameRanges").toList()) {
                const QVariantList r = v.toList();
                if (r.size() < 2)
                    continue;
                const qint64 a = std::max(clip->start, r[0].toLongLong()), b = std::min(clip->end(), r[1].toLongLong());
                if (b <= a)
                    continue;
                const int64_t f = std::clamp<int64_t>(state.framesToSamples(a - clip->start), 0, body);
                const int64_t t = std::clamp<int64_t>(state.framesToSamples(b - clip->start), f, body);
                if (op == "bleep")
                    ap::bleep(part, f, t, rate, o.value("hz", 1000.0).toDouble(), o.value("level", -12.0).toDouble());
                else
                    ap::silence(part, f, t);
                any = true;
            }
            if (!any)
                continue;
        } else if (op == "silence") {
            ap::silence(part, from, to);
        } else if (op == "bleep") {
            ap::bleep(part, from, to, rate, o.value("hz", 1000.0).toDouble(), o.value("level", -12.0).toDouble());
        } else if (op == "mono") {
            ap::toMono(part);
        } else if (op == "matchEq") {
            ap::matchEq(part, reference, rate, o.value("amount", 100.0).toDouble(), o.value("maxDb", 12.0).toDouble());
        } else if (op == "spectralEdit") {
            ap::spectralEdit(part, rate, from, to, o.value("lowHz", 2000.0).toDouble(), o.value("highHz", 4000.0).toDouble(),
                             ap::SpectralMode(std::clamp(o.value("mode", 0).toInt(), 0, 2)), o.value("gain", -12.0).toDouble());
        } else if (op == "reverseReverb") {
            ap::reverseReverb(part, rate, o.value("roomSize", 70.0).toDouble(), o.value("decay", 2.5).toDouble(), o.value("mix", 50.0).toDouble());
        } else if (op == "resample") {
            // Nothing to change: the clip is read at the sequence's rate
            // (high-quality sinc resampling) and written at it.
        } else if (op == "repair") {
            if (to - from > rate / 2)
                to = from + rate / 2; // longer gaps don't predict well
            ap::repair(part, from, to);
        } else if (op == "clipFix") {
            ap::clipFix(part, o.value("threshold", 95.0).toDouble(), o.value("reduce", 3.0).toDouble());
        } else if (op == "dropouts") {
            if (ap::fixDropouts(part, rate) == 0)
                continue;
        } else if (op == "removeDc") {
            ap::removeDc(part);
        } else if (op == "wowFlutter") {
            ap::removeWowFlutter(part, rate, o.value("amount", 100.0).toDouble() / 100);
        } else if (op == "drawSamples") {
            // The Draw tool's samples: [[sample into the clip, left, right]].
            int64_t changed = 0;
            for (const QVariant &v : o.value("edits").toList()) {
                const QVariantList e = v.toList();
                const int64_t at = e.value(0).toLongLong();
                if (e.size() < 3 || at < 0 || at >= body)
                    continue;
                part[size_t(at) * 2] = std::clamp(e.value(1).toFloat(), -1.0f, 1.0f);
                part[size_t(at) * 2 + 1] = std::clamp(e.value(2).toFloat(), -1.0f, 1.0f);
                ++changed;
            }
            if (changed == 0)
                continue;
        } else if (op == "spectralRepair") {
            if (to <= from)
                continue;
            if (!ap::spectralRepair(part, rate, from, to, o.value("lowHz", 2000.0).toDouble(), o.value("highHz", 4000.0).toDouble(), within))
                return {};
        } else if (op == "truncateSilence") {
            part = ap::truncateSilence(part, rate, o.value("threshold", -40.0).toDouble(), o.value("minDuration", 0.5).toDouble(),
                                       o.value("mode", 0).toInt(), o.value("truncateTo", 0.5).toDouble(), o.value("compress", 50.0).toDouble());
        } else if (op == "changeSpeed") {
            part = ap::changeSpeed(part, o.value("percent", 0.0).toDouble());
        } else if (op == "changeTempo") {
            const double percent = o.value("percent", 0.0).toDouble();
            part = ap::changeTempo(part, rate, percent, o.value("endPercent", percent).toDouble());
        } else if (op == "changePitch") {
            part = ap::changePitch(part, rate, o.value("semitones", 0.0).toDouble(), o.value("formant", false).toBool());
        } else if (op == "paulstretch") {
            part = ap::paulstretch(part, rate, o.value("factor", 10.0).toDouble(), o.value("resolution", 0.25).toDouble());
        } else if (op == "gainEnvelope") {
            // Four points along the clip, a third apart.
            ap::gainEnvelope(part, 0, ap::frames(part),
                             {{0.0, o.value("g1", 0.0).toDouble()}, {1.0 / 3, o.value("g2", 0.0).toDouble()},
                              {2.0 / 3, o.value("g3", 0.0).toDouble()}, {1.0, o.value("g4", 0.0).toDouble()}},
                             o.value("smooth", true).toBool());
        } else if (op == "fadeEnvelope") {
            // Percent of the level at the start, the middle and the end.
            const auto db = [&](const char *key, double fallback) {
                const double percent = std::max(0.0, o.value(key, fallback).toDouble());
                return percent <= 0.0001 ? -120.0 : 20 * std::log10(percent / 100);
            };
            ap::gainEnvelope(part, 0, ap::frames(part), {{0.0, db("start", 0)}, {0.5, db("middle", 100)}, {1.0, db("end", 0)}},
                             o.value("smooth", true).toBool());
        } else if (op == "pitchBend") {
            part = ap::pitchBend(part, rate, o.value("from", 0.0).toDouble(), o.value("to", -12.0).toDouble());
        } else if (op == "pitchCurve") {
            part = ap::pitchCurve(part, rate, o.value("start", 0.0).toDouble(), o.value("middle", 0.0).toDouble(), o.value("end", 0.0).toDouble(),
                                  o.value("formant", false).toBool());
        } else if (op == "soundRemover") {
            // The In/Out range is the sample of the sound to take out.
            // With no range marked there is nothing to tell the sound from the
            // rest: the whole clip would be learnt and taken out of itself.
            if (to - from >= body
                || !ap::soundRemover(part, rate, from, to, o.value("strength", 100.0).toDouble() / 100, o.value("reduce", 40.0).toDouble()))
                continue;
        } else if (op == "applyEffects") {
            // The clip's audio effects (not Volume, Panner, Channel Volume),
            // played through and fed early by their latency so the result
            // lines up; then they come off the clip.
            QVector<Effect> chain;
            for (const Effect &e : clip->effects) {
                const EffectDef *def = effects::find(e.type);
                if (def && !def->video && !def->intrinsic && e.enabled) {
                    chain.append(e);
                    baked.append(effectToJson(e).toVariantMap());
                }
            }
            if (chain.isEmpty())
                continue;
            AudioFx fx;
            const int latency = AudioFx::latency(chain, 0, rate);
            ap::Buffer padded(part);
            padded.resize(part.size() + size_t(latency) * 2, 0.0f);
            for (int64_t at = 0; at < int64_t(padded.size() / 2); at += 1024) {
                const int n = int(std::min<int64_t>(1024, int64_t(padded.size() / 2) - at));
                const double frame = clip->in + state.samplesToFrames(double(at));
                fx.process(chain, frame, padded.data() + size_t(at) * 2, n, rate);
            }
            part.assign(padded.begin() + ptrdiff_t(latency) * 2, padded.end());
        }
        // Handles back around the processed part.
        std::vector<float> out;
        out.reserve(all.size());
        out.insert(out.end(), all.begin(), all.begin() + ptrdiff_t(newIn) * 2);
        out.insert(out.end(), part.begin(), part.end());
        out.insert(out.end(), all.begin() + ptrdiff_t(newIn + body) * 2, all.end());
        const QString path = freePath(folder, name, "wav");
        if (!ap::writeWav(path, out, rate)) {
            batch.failed << QFileInfo(path).fileName();
            continue;
        }
        const int64_t newBody = int64_t(part.size() / 2);
        const qint64 newDuration = newBody == body ? clip->duration : std::max<qint64>(1, qint64(std::floor(state.samplesToFrames(double(newBody)))));
        done.append({clip->id, clip->path, path, clip->in, qint64(std::llround(state.samplesToFrames(double(newIn)))), clip->duration, newDuration, baked,
                     qint64(double(out.size() / 2) * 1e6 / rate)});
    }
    return batch;
}

}

int ClipOps::processAudio(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder)
{
    if (!processOps().contains(op))
        return 0;
    return applyProcessed(op, processClips(m_timeline->state(), ids, op, o, folder, {}));
}

bool ClipOps::processAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &folder, const QString &name)
{
    if (m_measuring || !processOps().contains(op))
        return false;
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    auto *watcher = new QFutureWatcher<ProcessedBatch>(this);
    const int sequence = m_timeline->activeSequence();
    connect(watcher, &QFutureWatcher<ProcessedBatch>::finished, this, [this, watcher, op, name, sequence] {
        ProcessedBatch batch = watcher->result();
        watcher->deleteLater();
        // Clip ids are per sequence: another tab open now gets nothing
        // (a same-id clip of the same file there would have been replaced).
        const bool moved = m_timeline->activeSequence() != sequence;
        if (moved)
            emit message(tr("The sequence changed while processing; open it and process again."));
        const bool cancelled = (m_cancel && *m_cancel) || moved;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        emit audioProcessed(name, cancelled ? -1 : applyProcessed(op, std::move(batch)));
    });
    // Progress comes back at most a hundred times, not per frame.
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), ids, op, o, folder, progress] {
        return processClips(state, ids, op, o, folder, progress);
    }));
    return true;
}

namespace {

// Batch processing: each file as a one-clip sequence, the steps run in
// turn, each on the last one's result; the in-between files go. Returns
// the finished files (empty entries for files that failed or changed
// nothing), or nothing at all when stopped.
QStringList processFiles(const TimelineState &current, const QStringList &paths, const QVector<qint64> &durations, const QVariantList &steps,
                         const QString &folder, const QString &name, const std::function<bool(double)> &progress)
{
    TimelineState state = current;
    state.clips.clear();
    state.inPoint = state.outPoint = -1;
    int track = -1;
    for (int t = 0; t < state.tracks.size() && track < 0; ++t)
        if (!state.tracks[t].video)
            track = t;
    if (track < 0) {
        state.addTrack(false);
        track = int(state.tracks.size()) - 1;
    }
    state.tracks[track].locked = false;
    state.tracks[track].frozen.clear(); // a frozen track isn't editable either: nothing would be processed
    QStringList made;
    const double total = double(paths.size()) * double(std::max<qsizetype>(1, steps.size()));
    for (qsizetype i = 0; i < paths.size(); ++i) {
        Clip clip;
        clip.id = 1;
        clip.kind = "media";
        clip.video = false;
        clip.track = track;
        clip.path = paths[i];
        clip.in = 0;
        clip.sourceUs = durations[i];
        clip.duration = std::max<qint64>(1, qint64(std::ceil(double(durations[i]) * state.fps() / 1e6)));
        QString result;
        for (qsizetype s = 0; s < steps.size(); ++s) {
            const QVariantMap step = steps[s].toMap();
            const double at = double(i) * double(steps.size()) + double(s);
            state.clips = {clip};
            const ProcessedBatch batch = processClips(state, {1}, step.value("op").toString(), step.value("options").toMap(), folder,
                                                      [&](double f) { return !progress || progress((at + f) / total); });
            if (progress && !progress((at + 1) / total)) {
                if (!result.isEmpty())
                    QFile::remove(result);
                return {};
            }
            if (batch.done.isEmpty())
                continue; // the step changed nothing
            const ProcessedAudio &d = batch.done.first();
            if (!result.isEmpty())
                QFile::remove(result);
            result = d.made;
            clip.path = d.made;
            clip.in = d.newIn;
            clip.duration = d.newDuration;
            clip.sourceUs = d.madeUs;
        }
        if (!result.isEmpty()) {
            const QString final = freePath(folder, QFileInfo(paths[i]).completeBaseName() + ' ' + name, "wav");
            if (!QFile::rename(result, final))
                result.clear();
            else
                result = final;
        }
        made << result;
    }
    return made;
}

}

bool ClipOps::processFilesLater(const QStringList &paths, const QVariantList &steps, const QString &folder, const QString &name)
{
    if (m_measuring || paths.isEmpty() || steps.isEmpty())
        return false;
    for (const QVariant &v : steps)
        if (!processOps().contains(v.toMap().value("op").toString()) || v.toMap().value("op").toString() == "matchEq")
            return false;
    QStringList files;
    QVector<qint64> durations;
    for (const QString &path : paths) {
        const MediaInfo *info = m_pool->info(path);
        if (info && info->hasAudio && info->durationUs > 0) {
            files << path;
            durations << info->durationUs;
        }
    }
    if (files.isEmpty())
        return false;
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher, files, name] {
        const QStringList made = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_cancel && *m_cancel;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        int added = 0;
        for (qsizetype i = 0; i < made.size() && i < files.size(); ++i)
            if (!made[i].isEmpty() && m_pool->addNow(made[i], m_pool->binOf(files[i])))
                ++added;
        emit audioProcessed(name, cancelled ? -1 : added);
    });
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), files, durations, steps, folder, name, progress] {
        return processFiles(state, files, durations, steps, folder, name, progress);
    }));
    return true;
}

bool ClipOps::previewAudioLater(int id, const QString &op, const QVariantMap &o, qint64 frame, double seconds)
{
    const TimelineState &now = m_timeline->state();
    const Clip *clip = now.find(id);
    if (m_previewing || !clip || clip->video || clip->kind != "media" || !processOps().contains(op))
        return false;
    // A window of the clip from `frame` (its start if outside it), up to
    // `seconds` long; In/Out and the options' range keep their places.
    TimelineState state = now;
    Clip *c = state.find(id);
    const qint64 at = frame > c->start && frame < c->end() ? frame : c->start;
    const qint64 offset = at - c->start;
    const qint64 length = std::max<qint64>(1, std::min<qint64>(c->duration - offset, qint64(std::ceil(seconds * state.fps()))));
    QVariantMap options = o;
    if (options.contains("fromSec")) {
        const double shift = double(offset) / state.fps();
        options["fromSec"] = options.value("fromSec").toDouble() - shift;
        options["toSec"] = options.value("toSec").toDouble() - shift;
    }
    c->in += offset;
    c->start += offset;
    c->duration = length;
    // Fades and Truncate Silence work on the whole clip; the window shows
    // its start, which is what they change first.
    const QString folder = Exporter::previewFolder() + QStringLiteral("/audio"); // the stills share the parent
    QDir(folder).removeRecursively();
    m_previewing = true;
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        const QString path = watcher->result();
        watcher->deleteLater();
        m_previewing = false;
        emit audioPreviewReady(path);
    });
    watcher->setFuture(QtConcurrent::run([state, id, op, options, folder] {
        const ProcessedBatch batch = processClips(state, {id}, op, options, folder, {});
        if (batch.done.isEmpty())
            return QString();
        // Just the window (the render keeps handles either side), as 16-bit
        // PCM, which every sound player takes.
        const ProcessedAudio &d = batch.done.first();
        const int rate = state.sampleRate();
        const qint64 first = state.framesToSamples(d.newIn), count = state.framesToSamples(d.newDuration);
        std::vector<float> sound(size_t(count) * 2);
        {
            AudioDecoder decoder(d.made, rate);
            for (qint64 at = 0; at < count; at += 8192)
                decoder.read(first + at, int(std::min<qint64>(8192, count - at)), sound.data() + size_t(at) * 2);
        }
        QFile::remove(d.made);
        // A new name each time, so a player holding the last one reloads.
        static std::atomic<int> serial{0};
        const QString path = QDir(folder).filePath(QStringLiteral("preview-%1.wav").arg(++serial));
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return QString();
        const uint32_t bytes = uint32_t(sound.size() * 2);
        auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char *>(&v), 4); };
        auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char *>(&v), 2); };
        file.write("RIFF", 4);
        u32(36 + bytes);
        file.write("WAVEfmt ", 8);
        u32(16);
        u16(1);
        u16(2);
        u32(uint32_t(rate));
        u32(uint32_t(rate) * 4);
        u16(4);
        u16(16);
        file.write("data", 4);
        u32(bytes);
        std::vector<int16_t> pcm(sound.size());
        for (size_t i = 0; i < sound.size(); ++i)
            pcm[i] = int16_t(std::lround(std::clamp(sound[i], -1.0f, 1.0f) * 32767.0f));
        file.write(reinterpret_cast<const char *>(pcm.data()), qint64(bytes));
        return file.commit() ? path : QString();
    }));
    return true;
}

void ClipOps::cancelTask()
{
    if (m_cancel)
        *m_cancel = true;
}

int ClipOps::applyProcessed(const QString &op, ProcessedBatch batch)
{
    const TimelineState &state = m_timeline->state();
    if (!batch.skipped.isEmpty())
        emit message(tr("Set the speed back to 100 % to process %1.").arg(batch.skipped.join(", ")));
    QVector<ProcessedAudio> done;
    for (const ProcessedAudio &d : batch.done) {
        if (m_pool->addNow(d.made, m_pool->binOf(d.original)))
            done.append(d);
        else
            batch.failed << QFileInfo(d.made).fileName();
    }
    for (const QString &f : batch.failed)
        emit message(tr("Couldn't write %1.").arg(f));
    if (done.isEmpty())
        return 0;
    QVariantMap rendered = m_pool->viewState("renderedFrom").toMap();
    for (const ProcessedAudio &d : done) {
        // Restore Unrendered adds the offset back and puts back what changed.
        QVariantMap from{{"path", d.original}, {"offsetUs", state.framesToUs(d.oldIn - d.newIn)}, {"offsetFrames", d.oldIn - d.newIn},
                         {"effects", d.effects}};
        if (d.newDuration != d.oldDuration)
            from.insert("duration", d.oldDuration);
        // What the stereo file changes about the clip's channels, for Restore.
        if (const Clip *c = state.find(d.id)) {
            from.insert("channels", c->channels);
            from.insert("sourceChannels", c->sourceChannels);
        }
        rendered.insert(d.made, from);
    }
    m_pool->setViewState("renderedFrom", rendered);
    static const QHash<QString, const char *> names{
        {"normalize", QT_TR_NOOP("Normalize")}, {"loudness", QT_TR_NOOP("Loudness Normalization")}, {"amplify", QT_TR_NOOP("Amplify")},
        {"reverse", QT_TR_NOOP("Reverse")}, {"fadeIn", QT_TR_NOOP("Fade In")}, {"fadeOut", QT_TR_NOOP("Fade Out")},
        {"studioFadeOut", QT_TR_NOOP("Studio Fade Out")}, {"adjustableFade", QT_TR_NOOP("Adjustable Fade")}, {"silence", QT_TR_NOOP("Silence Audio")},
        {"repair", QT_TR_NOOP("Repair")}, {"clipFix", QT_TR_NOOP("Clip Fix")}, {"dropouts", QT_TR_NOOP("Repair Dropouts")},
        {"removeDc", QT_TR_NOOP("Remove DC Offset")}, {"truncateSilence", QT_TR_NOOP("Truncate Silence")}, {"applyEffects", QT_TR_NOOP("Apply Audio Effects")},
        {"changeSpeed", QT_TR_NOOP("Change Speed")}, {"changeTempo", QT_TR_NOOP("Change Tempo")}, {"changePitch", QT_TR_NOOP("Change Pitch")},
        {"paulstretch", QT_TR_NOOP("Paulstretch")}, {"reverseReverb", QT_TR_NOOP("Reverse Reverb")}, {"matchEq", QT_TR_NOOP("Match EQ")}, {"spectralEdit", QT_TR_NOOP("Spectral Edit")}, {"bleep", QT_TR_NOOP("Bleep")}, {"wowFlutter", QT_TR_NOOP("Wow and Flutter Removal")}, {"spectralRepair", QT_TR_NOOP("Spectral Repair")}, {"drawSamples", QT_TR_NOOP("Draw Samples")},
        {"mono", QT_TR_NOOP("Mix to Mono")}, {"resample", QT_TR_NOOP("Resample")}};
    m_timeline->editWith(tr(names.value(op)), [&](TimelineState &next) {
        for (const ProcessedAudio &d : done) {
            Clip *c = next.find(d.id);
            if (!c || c->path != d.original)
                continue;
            const MediaInfo *made = m_pool->info(d.made);
            c->path = d.made;
            c->name = made ? made->name : QFileInfo(d.made).fileName();
            // Keys, clip markers and the hold stay on the same sound (they're
            // in the old file's frames); a reversed file plays them mirrored.
            if (op == QLatin1String("reverse")) {
                for (Effect &effect : c->effects)
                    for (Param &param : effect.params)
                        for (Keyframe &key : param.keys)
                            key.time = double(d.oldIn) + double(d.oldIn + d.oldDuration) - key.time;
            }
            TimelineState::moveSourceTime(*c, double(d.oldIn - d.newIn));
            c->in = d.newIn;
            c->headSec = c->tailSec = -1; // sample edges were in the old file's time
            // A longer result (Paulstretch, slower tempo): no further than
            // the next clip on the track, and linked partners keep the length.
            qint64 room = d.newDuration;
            for (const Clip &other : std::as_const(next.clips))
                if (other.track == c->track && other.id != c->id && other.start >= c->start + c->duration)
                    room = std::min(room, other.start - c->start);
            const bool grew = d.newDuration > d.oldDuration;
            c->duration = grew ? std::max<qint64>(c->duration, room) : d.newDuration;
            if (c->duration != d.oldDuration && c->link) {
                // The picture can't follow a changed sound: unlinked rather
                // than left at another length as if in sync.
                const int link = c->link;
                for (Clip &other : next.clips)
                    if (other.link == link && other.id != c->id)
                        other.link = 0;
                c->link = 0;
            }
            c->sourceUs = made ? made->durationUs : c->sourceUs;
            // The new file is stereo: whatever channel pick or layout the clip
            // had is in it already.
            c->channels = 0;
            c->sourceChannels = made && made->channels > 0 ? made->channels : 2;
            if (!d.effects.isEmpty())
                c->effects.erase(std::remove_if(c->effects.begin(), c->effects.end(), [](const Effect &e) {
                                     const EffectDef *def = effects::find(e.type);
                                     return def && !def->video && !def->intrinsic && e.enabled;
                                 }),
                                 c->effects.end());
        }
    });
    return int(done.size());
}

namespace {
// Where every chosen clip is silent at once, as sequence frame spans.
QVector<QPair<qint64, qint64>> silentSpans(const TimelineState &state, const QVariantList &ids, const QVariantMap &o)
{
    namespace ap = audioprocess;
    const int rate = state.sampleRate();
    const double threshold = o.value("threshold", -40.0).toDouble(), minDuration = o.value("minDuration", 0.5).toDouble();
    const qint64 padding = std::max<qint64>(0, std::llround(o.value("padding", 0.1).toDouble() * state.fps()));
    // Per frame: how many chosen clips cover it, and how many are silent there.
    struct Cover { qint64 from, to; QVector<QPair<qint64, qint64>> silent; };
    QVector<Cover> covers;
    qint64 lo = std::numeric_limits<qint64>::max(), hi = 0;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        int64_t first = 0, last = 0, before = 0, body = 0;
        // Found along the sound: no buffer the size of the clip.
        ap::SilenceFinder finder(rate, threshold, minDuration);
        if (!clipWindow(state, *clip, 0, &first, &last, &before, &body)
            || !readClipBlocks(state, *clip, first, last, [&](const float *samples, int n) { finder.add(samples, n); }))
            continue;
        const double speed = std::max(1e-6, clip->speed);
        auto frameOf = [&](int64_t sample) { return clip->start + qint64(std::llround(state.samplesToFrames(double(sample)) / speed)); };
        Cover c{clip->start, clip->end(), {}};
        for (const ap::Span &span : finder.finish()) {
            // Padding keeps a breath of the silence; not past the clip's own ends.
            const qint64 from = frameOf(span.from), to = frameOf(span.to);
            const qint64 a = from <= c.from ? c.from : from + padding, b = to >= c.to ? c.to : to - padding;
            if (b > a)
                c.silent.append({a, b});
        }
        lo = std::min(lo, c.from);
        hi = std::max(hi, c.to);
        covers.append(c);
    }
    if (covers.isEmpty() || hi <= lo)
        return {};
    std::vector<int> cover(size_t(hi - lo), 0), silent(size_t(hi - lo), 0);
    for (const Cover &c : std::as_const(covers)) {
        for (qint64 f = c.from; f < c.to; ++f)
            ++cover[size_t(f - lo)];
        for (const auto &span : c.silent)
            for (qint64 f = span.first; f < span.second; ++f)
                ++silent[size_t(f - lo)];
    }
    QVector<QPair<qint64, qint64>> spans;
    for (qint64 f = lo; f < hi;) {
        if (cover[size_t(f - lo)] > 0 && silent[size_t(f - lo)] == cover[size_t(f - lo)]) {
            const qint64 start = f;
            while (f < hi && cover[size_t(f - lo)] > 0 && silent[size_t(f - lo)] == cover[size_t(f - lo)])
                ++f;
            spans.append({start, f});
        } else {
            ++f;
        }
    }
    return spans;
}
}

int ClipOps::liftSilences(const QVector<QPair<qint64, qint64>> &spans, bool ripple)
{
    if (spans.isEmpty()) {
        emit message(tr("No silences found."));
        return 0;
    }
    int removed = 0;
    m_timeline->editWith(tr("Remove Silences"), [&](TimelineState &next) {
        // From the end, so the spans still ahead keep their place.
        for (auto it = spans.crbegin(); it != spans.crend(); ++it)
            if (next.lift(it->first, it->second, ripple))
                ++removed;
    });
    return removed;
}

int ClipOps::removeSilences(const QVariantList &ids, const QVariantMap &o)
{
    return liftSilences(silentSpans(m_timeline->state(), ids, o), o.value("ripple", true).toBool());
}

bool ClipOps::removeSilencesLater(const QVariantList &ids, const QVariantMap &o)
{
    QPointer<ClipOps> self(this);
    QThreadPool::globalInstance()->start([self, state = m_timeline->state(), ids, o] {
        const QVector<QPair<qint64, qint64>> spans = silentSpans(state, ids, o);
        QMetaObject::invokeMethod(qApp, [self, spans, ripple = o.value("ripple", true).toBool()] {
            if (self)
                emit self->silencesRemoved(self->liftSilences(spans, ripple));
        }, Qt::QueuedConnection);
    });
    return true;
}

QVector<Marker> ClipOps::findAudioMarkers(const TimelineState &state, const QVariantList &ids, const QString &op, const QVariantMap &o)
{
    namespace ap = audioprocess;
    const int rate = state.sampleRate();
    QVector<Marker> found;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        int64_t before = 0, body = 0;
        std::vector<float> all = readClip(state, *clip, 0, &before, &body);
        if (all.empty())
            continue;
        const double speed = std::max(1e-6, clip->speed);
        auto frameOf = [&](int64_t sample) { return clip->start + qint64(std::floor(state.samplesToFrames(double(sample)) / speed)); };
        auto add = [&](const ap::Span &s, const QString &name, int color) {
            Marker m;
            m.frame = frameOf(s.from);
            m.duration = std::max<qint64>(0, frameOf(s.to) - m.frame);
            m.name = name;
            m.color = color;
            found.append(m);
        };
        if (op == "clipping") {
            for (const ap::Span &s : ap::findClipping(all, o.value("startRun", 3).toInt(), o.value("stopRun", 3).toInt()))
                add(s, tr("Clipping"), 1);
        } else if (op == "sounds") {
            int n = 0;
            for (const ap::Span &s : ap::findSounds(all, rate, o.value("threshold", -30.0).toDouble(), o.value("minSilence", 1.0).toDouble(),
                                                     o.value("minSound", 0.1).toDouble()))
                add(s, tr("Sound %1").arg(++n), 0);
        } else if (op == "silences") {
            for (const ap::Span &s : ap::findSilences(all, rate, o.value("threshold", -40.0).toDouble(), o.value("minDuration", 1.0).toDouble()))
                add(s, tr("Silence"), 4);
        } else if (op == "clicks") {
            // The Automatic Click Remover's own detector (the clip's effect
            // when it has one, else its defaults), run with Output Clicks
            // Only: wherever it would repair something is a click.
            Effect declick = effects::make("declick");
            for (const Effect &e : clip->effects)
                if (e.type == "declick" && e.enabled)
                    declick = e;
            declick.params["clicksOnly"].value = 1;
            declick.params["clicksOnly"].keys.clear();
            const QVector<Effect> chain{declick};
            const int delay = AudioFx::latency(chain, 0, rate);
            std::vector<float> clicks = all;
            clicks.resize(all.size() + size_t(delay) * 2, 0.0f);
            AudioFx fx;
            for (size_t at = 0; at < clicks.size() / 2; at += 4096)
                fx.process(chain, 0, clicks.data() + at * 2, int(std::min<size_t>(4096, clicks.size() / 2 - at)), rate);
            // Repairs closer than 20 ms are one click.
            const int64_t join = rate / 50;
            int64_t from = -1, last = -1;
            for (int64_t i = delay; i < int64_t(clicks.size() / 2); ++i) {
                if (std::abs(clicks[size_t(i) * 2]) + std::abs(clicks[size_t(i) * 2 + 1]) < 1e-4f)
                    continue;
                const int64_t at = i - delay;
                // The clip's own ends (the sound cut off, then the padding
                // that flushes the detector) aren't clicks in the audio.
                if (at < rate / 100 || at >= int64_t(all.size() / 2) - rate / 100)
                    continue;
                if (from >= 0 && at - last > join) {
                    add({from, last + 1}, tr("Click"), 1);
                    from = -1;
                }
                if (from < 0)
                    from = at;
                last = at;
            }
            if (from >= 0)
                add({from, last + 1}, tr("Click"), 1);
        } else if (op == "beats") {
            for (int64_t at : ap::findBeats(all, rate, o.value("threshold", 65.0).toDouble()))
                add({at, at}, tr("Beat"), 6);
        }
    }
    return found;
}

int ClipOps::addAudioMarkers(const QVector<Marker> &found)
{
    if (found.isEmpty()) {
        emit message(tr("Nothing found."));
        return 0;
    }
    int added = 0;
    m_timeline->editWith(tr("Add Markers"), [&](TimelineState &next) {
        for (const Marker &m : std::as_const(found)) {
            if (next.markerAt(m.frame) >= 0)
                continue; // one marker per frame
            auto at = std::lower_bound(next.markers.begin(), next.markers.end(), m.frame, [](const Marker &a, qint64 f) { return a.frame < f; });
            next.markers.insert(at, m);
            ++added;
        }
    });
    return added;
}

int ClipOps::markAudio(const QVariantList &ids, const QString &op, const QVariantMap &o)
{
    return addAudioMarkers(findAudioMarkers(m_timeline->state(), ids, op, o));
}

bool ClipOps::markAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &o, const QString &name)
{
    if (m_measuring)
        return false;
    m_measuring = true;
    m_task = name;
    emit busyChanged();
    auto *watcher = new QFutureWatcher<QVector<Marker>>(this);
    const int sequence = m_timeline->activeSequence();
    connect(watcher, &QFutureWatcher<QVector<Marker>>::finished, this, [this, watcher, name, sequence] {
        const QVector<Marker> found = watcher->result();
        watcher->deleteLater();
        m_measuring = false;
        m_task.clear();
        emit busyChanged();
        // Markers found in one sequence don't go on another opened meanwhile.
        if (m_timeline->activeSequence() != sequence) {
            emit message(tr("The sequence changed while listening; open it and mark again."));
            emit audioMarked(name, 0);
            return;
        }
        emit audioMarked(name, addAudioMarkers(found));
    });
    watcher->setFuture(QtConcurrent::run([state = m_timeline->state(), ids, op, o] { return findAudioMarkers(state, ids, op, o); }));
    return true;
}

QVariantList ClipOps::levelHistogram(const QVariantList &ids)
{
    // Each clip's counts are kept (by file, range, channels and rate), and
    // the ones not known yet are read side by side: the Audio Process dialog
    // asks again on every selection change, and decoded every clip each time.
    const TimelineState &state = m_timeline->state();
    auto keyOf = [&](const Clip &clip) {
        return QStringLiteral("%1|%2|%3|%4|%5|%6").arg(clip.path).arg(clip.in).arg(clip.duration).arg(clip.channels).arg(clip.speed)
            .arg(state.sampleRate());
    };
    QVector<Clip> missing;
    QStringList keys;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        const QString key = keyOf(*clip);
        keys.append(key);
        if (!m_histograms.contains(key) && std::none_of(missing.cbegin(), missing.cend(), [&](const Clip &c) { return keyOf(c) == key; }))
            missing.append(*clip);
    }
    if (!missing.isEmpty()) {
        const QList<std::vector<qint64>> counted = QtConcurrent::blockingMapped<QList<std::vector<qint64>>>(missing, [state](const Clip &clip) {
            std::vector<qint64> counts(201, 0);
            int64_t first = 0, last = 0, before = 0, body = 0;
            // Counted along the sound: no buffer the size of the clip.
            if (clipWindow(state, clip, 0, &first, &last, &before, &body))
                readClipBlocks(state, clip, first, last, [&](const float *samples, int n) {
                    for (int i = 0; i < n * 2; ++i)
                        ++counts[size_t(std::min(200, int(std::abs(samples[i]) * 200)))];
                });
            return counts;
        });
        if (m_histograms.size() > 256)
            m_histograms.clear();
        for (int i = 0; i < missing.size(); ++i)
            m_histograms.insert(keyOf(missing[i]), counted[i]);
    }
    std::vector<qint64> counts(201, 0);
    for (const QString &key : std::as_const(keys)) {
        const std::vector<qint64> one = m_histograms.value(key);
        for (size_t i = 0; i < one.size() && i < counts.size(); ++i)
            counts[i] += one[i];
    }
    QVariantList list;
    for (qint64 c : counts)
        list.append(c);
    return list;
}

namespace {
QVariantMap statsFor(const TimelineState &state, const Clip *clip)
{
    if (!clip || clip->video || clip->kind != "media")
        return {};
    // Measured along the sound: no buffer the size of the clip.
    const int rate = state.sampleRate();
    int64_t first = 0, last = 0, before = 0, body = 0;
    audioprocess::StatsMeter levels(rate);
    audioprocess::CentroidMeter centroid(rate);
    audioprocess::TempoMeter tempo(rate);
    if (!clipWindow(state, *clip, 0, &first, &last, &before, &body)
        || !readClipBlocks(state, *clip, first, last, [&](const float *samples, int n) {
               levels.add(samples, n);
               centroid.add(samples, n);
               tempo.add(samples, n);
           }))
        return {};
    const audioprocess::Stats s = levels.result();
    return {{"peakDb", s.peakDb}, {"rmsDb", s.rmsDb}, {"dcLeft", s.dcLeft}, {"dcRight", s.dcRight}, {"lufs", s.lufs},
            {"truePeakDb", s.truePeakDb}, {"lra", s.lra}, {"clipped", qint64(s.clipped)}, {"seconds", double(last - first) / rate},
            {"centroidHz", centroid.result()}, {"bpm", tempo.result()}};
}
}

QVariantMap ClipOps::audioStats(int id)
{
    const TimelineState &state = m_timeline->state();
    return statsFor(state, state.find(id));
}

QVariantMap ClipOps::clipLoudness(int id)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(clip->path).arg(clip->in).arg(clip->duration).arg(clip->channels);
    if (auto it = m_loudness.constFind(key); it != m_loudness.cend())
        return it.value();
    m_loudness.insert(key, {});
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, key] {
        m_loudness.insert(key, watcher->result());
        watcher->deleteLater();
        emit loudnessMeasured();
    });
    watcher->setFuture(QtConcurrent::run([state, copy = *clip]() -> QVariantMap {
        // Metered along the sound (the same BS.1770 meter the statistics
        // use), not from a buffer of the whole clip.
        int64_t first = 0, last = 0, before = 0, body = 0;
        dsp::LoudnessMeter meter;
        meter.setup(state.sampleRate());
        if (!clipWindow(state, copy, 0, &first, &last, &before, &body)
            || !readClipBlocks(state, copy, first, last, [&](const float *samples, int n) { meter.run(samples, n); }))
            return {{"lufs", -120.0}, {"truePeakDb", -120.0}};
        return {{"lufs", meter.integrated()}, {"truePeakDb", meter.truePeakDb()}};
    }));
    return {};
}

namespace {
// The clip's sound over In/Out where they cover part of it, else all of it.
audioprocess::Buffer rangeOf(const TimelineState &state, const Clip &clip, int rate)
{
    // Only the part played between In and Out (or the clip), read straight
    // from the media: the clip with a second either side was read whole
    // before, to keep a slice of it.
    Q_UNUSED(rate);
    int64_t first = 0, last = 0, before = 0, body = 0;
    if (!clipWindow(state, clip, 0, &first, &last, &before, &body) || body <= 0)
        return {};
    int64_t from = 0, to = body;
    if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
        const qint64 a = std::max(clip.start, state.inPoint), b = std::min(clip.end(), state.outPoint);
        if (b > a) {
            from = state.framesToSamples(a - clip.start);
            to = std::min(body, int64_t(state.framesToSamples(b - clip.start)));
        }
    }
    if (to <= from)
        return {};
    audioprocess::Buffer out;
    out.reserve(size_t(to - from) * 2);
    if (!readClipBlocks(state, clip, first + before + from, first + before + to,
                        [&](const float *samples, int n) { out.insert(out.end(), samples, samples + size_t(n) * 2); }))
        return {};
    return out;
}
}

namespace {
QHash<int, Effect> speechEqFor(const TimelineState &state, const QVariantList &ids)
{
    const int rate = state.sampleRate();
    QHash<int, Effect> made;
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || clip->kind != "media")
            continue;
        const audioprocess::Buffer part = rangeOf(state, *clip, rate);
        if (part.empty())
            continue;
        const auto moves = audioprocess::speechEqMoves(audioprocess::plotSpectrum(part, 8192, audioprocess::WindowHann), rate);
        if (moves.empty())
            continue;
        Effect eq = effects::make("parametricEq");
        for (size_t m = 0; m < moves.size() && m < 5; ++m) {
            const QString n = QString::number(m + 1);
            eq.params["band" + n].value = 1;
            eq.params["type" + n].value = 0;
            eq.params["frequency" + n].value = std::round(moves[m].hz);
            eq.params["gain" + n].value = std::round(moves[m].db * 10) / 10;
            eq.params["q" + n].value = moves[m].q;
        }
        // The other bands stay flat.
        for (size_t m = moves.size(); m < 5; ++m)
            eq.params["gain" + QString::number(m + 1)].value = 0;
        made.insert(clip->id, eq);
    }
    return made;
}
}

int ClipOps::autoEqSpeech(const QVariantList &ids)
{
    const QHash<int, Effect> made = speechEqFor(m_timeline->state(), ids);
    if (made.isEmpty()) {
        emit message(tr("No mud or boxiness to take out."));
        return 0;
    }
    m_timeline->editWith(tr("Auto EQ for Speech"), [&](TimelineState &next) {
        for (auto it = made.cbegin(); it != made.cend(); ++it)
            if (Clip *clip = next.find(it.key()))
                clip->effects.append(it.value());
    });
    return int(made.size());
}

bool ClipOps::autoEqSpeechLater(const QVariantList &ids)
{
    QPointer<ClipOps> self(this);
    QThreadPool::globalInstance()->start([self, state = m_timeline->state(), ids] {
        const QHash<int, Effect> made = speechEqFor(state, ids);
        QMetaObject::invokeMethod(qApp, [self, made] {
            if (!self)
                return;
            if (made.isEmpty()) {
                emit self->message(tr("No mud or boxiness to take out."));
                emit self->autoEqDone(0);
                return;
            }
            int changed = 0;
            self->m_timeline->editWith(tr("Auto EQ for Speech"), [&](TimelineState &next) {
                for (auto it = made.cbegin(); it != made.cend(); ++it)
                    if (Clip *clip = next.find(it.key())) {
                        clip->effects.append(it.value());
                        ++changed;
                    }
            });
            emit self->autoEqDone(changed);
        }, Qt::QueuedConnection);
    });
    return true;
}

namespace {
QVariantMap spectrumFor(const TimelineState &state, const Clip *clip, int size, int window)
{
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const int rate = state.sampleRate();
    const audioprocess::Buffer part = rangeOf(state, *clip, rate);
    if (part.empty())
        return {};
    const std::vector<double> db = audioprocess::plotSpectrum(part, size, audioprocess::SpectrumWindow(std::clamp(window, 0, 4)));
    QVariantList list;
    list.reserve(qsizetype(db.size()));
    for (double v : db)
        list.append(std::round(v * 100) / 100);
    double peakDb = 0, cents = 0;
    const double peakHz = audioprocess::spectrumPeakHz(db, rate, &peakDb);
    const QString note = audioprocess::noteName(peakHz, &cents);
    return {{"db", list}, {"binHz", double(rate) / double((db.size() - 1) * 2)}, {"rate", rate},
            {"peakHz", peakHz}, {"peakDb", peakDb}, {"note", note}, {"cents", cents}};
}
}

QVariantMap ClipOps::audioSpectrum(int id, int size, int window)
{
    const TimelineState &state = m_timeline->state();
    return spectrumFor(state, state.find(id), size, window);
}

bool ClipOps::exportSpectrum(const QString &path, int id, int size, int window)
{
    const QVariantMap spectrum = audioSpectrum(id, size, window);
    return exportSpectrumData(path, spectrum.value("db").toList(), spectrum.value("binHz").toDouble());
}

bool ClipOps::exportSpectrumData(const QString &path, const QVariantList &db, double binHz)
{
    if (db.isEmpty())
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QByteArray text = "Frequency (Hz)\tLevel (dB)\n";
    for (qsizetype k = 1; k < db.size(); ++k)
        text += QByteArray::number(k * binHz, 'f', 6) + '\t' + QByteArray::number(db[k].toDouble(), 'f', 6) + '\n';
    file.write(text);
    return file.commit();
}

bool ClipOps::writeText(const QString &path, const QString &text)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(text.toUtf8());
    return file.commit();
}

namespace {
// Audacity's Contrast: the foreground (In/Out over the clip, or all of
// it) against the background (the clip's quietest second), in RMS dB;
// WCAG 2 (1.4.7) asks for speech 20 dB over what is behind it.
QVariantMap contrastFor(const TimelineState &state, const Clip *clip)
{
    if (!clip || clip->video || clip->kind != "media")
        return {};
    const int rate = state.sampleRate();
    int64_t before = 0, body = 0;
    const std::vector<float> all = readClip(state, *clip, rate, &before, &body);
    if (all.empty() || body <= 0)
        return {};
    const audioprocess::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
    int64_t from = 0, to = body;
    if (state.inPoint >= 0 && state.outPoint > state.inPoint) {
        const qint64 a = std::max(clip->start, state.inPoint), b = std::min(clip->end(), state.outPoint);
        if (b > a) {
            from = state.framesToSamples(a - clip->start);
            to = std::min(body, int64_t(state.framesToSamples(b - clip->start)));
        }
    }
    const int64_t quiet = audioprocess::quietest(part, rate, 1.0);
    if (quiet < 0 || to <= from)
        return {};
    const int64_t quietEnd = std::min(body, quiet + rate);
    const audioprocess::Buffer fg(part.begin() + ptrdiff_t(from) * 2, part.begin() + ptrdiff_t(to) * 2);
    const audioprocess::Buffer bg(part.begin() + ptrdiff_t(quiet) * 2, part.begin() + ptrdiff_t(quietEnd) * 2);
    auto rmsDb = [](const audioprocess::Buffer &b) {
        double sum = 0;
        for (float x : b) sum += double(x) * x;
        return 10 * std::log10(std::max(sum / double(std::max<size_t>(1, b.size())), 1e-20));
    };
    const double difference = audioprocess::contrastDb(fg, bg);
    return {{"foregroundDb", rmsDb(fg)}, {"backgroundDb", rmsDb(bg)}, {"differenceDb", difference}, {"passes", difference >= 20},
            {"backgroundStart", double(quiet) / rate}};
}
}

QVariantMap ClipOps::audioContrast(int id)
{
    const TimelineState &state = m_timeline->state();
    return contrastFor(state, state.find(id));
}

bool ClipOps::analyzeAudioLater(const QString &kind, int id, const QVariantMap &options)
{
    const TimelineState &state = m_timeline->state();
    const Clip *clip = state.find(id);
    if (!clip || (kind != "stats" && kind != "spectrum" && kind != "contrast"))
        return false;
    QPointer<ClipOps> self(this);
    const int size = options.value("size", 4096).toInt(), window = options.value("window", 0).toInt();
    QThreadPool::globalInstance()->start([self, kind, id, state, copy = *clip, size, window] {
        const QVariantMap result = kind == "stats" ? statsFor(state, &copy)
                                   : kind == "spectrum" ? spectrumFor(state, &copy, size, window)
                                                        : contrastFor(state, &copy);
        QMetaObject::invokeMethod(qApp, [self, kind, id, result] {
            if (self)
                emit self->audioAnalyzed(kind, id, result);
        }, Qt::QueuedConnection);
    });
    return true;
}

std::vector<float> ClipOps::generate(const QString &kind, const QVariantMap &o, int rate)
{
    namespace ap = audioprocess;
    const double seconds = std::clamp(o.value("seconds", 30.0).toDouble(), 0.01, 3600.0);
    const int64_t n = int64_t(seconds * rate);
    const double amplitude = std::clamp(o.value("amplitude", 0.8).toDouble(), 0.0, 1.0);
    const ap::Wave wave = ap::Wave(std::clamp(o.value("wave", 0).toInt(), 0, 6));
    // An envelope when any of its times is given (attack/decay/release in ms).
    auto shaped = [&](ap::Buffer b) {
        if (o.contains("attack") || o.contains("decay") || o.contains("release"))
            ap::applyAdsr(b, rate, o.value("attack", 0.0).toDouble(), o.value("decay", 0.0).toDouble(), o.value("sustain", 1.0).toDouble(),
                          o.value("release", 0.0).toDouble());
        return b;
    };
    if (kind == "tone")
        return shaped(ap::tone(rate, n, wave, o.value("hz", 440.0).toDouble(), amplitude));
    if (kind == "chirp")
        return shaped(ap::chirp(rate, n, wave, o.value("fromHz", 440.0).toDouble(), o.value("toHz", 1320.0).toDouble(),
                                o.value("fromAmplitude", amplitude).toDouble(), o.value("toAmplitude", amplitude).toDouble(),
                                o.value("logarithmic", false).toBool()));
    if (kind == "noise")
        return ap::noise(rate, n, ap::Noise(std::clamp(o.value("type", 0).toInt(), 0, 2)), amplitude, uint32_t(o.value("seed", 1).toUInt()));
    if (kind == "dtmf")
        return ap::dtmf(rate, o.value("digits", "0123456789").toString(), seconds, o.value("duty", 55.0).toDouble(), amplitude);
    if (kind == "rhythm")
        return ap::rhythm(rate, o.value("bpm", 120.0).toDouble(), o.value("beats", 4).toInt(), o.value("bars", 16).toInt(), o.value("sound", 0).toInt(), amplitude);
    if (kind == "pluck")
        return ap::pluck(rate, o.value("hz", 220.0).toDouble(), seconds, amplitude);
    if (kind == "risset")
        return ap::rissetDrum(rate, o.value("hz", 100.0).toDouble(), seconds, o.value("decay", 2.0).toDouble(), o.value("centerHz", 500.0).toDouble(),
                              o.value("width", 400.0).toDouble(), o.value("noiseMix", 0.25).toDouble(), amplitude);
    if (kind == "silence")
        return std::vector<float>(size_t(n) * 2, 0.0f);
    if (kind == "speech")
        return ap::speech(o.value("text").toString(), o.value("voice").toString(), o.value("pace", 180).toInt(), rate);
    if (kind == "roomTone")
        return ap::roomTone({}, rate, n, false, o.value("level", -50.0).toDouble(), uint32_t(o.value("seed", 1).toUInt()));
    if (kind == "countdown")
        return ap::countdown(rate, o.value("seconds", 2.0).toDouble(), o.value("beeps", 1).toInt(), o.value("fps", 24.0).toDouble(),
                             o.value("hz", 1000.0).toDouble(), o.value("level", -20.0).toDouble());
    return {};
}

std::vector<float> ClipOps::synthesize(const TimelineState &state, const QString &kind, const QVariantMap &options)
{
    const int rate = state.sampleRate();
    std::vector<float> sound;
    const Clip *source = kind == "roomTone" ? state.find(options.value("source", -1).toInt()) : nullptr;
    if (source && !source->video && source->kind == "media") {
        // Room tone from a clip's own quietest second.
        int64_t before = 0, body = 0;
        const std::vector<float> all = readClip(state, *source, rate, &before, &body);
        if (all.empty() || body <= 0) // its In past the (shorter, relinked) file's end
            return {};
        const audioprocess::Buffer part(all.begin() + ptrdiff_t(before) * 2, all.begin() + ptrdiff_t(before + body) * 2);
        const double seconds = std::clamp(options.value("seconds", 30.0).toDouble(), 0.01, 3600.0);
        sound = audioprocess::roomTone(part, rate, int64_t(seconds * rate), options.value("matchLevel", true).toBool(),
                                       options.value("level", -50.0).toDouble(), uint32_t(options.value("seed", 1).toUInt()));
    } else {
        sound = generate(kind, options, rate);
    }
    return sound;
}

QString ClipOps::generatedName(const QString &kind)
{
    static const QHash<QString, const char *> names{{"tone", QT_TR_NOOP("Tone")}, {"chirp", QT_TR_NOOP("Chirp")}, {"noise", QT_TR_NOOP("Noise")},
                                                     {"dtmf", QT_TR_NOOP("DTMF Tones")}, {"rhythm", QT_TR_NOOP("Rhythm Track")}, {"pluck", QT_TR_NOOP("Pluck")},
                                                     {"risset", QT_TR_NOOP("Risset Drum")}, {"silence", QT_TR_NOOP("Silence")},
                                                     {"roomTone", QT_TR_NOOP("Room Tone")}, {"countdown", QT_TR_NOOP("Countdown")},
                                                     {"speech", QT_TR_NOOP("Speech")}};
    return tr(names.value(kind));
}

QString ClipOps::generateAudio(const QString &kind, const QVariantMap &options, const QString &folder, int bin)
{
    const TimelineState &state = m_timeline->state();
    const std::vector<float> sound = synthesize(state, kind, options);
    if (sound.empty())
        return {};
    QDir().mkpath(folder);
    const QString path = freePath(folder, generatedName(kind), "wav");
    if (!audioprocess::writeWav(path, sound, state.sampleRate()) || !m_pool->addNow(path, bin)) {
        emit message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
        return {};
    }
    return path;
}

bool ClipOps::generateAudioLater(const QString &kind, const QVariantMap &options, const QString &folder, int bin)
{
    QDir().mkpath(folder);
    // The name is taken now, on the GUI thread, so two quick generates
    // don't pick the same one.
    const QString path = freePath(folder, generatedName(kind), "wav");
    QFile reserve(path);
    if (!reserve.open(QIODevice::WriteOnly))
        return false;
    reserve.close();
    QPointer<ClipOps> self(this);
    QThreadPool::globalInstance()->start([self, state = m_timeline->state(), kind, options, path, bin] {
        const std::vector<float> sound = synthesize(state, kind, options);
        const bool written = !sound.empty() && audioprocess::writeWav(path, sound, state.sampleRate());
        if (!written)
            QFile::remove(path);
        QMetaObject::invokeMethod(qApp, [self, path, bin, written] {
            if (!self)
                return;
            if (!written) {
                emit self->message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
                emit self->audioGenerated(QString());
                return;
            }
            self->m_pool->importFiles({path}, bin, 0); // probed on the pool's workers
            emit self->audioGenerated(path);
        }, Qt::QueuedConnection);
    });
    return true;
}

int ClipOps::alignClips(const QVariantList &ids, const QString &mode, qint64 cursor)
{
    static const QStringList modes{"startToZero", "startToCursor", "endToCursor", "together", "endToEnd"};
    if (!modes.contains(mode))
        return 0;
    const TimelineState &state = m_timeline->state();
    struct Block { QList<int> ids; qint64 from = std::numeric_limits<qint64>::max(), to = 0; };
    QMap<int, Block> blocks; // by display row
    const QVector<int> order = state.displayOrder();
    for (const QVariant &v : ids) {
        const Clip *clip = state.find(v.toInt());
        if (!clip || clip->video || blocks.value(order.indexOf(clip->track)).ids.contains(clip->id))
            continue;
        Block &b = blocks[order.indexOf(clip->track)];
        b.ids.append(clip->id);
        b.from = std::min(b.from, clip->start);
        b.to = std::max(b.to, clip->end());
    }
    if (blocks.isEmpty())
        return 0;
    qint64 earliest = std::numeric_limits<qint64>::max();
    for (const Block &b : std::as_const(blocks))
        earliest = std::min(earliest, b.from);
    QVector<QPair<QList<int>, qint64>> moves;
    qint64 next = earliest;
    for (const Block &b : std::as_const(blocks)) {
        qint64 to = b.from;
        if (mode == "startToZero")
            to = 0;
        else if (mode == "startToCursor")
            to = cursor;
        else if (mode == "endToCursor")
            to = cursor - (b.to - b.from);
        else if (mode == "together")
            to = earliest;
        else { // endToEnd
            to = next;
            next = to + (b.to - b.from);
        }
        to = std::max<qint64>(0, to);
        if (to != b.from)
            moves.append({b.ids, to - b.from});
    }
    if (moves.isEmpty())
        return 0;
    int moved = 0;
    m_timeline->editWith(tr("Align Tracks"), [&](TimelineState &st) {
        // Linked pictures move with their sound (aligning a camera's audio
        // left its video behind, out of sync).
        for (const auto &m : std::as_const(moves))
            moved += st.move(st.withLinked(m.first), m.second, 0) ? 1 : 0;
    });
    return moved;
}

int ClipOps::trimToRange(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    const qint64 from = state.inPoint, to = state.outPoint;
    if (from < 0 || to <= from) {
        emit message(tr("Set In and Out around the part to keep."));
        return 0;
    }
    QList<int> chosen;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && !chosen.contains(clip->id))
            chosen.append(clip->id);
    int changed = 0;
    m_timeline->editWith(tr("Trim Audio"), [&](TimelineState &next) {
        QList<int> outside;
        for (const int id : std::as_const(chosen)) {
            const Clip *clip = next.find(id);
            if (!clip)
                continue;
            if (clip->end() <= from || clip->start >= to) {
                outside.append(id);
                continue;
            }
            bool did = false;
            if (clip->start < from)
                did |= next.trim(id, true, from - clip->start, false);
            clip = next.find(id);
            if (clip && clip->end() > to)
                did |= next.trim(id, false, to - clip->end(), false);
            changed += did ? 1 : 0;
        }
        if (!outside.isEmpty() && next.remove(outside, false))
            changed += int(outside.size());
    });
    return changed;
}

QVariantList ClipOps::duplicateToNewTrack(const QVariantList &ids)
{
    const TimelineState &state = m_timeline->state();
    const bool ranged = state.inPoint >= 0 && state.outPoint > state.inPoint;
    const qint64 from = ranged ? state.inPoint : std::numeric_limits<qint64>::min();
    const qint64 to = ranged ? state.outPoint : std::numeric_limits<qint64>::max();
    QMap<int, QList<int>> byTrack;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && clip->end() > from && clip->start < to
            && !byTrack.value(clip->track).contains(clip->id))
            byTrack[clip->track].append(clip->id);
    if (byTrack.isEmpty())
        return {};
    QVariantList made;
    m_timeline->editWith(tr("Duplicate to New Track"), [&](TimelineState &next) {
        for (auto it = byTrack.cbegin(); it != byTrack.cend(); ++it) {
            if (next.tracks.size() >= 64)
                break;
            Track track = next.tracks[it.key()];
            track.solo = false;
            track.locked = false;
            track.frozen.clear(); // the copy plays its clips, not the original's frozen render
            if (!track.name.isEmpty())
                track.name = tr("%1 Copy").arg(track.name);
            next.tracks.append(track);
            const int index = int(next.tracks.size()) - 1;
            for (const int id : it.value()) {
                Clip copy = *next.find(id);
                copy.id = next.nextId++;
                copy.link = 0;
                copy.track = index;
                next.clips.append(copy);
                if (copy.start < from)
                    next.trim(copy.id, true, from - copy.start, false);
                if (const Clip *c = next.find(copy.id); c && c->end() > to)
                    next.trim(copy.id, false, to - c->end(), false);
            }
            made.append(index);
        }
    });
    return made;
}

bool ClipOps::crossfadeTracks(const QVariantList &ids, const QString &type)
{
    const TimelineState &state = m_timeline->state();
    QVector<const Clip *> chosen;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video && !chosen.contains(clip))
            chosen.append(clip);
    // The best overlapping pair on two tracks: the longest overlap.
    const Clip *out = nullptr, *in = nullptr;
    qint64 best = 0;
    for (const Clip *a : std::as_const(chosen))
        for (const Clip *b : std::as_const(chosen)) {
            if (a->track == b->track || a->start > b->start || (a->start == b->start && a->id > b->id))
                continue;
            const qint64 overlap = std::min(a->end(), b->end()) - b->start;
            if (overlap > best) {
                best = overlap;
                out = a;
                in = b;
            }
        }
    if (!out || !in) {
        emit message(tr("Select two audio clips on different tracks that overlap."));
        return false;
    }
    const int outId = out->id, inId = in->id;
    const qint64 length = best;
    return m_timeline->editWith(tr("Crossfade Tracks"), [&](TimelineState &next) {
        // Ends of a fade sit at the clip's ends, so the outgoing one fades
        // over its last `length` frames only when it ends inside the other.
        const Clip *a = next.find(outId);
        if (a && a->end() <= next.find(inId)->end())
            next.setTransition(outId, false, length, type);
        next.setTransition(inId, true, length, type);
    });
}

namespace {

// Freeze Track's render: the track alone, fader, pan, sends and the Mix
// flat, from the sequence start to its last clip plus a ringing tail,
// streamed to a float WAV a block at a time (memory stays one block).
QString renderFrozen(SequenceSet scene, int track, const QString &folder, const QString &base, const std::function<bool(double)> &progress)
{
    TimelineState &solo = scene.sequences[scene.root];
    qint64 end = 0;
    for (const Clip &clip : std::as_const(solo.clips))
        if (clip.track == track)
            end = std::max(end, clip.end());
    for (int t = 0; t < solo.tracks.size(); ++t) {
        Track &k = solo.tracks[t];
        k.solo = false;
        if (!k.video && t != track)
            k.muted = true;
    }
    Track &only = solo.tracks[track];
    only.muted = false;
    only.volume = 0;
    only.volumeAuto = Param();
    only.pan = 0;
    only.panAuto = Param();
    only.automation = "off";
    only.output = -1;
    only.sends.clear();
    if (only.kind == "mono")
        only.kind.clear(); // the sum to mono stays live, after the render
    solo.masterVolume = 0;
    solo.masterAutomation = "off";
    const int rate = solo.sampleRate();
    const qint64 last = solo.framesToSamples(end) + 3 * qint64(rate);
    // A WAV's sizes are 32-bit: the float stereo data (and its 36-byte
    // header) must fit 4 GiB (3 h at 96 kHz wrapped and read back truncated).
    if (end <= 0 || last > qint64(rate) * 3 * 3600 || last * 2 * qint64(sizeof(float)) + 36 > qint64(UINT32_MAX))
        return {};
    // The pan law's center loss comes back out: playback pans again.
    const QString &law = solo.settings.panLaw;
    double left = 1, right = 1;
    dsp::panGains(0, law == QLatin1String("-3") ? 1 : law == QLatin1String("-4.5") ? 2 : law == QLatin1String("-6") ? 3 : 0, left, right);
    QDir().mkpath(folder);
    const QString path = freePath(folder, base, "wav");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    const uint32_t dataBytes = uint32_t(last * 2 * qint64(sizeof(float)));
    auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char *>(&v), 4); };
    auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char *>(&v), 2); };
    file.write("RIFF", 4);
    u32(36 + dataBytes);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(3);
    u16(2);
    u32(uint32_t(rate));
    u32(uint32_t(rate) * 8);
    u16(8);
    u16(32);
    file.write("data", 4);
    u32(dataBytes);
    RenderOptions options;
    options.usePreviews = false;
    Compositor compositor(options);
    constexpr int block = 4800;
    std::vector<float> chunk(size_t(block) * 2);
    for (qint64 at = 0; at < last; at += block) {
        const int n = int(std::min<qint64>(block, last - at));
        std::fill(chunk.begin(), chunk.end(), 0.0f);
        compositor.mixAudio(scene, at, n, chunk.data(), nullptr, 2);
        for (int i = 0; i < n; ++i) {
            chunk[size_t(i) * 2] = left > 0 ? float(chunk[size_t(i) * 2] / left) : 0.0f;
            chunk[size_t(i) * 2 + 1] = right > 0 ? float(chunk[size_t(i) * 2 + 1] / right) : 0.0f;
        }
        file.write(reinterpret_cast<const char *>(chunk.data()), qint64(n) * 2 * qint64(sizeof(float)));
        if (progress && !progress(double(at + n) / double(last))) {
            file.cancelWriting();
            return {};
        }
    }
    return file.commit() ? path : QString();
}

}

bool ClipOps::freezeTrackLater(int track, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    if (m_measuring || !state.validTrack(track) || state.tracks[track].video || !state.tracks[track].frozen.isEmpty())
        return false;
    const Track &t = state.tracks[track];
    if (t.kind == "5.1" || t.kind == "adaptive") {
        emit message(tr("5.1 and Adaptive tracks can't be frozen."));
        return false;
    }
    if (std::none_of(state.clips.begin(), state.clips.end(), [&](const Clip &c) { return c.track == track; })) {
        emit message(tr("Nothing on %1 to freeze.").arg(state.trackName(track)));
        return false;
    }
    const QString name = tr("Freeze %1").arg(state.trackName(track));
    m_measuring = true;
    m_task = name;
    m_progress = 0;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    emit busyChanged();
    emit progressChanged();
    // The sequence and its track layout as they were, so a tab switch or
    // added/removed tracks while it rendered can't freeze another track.
    const int sequence = m_timeline->activeSequence();
    const int trackCount = int(state.tracks.size());
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, track, name, sequence, trackCount] {
        const QString path = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_cancel && *m_cancel;
        m_measuring = false;
        m_task.clear();
        m_progress = -1;
        m_cancel.reset();
        emit busyChanged();
        emit progressChanged();
        if (path.isEmpty()) {
            if (!cancelled)
                emit message(tr("Couldn't freeze the track."));
            emit audioProcessed(name, cancelled ? -1 : 0);
            return;
        }
        if (m_timeline->activeSequence() != sequence || m_timeline->state().tracks.size() != trackCount) {
            emit message(tr("The tracks changed while freezing; freeze again."));
            emit audioProcessed(name, 0);
            return;
        }
        const bool done = m_timeline->editWith(tr("Freeze Track"), [&](TimelineState &next) {
            if (next.validTrack(track))
                next.tracks[track].frozen = path;
        });
        emit audioProcessed(name, done ? 1 : 0);
    });
    QPointer<ClipOps> self(this);
    auto cancel = m_cancel;
    auto last = std::make_shared<int>(-1);
    auto progress = [self, cancel, last](double f) {
        const int step = int(f * 100);
        if (step != *last) {
            *last = step;
            QMetaObject::invokeMethod(self, [self, f] {
                if (self && self->m_progress >= 0) {
                    self->m_progress = f;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
        }
        return !*cancel;
    };
    const QString base = tr("%1 Frozen").arg(state.trackName(track));
    watcher->setFuture(QtConcurrent::run([scene = m_timeline->scene(), track, folder, base, progress] {
        return renderFrozen(scene, track, folder, base, progress);
    }));
    return true;
}

bool ClipOps::unfreezeTrack(int track)
{
    const TimelineState &state = m_timeline->state();
    if (!state.validTrack(track) || state.tracks[track].frozen.isEmpty())
        return false;
    return m_timeline->editWith(tr("Unfreeze Track"), [&](TimelineState &next) { next.tracks[track].frozen.clear(); });
}

bool ClipOps::mixAndRenderLater(const QVariantList &ids, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    QSet<int> tracks;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video)
            tracks.insert(clip->track);
    if (tracks.isEmpty()) {
        emit message(tr("Select audio clips on the tracks to mix."));
        return false;
    }
    SequenceSet scene = m_timeline->scene();
    TimelineState &solo = scene.sequences[scene.root];
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    QVector<Clip> kept;
    for (const Clip &clip : std::as_const(solo.clips))
        if (!clip.video && tracks.contains(clip.track)) {
            kept.append(clip);
            from = std::min(from, clip.start);
            to = std::max(to, clip.end());
        }
    solo.clips = kept;
    for (Track &t : solo.tracks)
        t.solo = false;
    solo.masterVolume = 0;
    solo.masterAutomation = "off";
    if (to <= from)
        return false;
    QDir().mkpath(folder);
    const QString path = freePath(folder, tr("Mix"), "wav");
    QFile reserve(path);
    if (!reserve.open(QIODevice::WriteOnly))
        return false;
    reserve.close();
    QPointer<ClipOps> self(this);
    // The mix (the whole span through the compositor) and the WAV on a
    // worker; probed and placed on the GUI thread.
    QThreadPool::globalInstance()->start([self, scene, from, to, path, rate = state.sampleRate()] {
        const TimelineState &solo = scene.sequences[scene.root];
        const qint64 first = solo.framesToSamples(from), last = solo.framesToSamples(to);
        audioprocess::Buffer sound(size_t(last - first) * 2, 0.0f);
        Compositor compositor;
        constexpr int block = 4800;
        for (qint64 at = first; at < last; at += block)
            compositor.mixAudio(scene, at, int(std::min<qint64>(block, last - at)), sound.data() + size_t(at - first) * 2);
        const bool written = audioprocess::writeWav(path, sound, rate);
        const MediaInfo info = written ? MediaInfo::probe(path) : MediaInfo();
        if (!written)
            QFile::remove(path);
        QMetaObject::invokeMethod(qApp, [self, path, info, from, written] {
            if (!self)
                return;
            if (!written || !info.valid || !self->m_pool->addProbed(info, 0)) {
                emit self->message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
                emit self->mixRendered(-1);
                return;
            }
            int made = -1;
            self->m_timeline->editWith(tr("Mix and Render"), [&](TimelineState &next) {
                if (!next.addTrack(false))
                    return;
                Track &track = next.tracks.last();
                track.name = tr("Mix");
                for (const int id : next.place(info, -1, -1, from, -1, int(next.tracks.size()) - 1, false, false, true))
                    made = id;
            });
            emit self->mixRendered(made);
        }, Qt::QueuedConnection);
    });
    return true;
}

int ClipOps::mixAndRender(const QVariantList &ids, const QString &folder)
{
    const TimelineState &state = m_timeline->state();
    QSet<int> tracks;
    for (const QVariant &v : ids)
        if (const Clip *clip = state.find(v.toInt()); clip && !clip->video)
            tracks.insert(clip->track);
    if (tracks.isEmpty()) {
        emit message(tr("Select audio clips on the tracks to mix."));
        return -1;
    }
    // The sequence with only those tracks sounding, the master flat.
    SequenceSet scene = m_timeline->scene();
    TimelineState &solo = scene.sequences[scene.root];
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    QVector<Clip> kept;
    for (const Clip &clip : std::as_const(solo.clips))
        if (!clip.video && tracks.contains(clip.track)) {
            kept.append(clip);
            from = std::min(from, clip.start);
            to = std::max(to, clip.end());
        }
    solo.clips = kept;
    for (Track &t : solo.tracks)
        t.solo = false;
    solo.masterVolume = 0;
    solo.masterAutomation = "off";
    if (to <= from)
        return -1;
    const int rate = state.sampleRate();
    const qint64 first = solo.framesToSamples(from), last = solo.framesToSamples(to);
    audioprocess::Buffer sound(size_t(last - first) * 2, 0.0f);
    Compositor compositor;
    constexpr int block = 4800;
    for (qint64 at = first; at < last; at += block) {
        const int n = int(std::min<qint64>(block, last - at));
        compositor.mixAudio(scene, at, n, sound.data() + size_t(at - first) * 2);
    }
    QDir().mkpath(folder);
    const QString path = freePath(folder, tr("Mix"), "wav");
    if (!audioprocess::writeWav(path, sound, rate) || !m_pool->addNow(path, 0)) {
        emit message(tr("Couldn't write %1.").arg(QFileInfo(path).fileName()));
        return -1;
    }
    const MediaInfo *info = m_pool->info(path);
    if (!info || !info->valid)
        return -1;
    int made = -1;
    m_timeline->editWith(tr("Mix and Render"), [&](TimelineState &next) {
        if (!next.addTrack(false))
            return;
        Track &track = next.tracks.last();
        track.name = tr("Mix");
        for (const int id : next.place(*info, -1, -1, from, -1, int(next.tracks.size()) - 1, false, false, true))
            made = id;
    });
    return made;
}

#include "audiofeed.h"
#include "parallel.h"
#include "audiorack.h"
#include "audiodsp.h"
#include "audiotap.h"
#include "srtstream.h"

#include "ffmpeg.h"

#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstring>

// ---- Shuttle ------------------------------------------------------------------------

void ShuttleReader::reset(double position)
{
    m_position = position;
    m_tail.assign(size_t(kChunk) * 2, 0.0f);
}

void ShuttleReader::next(double speed, bool keepPitch, const Fetch &fetch, float *out)
{
    if (m_tail.size() != size_t(kChunk) * 2)
        m_tail.assign(size_t(kChunk) * 2, 0.0f);
    if (keepPitch) {
        // One grain of two chunks per call, read forward at the current
        // position; its first half overlaps the last grain's second half.
        // Hann windows at 50% overlap add up to one, so a steady sound stays
        // steady.
        constexpr int grain = kChunk * 2;
        m_source.resize(size_t(grain) * 2);
        fetch(qint64(std::floor(m_position)), grain, m_source.data());
        for (int i = 0; i < grain; ++i) {
            const float w = float(0.5 - 0.5 * std::cos(2 * M_PI * i / grain));
            m_source[size_t(i) * 2] *= w;
            m_source[size_t(i) * 2 + 1] *= w;
        }
        for (int i = 0; i < kChunk * 2; ++i)
            out[i] = m_tail[size_t(i)] + m_source[size_t(i)];
        std::memcpy(m_tail.data(), m_source.data() + size_t(kChunk) * 2, size_t(kChunk) * 2 * sizeof(float));
    } else {
        // Varispeed: the span the chunk covers in the source, read in one go
        // and interpolated, backwards when the speed is negative.
        const double span = std::abs(speed) * kChunk;
        const int need = int(std::ceil(span)) + 2;
        const double from = speed >= 0 ? m_position : m_position - span;
        const qint64 first = qint64(std::floor(from));
        m_source.resize(size_t(need) * 2);
        fetch(first, need, m_source.data());
        for (int i = 0; i < kChunk; ++i) {
            const double at = m_position + i * speed - double(first);
            const int a = qBound(0, int(at), need - 1), b = qMin(a + 1, need - 1);
            const float f = float(qBound(0.0, at - a, 1.0));
            out[i * 2] = m_source[size_t(a) * 2] * (1 - f) + m_source[size_t(b) * 2] * f;
            out[i * 2 + 1] = m_source[size_t(a) * 2 + 1] * (1 - f) + m_source[size_t(b) * 2 + 1] * f;
        }
    }
    m_position += speed * kChunk;
}

// ---- Feed ---------------------------------------------------------------------------

AudioFeed::AudioFeed(bool floatSamples, const AudioOutputOptions &options, QObject *parent)
    : QIODevice(parent), m_float(floatSamples), m_options(options)
{
    m_thread = std::thread([this] { produce(); });
}

AudioFeed::~AudioFeed()
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_thread.join();
    swr_free(&m_swr);
}

void AudioFeed::start(const SequenceSet &scene, qint64 sample, double speed)
{
    std::lock_guard lock(m_mutex);
    m_scene = scene;
    m_next = sample;
    m_speed = speed == 0 ? 1 : speed;
    m_buffer.clear();
    m_read = 0;
    m_active = true;
    m_limit = -1;
    ++m_generation;
    m_opening = true;
    m_openingSkip = 0;
    m_wake.notify_all();
    // No waiting for a prebuffer here: this runs on the GUI thread, and
    // mixing the first chunk can take a quarter second while clips open.
    // readData() keeps the opening in sync instead (m_opening).
}

void AudioFeed::update(const SequenceSet &scene)
{
    std::lock_guard lock(m_mutex);
    m_scene = scene;
    m_wake.notify_all();
}

void AudioFeed::setLoop(qint64 from, qint64 to)
{
    std::lock_guard lock(m_mutex);
    m_loopFrom = from;
    m_loopTo = to > from ? to : -1;
}

// 128 samples (under 3 ms) down into the seam and back up out of it.
void AudioFeed::loopFades(float *stereo, int count, qint64 at, qint64 from, qint64 to, int stride)
{
    constexpr qint64 kFade = 128;
    for (int i = 0; i < count; ++i) {
        // Where this sample comes from in the sequence, wrapped.
        qint64 pos = at + i;
        if (pos >= to)
            pos = from + (pos - to) % (to - from);
        if (pos < from)
            continue;
        const qint64 toEnd = to - pos, fromStart = pos - from;
        const float g = float(std::min<qint64>({kFade, toEnd, fromStart + 1})) / float(kFade);
        if (g < 1.0f) {
            for (int c = 0; c < stride; ++c)
                stereo[i * stride + c] *= g;
        }
    }
}

void AudioFeed::burst(const SequenceSet &scene, qint64 sample, qint64 count)
{
    std::lock_guard lock(m_mutex);
    m_scene = scene;
    m_next = sample;
    m_speed = 1;
    m_buffer.clear();
    m_read = 0;
    m_active = true;
    m_limit = count;
    ++m_generation;
    m_wake.notify_all();
}

void AudioFeed::stop()
{
    std::lock_guard lock(m_mutex);
    m_limit = -1;
    m_active = false;
    ++m_generation;
    m_buffer.clear();
    m_read = 0;
}

void AudioFeed::releaseMedia()
{
    {
        std::lock_guard lock(m_mutex);
        m_limit = -1;
        m_active = false;
        ++m_generation;
        m_scene = {};
        m_buffer.clear();
        m_buffer.shrink_to_fit();
        m_read = 0;
        m_releaseDecoders = true;
    }
    m_wake.notify_all();
}

float AudioFeed::takePeak(int channel)
{
    std::lock_guard lock(m_mutex);
    const float peak = m_peak[channel];
    m_peak[channel] = 0;
    return peak;
}

void AudioFeed::takeCorrelationSums(double out[3])
{
    std::lock_guard lock(m_mutex);
    out[0] = m_sumLR;
    out[1] = m_corrLL;
    out[2] = m_corrRR;
    m_sumLR = m_corrLL = m_corrRR = 0;
}

double AudioFeed::correlation(const double sums[3])
{
    const double norm = std::sqrt(sums[1] * sums[2]);
    return norm > 1e-12 ? std::clamp(sums[0] / norm, -1.0, 1.0) : 0.0;
}

void AudioFeed::takeMeanSquares(double out[2])
{
    std::lock_guard lock(m_mutex);
    for (int c = 0; c < 2; ++c) {
        out[c] = m_squaredFrames > 0 ? m_sumSquares[c] / double(m_squaredFrames) : 0.0;
        m_sumSquares[c] = 0;
    }
    m_squaredFrames = 0;
}

int AudioFeed::takeMixPeaks(float out[8])
{
    std::lock_guard lock(m_mutex);
    for (int c = 0; c < 8; ++c) {
        out[c] = m_mixPeaks[c];
        m_mixPeaks[c] = 0;
    }
    return m_mixChannels;
}

void AudioFeed::takeMeters(Meters *out)
{
    std::lock_guard lock(m_mutex);
    for (int c = 0; c < 2; ++c) {
        out->peak[c] = m_peak[c];
        m_peak[c] = 0;
        out->meanSquares[c] = m_squaredFrames > 0 ? m_sumSquares[c] / double(m_squaredFrames) : 0.0;
        m_sumSquares[c] = 0;
    }
    m_squaredFrames = 0;
    out->correlationSums[0] = m_sumLR;
    out->correlationSums[1] = m_corrLL;
    out->correlationSums[2] = m_corrRR;
    m_sumLR = m_corrLL = m_corrRR = 0;
    for (int c = 0; c < 8; ++c) {
        out->mixPeaks[c] = m_mixPeaks[c];
        m_mixPeaks[c] = 0;
    }
    out->mixChannels = m_mixChannels;
    // The caller's vector is reused: no allocation once sized.
    out->trackPeaks.resize(m_trackPeaks.size());
    std::copy(m_trackPeaks.cbegin(), m_trackPeaks.cend(), out->trackPeaks.begin());
    m_trackPeaks.fill(0.0f);
}

QVector<float> AudioFeed::takeTrackPeaks()
{
    std::lock_guard lock(m_mutex);
    QVector<float> peaks = m_trackPeaks;
    m_trackPeaks.fill(0.0f);
    return peaks;
}

void AudioFeed::mapChannels(const float *stereo, qint64 frames, float *out, int channels, int left, int right)
{
    channels = qMax(1, channels);
    left = qBound(-1, left, channels - 1);
    right = qBound(-1, right, channels - 1);
    std::fill(out, out + frames * channels, 0.0f);
    for (qint64 i = 0; i < frames; ++i) {
        if (left >= 0)
            out[i * channels + left] += stereo[i * 2];
        if (right >= 0)
            out[i * channels + right] += stereo[i * 2 + 1];
    }
    // Both sides on one speaker would clip at full scale; halve them.
    if (left >= 0 && left == right)
        for (qint64 i = 0; i < frames; ++i)
            out[i * channels + left] *= 0.5f;
}

std::atomic<int> AudioFeed::solo{0};
std::atomic<float> AudioFeed::monitorGain{1.0f};

void AudioFeed::applySolo(float *stereo, qint64 frames, int which)
{
    if (which != 1 && which != 2)
        return;
    const int from = which - 1;
    for (qint64 i = 0; i < frames; ++i)
        stereo[i * 2] = stereo[i * 2 + 1] = stereo[i * 2 + from];
}

qint64 AudioFeed::readData(char *data, qint64 maxSize)
{
    const int channels = qMax(1, m_options.channels);
    const int bytesPerFrame = channels * (m_float ? 4 : 2);
    const qint64 frames = maxSize / bytesPerFrame;
    if (frames <= 0)
        return 0;
    qint64 take = 0;
    // Kept between callbacks: no allocation on the device's thread once
    // the period size has been seen.
    std::vector<float> &out = m_deviceOut;
    out.assign(size_t(frames) * 2, 0.0f);
    const int stride = width();
    if (stride > 2)
        m_wide.assign(size_t(frames) * stride, 0.0f);
    {
        std::lock_guard lock(m_mutex);
        if (m_opening) {
            // Silence went out while the first mix was being made: drop as
            // much sound as that silence lasted, so it plays in sync.
            if (available() == 0) {
                m_openingSkip += frames;
            } else {
                const qint64 drop = qMin(m_openingSkip, available());
                m_read += drop;
                m_openingSkip -= drop;
                if (m_openingSkip == 0)
                    m_opening = false;
            }
        }
        take = qMin(frames, available());
        if (take > 0) {
            std::memcpy(stride > 2 ? m_wide.data() : out.data(), m_buffer.data() + m_read * stride, size_t(take) * stride * sizeof(float));
            if (stride > 2)
                for (qint64 i = 0; i < take; ++i)
                    std::copy_n(m_wide.data() + i * stride, 2, out.data() + i * 2);
            m_read += take;
            if (m_read > 48000) {
                m_buffer.erase(m_buffer.begin(), m_buffer.begin() + m_read * stride);
                m_read = 0;
            }
        }
    }
    // The meters' sums are made without the lock the producer waits on,
    // then added under it.
    float peaks[2] = {0, 0};
    double squares[2] = {0, 0}, cross = 0;
    for (qint64 i = 0; i < take; ++i) {
        const float l = out[i * 2], r = out[i * 2 + 1];
        peaks[0] = qMax(peaks[0], std::abs(l));
        peaks[1] = qMax(peaks[1], std::abs(r));
        squares[0] += double(l) * l;
        squares[1] += double(r) * r;
        cross += double(l) * r;
    }
    {
        std::lock_guard lock(m_mutex);
        m_peak[0] = qMax(m_peak[0], peaks[0]);
        m_peak[1] = qMax(m_peak[1], peaks[1]);
        m_sumSquares[0] += squares[0];
        m_sumSquares[1] += squares[1];
        m_sumLR += cross;
        m_corrLL += squares[0];
        m_corrRR += squares[1];
        m_squaredFrames += frames; // what the device played, silence included
    }
    m_wake.notify_all();
    // The Audio Analysis panel sees what the device plays.
    AudioTap::instance()->pushMix(out.data(), int(frames), m_options.sampleRate > 0 ? m_options.sampleRate : 48000);
    // An SRT stream sends the same mix (a no-op while it is off).
    SrtStream::pushAudio(out.data(), int(frames), m_options.sampleRate > 0 ? m_options.sampleRate : 48000);
    // Loudness of the mix as heard (before Solo, like the meters).
    if (!m_loudnessReady || m_resetLoudness.exchange(false, std::memory_order_relaxed)) {
        m_loudness.setup(m_options.sampleRate > 0 ? m_options.sampleRate : 48000);
        m_loudnessReady = true;
    }
    m_loudness.run(out.data(), int(frames));
    m_momentaryLufs.store(m_loudness.momentary(), std::memory_order_relaxed);
    m_shortTermLufs.store(m_loudness.shortTerm(), std::memory_order_relaxed);
    m_truePeakDb.store(m_loudness.truePeakDb(), std::memory_order_relaxed);
    const int soloChannel = solo.load(std::memory_order_relaxed);
    applySolo(out.data(), frames, soloChannel);
    const float gain = m_muted.load(std::memory_order_relaxed) ? 0.0f : monitorGain.load(std::memory_order_relaxed);
    if (gain != 1.0f)
        for (float &sample : out)
            sample *= gain;
    std::vector<float> &mapped = m_deviceMapped;
    const float *device = out.data();
    if (channels != 2 || m_options.mapLeft != 0 || m_options.mapRight != 1) {
        mapped.resize(size_t(frames) * channels);
        mapChannels(out.data(), frames, mapped.data(), channels, m_options.mapLeft, m_options.mapRight);
        if (!soloChannel)
            for (int c = 2; c < stride; ++c) {
                const int dest = m_options.extraMap[c - 2];
                if (dest >= 0 && dest < channels)
                    for (qint64 i = 0; i < take; ++i)
                        mapped[i * channels + dest] += gain * m_wide[i * stride + c];
            }
        device = mapped.data();
    }
    if (m_float) {
        std::memcpy(data, device, size_t(frames) * channels * 4);
    } else {
        auto *samples = reinterpret_cast<qint16 *>(data);
        for (qint64 i = 0; i < frames * channels; ++i)
            samples[i] = qint16(std::lround(qBound(-1.0f, device[i], 1.0f) * 32767));
    }
    return frames * bytesPerFrame;
}

// The mix runs at the sequence's rate; a device at another rate gets it
// through libswresample.
void AudioFeed::resample(std::vector<float> &chunk, int mixRate)
{
    if (m_options.sampleRate == mixRate || m_options.sampleRate <= 0)
        return;
    if (m_swr && m_swrIn != mixRate)
        swr_free(&m_swr);
    if (!m_swr) {
        m_swrIn = mixRate;
        AVChannelLayout layout{};
        av_channel_layout_default(&layout, width());
        const int result = swr_alloc_set_opts2(&m_swr, &layout, AV_SAMPLE_FMT_FLT, m_options.sampleRate, &layout, AV_SAMPLE_FMT_FLT,
                                mixRate, 0, nullptr);
        av_channel_layout_uninit(&layout);
        if (result < 0 || swr_init(m_swr) < 0) {
            swr_free(&m_swr);
            return;
        }
    }
    const int in = int(chunk.size() / width());
    const int capacity = swr_get_out_samples(m_swr, in);
    std::vector<float> out(size_t(qMax(0, capacity)) * width());
    const uint8_t *input = reinterpret_cast<const uint8_t *>(chunk.data());
    uint8_t *output = reinterpret_cast<uint8_t *>(out.data());
    const int got = swr_convert(m_swr, &output, capacity, &input, in);
    out.resize(size_t(qMax(0, got)) * width());
    chunk.swap(out);
}

void AudioFeed::produce()
{
    tl_realtimeAudio = true;
    // Late here is a dropout: ahead of the thumbnail and decode threads.
    raiseThreadPriority();
    // Flush-to-zero for the thread's life, so each effect slot's own scope
    // finds it set and writes nothing.
    const dsp::ScopedFlushDenormals flush;
    RenderOptions renderOptions;
    renderOptions.usePreviews = m_options.usePreviews;
    Compositor compositor(renderOptions);
    constexpr int kChunk = ShuttleReader::kChunk;
    QVector<float> peaks;
    // A quarter second ahead, or a whole one with Extend buffer.
    const qint64 ahead = qint64(m_options.sampleRate) * (m_options.extendBuffer ? 1000 : 250) / 1000;
    const int stride = width();
    std::vector<float> chunk(kChunk * stride);
    ShuttleReader shuttle;
    quint64 shuttleGeneration = 0, resampleGeneration = 0;
    // Shuttling re-reads around the playhead; a small cache of the mix keeps
    // that from decoding the same stretch over and over.
    std::vector<float> cache;
    qint64 cacheStart = 0, cacheFrames = 0;
    std::unique_lock lock(m_mutex);
    while (!m_quit) {
        if (m_releaseDecoders) {
            m_releaseDecoders = false;
            cache.clear();
            cache.shrink_to_fit();
            cacheFrames = 0;
            lock.unlock();
            compositor.clearDecoders();
            lock.lock();
            continue;
        }
        if (!m_active || m_limit == 0) {
            // Nothing to play: sleep until start/burst/quit wakes it (it
            // polled 50 times a second for the app's whole life).
            m_wake.wait(lock);
            continue;
        }
        if (available() >= ahead) {
            m_wake.wait_for(lock, std::chrono::milliseconds(20));
            continue;
        }
        const quint64 generation = m_generation;
        const SequenceSet scene = m_scene;
        const TimelineState *root = scene.find(scene.root);
        const int mixRate = root ? root->sampleRate() : TimelineState::defaultSampleRate;
        const qint64 at = m_next;
        const double speed = m_speed;
        const qint64 loopFrom = m_loopFrom, loopTo = m_loopTo;
        lock.unlock();
        if (m_swr && resampleGeneration != generation)
            swr_init(m_swr); // a jump starts the resampler afresh
        resampleGeneration = generation;
        float mixPeaks[8] = {};
        const auto noteMix = [&] {
            for (int c = 0; c < 8; ++c)
                mixPeaks[c] = std::max(mixPeaks[c], compositor.masterPeak(c));
        };
        try {
            if (speed == 1 && loopTo > loopFrom && at + kChunk > loopTo && at < loopTo) {
                // The seam: the loop's last samples, then its first ones.
                const int head = int(loopTo - at);
                std::fill(chunk.begin(), chunk.end(), 0.0f);
                compositor.mixAudio(scene, at, head, chunk.data(), &peaks, stride);
                noteMix();
                compositor.mixAudio(scene, loopFrom, kChunk - head, chunk.data() + size_t(head) * stride, &peaks, stride);
                noteMix();
                AudioFeed::loopFades(chunk.data(), kChunk, at, loopFrom, loopTo, stride);
            } else if (speed == 1) {
                compositor.mixAudio(scene, at, kChunk, chunk.data(), &peaks, stride);
                noteMix();
                if (loopTo > loopFrom && at < loopTo && (at < loopFrom + 128 || at + kChunk > loopTo - 128))
                    AudioFeed::loopFades(chunk.data(), kChunk, at, loopFrom, loopTo, stride);
            } else {
                if (shuttleGeneration != generation) {
                    shuttle.reset(double(at));
                    shuttleGeneration = generation;
                    cacheFrames = 0;
                }
                auto fetch = [&](qint64 from, int count, float *out) {
                    if (from < cacheStart || from + count > cacheStart + cacheFrames) {
                        const qint64 block = qMax<qint64>(count, 8192);
                        cacheStart = qMax<qint64>(0, speed > 0 ? from : from + count - block);
                        cacheFrames = block;
                        cache.resize(size_t(block) * 2);
                        compositor.mixAudio(scene, cacheStart, int(block), cache.data(), &peaks);
                    }
                    for (int i = 0; i < count; ++i) {
                        const qint64 index = from + i - cacheStart;
                        const bool inside = index >= 0 && index < cacheFrames;
                        out[i * 2] = inside ? cache[size_t(index) * 2] : 0.0f;
                        out[i * 2 + 1] = inside ? cache[size_t(index) * 2 + 1] : 0.0f;
                    }
                };

                shuttle.next(speed, m_options.shuttlePitch, fetch, chunk.data());
                if (stride > 2) {
                    // ShuttleReader supplies a stereo fold-down.
                    for (int i = kChunk - 1; i >= 0; --i) {
                        chunk[i * stride + 1] = chunk[i * 2 + 1];
                        chunk[i * stride] = chunk[i * 2];
                        std::fill_n(chunk.data() + i * stride + 2, stride - 2, 0.f);
                    }
                }
            }
        } catch (...) {
            std::fill(chunk.begin(), chunk.end(), 0.0f);
        }
        if (m_options.monoSum)
            for (int i = 0; i < kChunk; ++i) {
                float sum = 0;
                for (int c = 0; c < stride; ++c)
                    sum += chunk[i * stride + c];
                chunk[i * stride] = chunk[i * stride + 1] = sum / qBound(1, compositor.masterChannels(), stride);
                std::fill_n(chunk.data() + i * stride + 2, stride - 2, 0.f);
            }
        lock.lock();
        if (generation != m_generation)
            continue;
        if (m_trackPeaks.size() != peaks.size())
            m_trackPeaks = QVector<float>(peaks.size(), 0.0f);
        for (int i = 0; i < peaks.size(); ++i)
            m_trackPeaks[i] = qMax(m_trackPeaks[i], peaks[i]);
        m_mixChannels = compositor.masterChannels();
        for (int c = 0; c < 8; ++c)
            m_mixPeaks[c] = std::max(m_mixPeaks[c], mixPeaks[c]);
        if (m_limit > 0) {
            // A scrub burst fades out so it ends without a click.
            const qint64 keep = qMin<qint64>(kChunk, m_limit);
            for (qint64 i = 0; i < kChunk; ++i) {
                const float fade = i >= keep ? 0.0f : qMin(1.0f, float(m_limit - i) / 256.0f);
                for (int c = 0; c < stride; ++c)
                    chunk[i * stride + c] *= fade;
            }
            m_limit = qMax<qint64>(0, m_limit - kChunk);
        }
        std::vector<float> out = chunk;
        resample(out, mixRate);
        m_buffer.insert(m_buffer.end(), out.begin(), out.end());
        m_next += speed == 1 ? kChunk : qint64(std::llround(speed * kChunk));
        if (speed == 1 && loopTo > loopFrom && at < loopTo && m_next >= loopTo)
            m_next = loopFrom + (m_next - loopTo);
        m_ready.notify_all();
    }
}

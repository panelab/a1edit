#pragma once
#include "audiodsp.h"
#include "compositor.h"
#include <QIODevice>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
struct SwrContext;
struct AudioOutputOptions {
    QByteArray deviceId;
    QString deviceClass;
    int bufferMs = 80;
    bool extendBuffer = false;
    int sampleRate = 48000;
    int channels = 2;
    int mapLeft = 0;
    int mapRight = 1;
    bool deviceClock = false;
    bool shuttlePitch = true;
    bool monoSum = false;
    bool usePreviews = false;
    bool operator==(const AudioOutputOptions &) const = default;
};
class ShuttleReader {
public:
    using Fetch = std::function<void(qint64 from, int count, float *out)>;
    static constexpr int kChunk = 1024;
    void reset(double position);
    double position() const { return m_position; }
    void next(double speed, bool keepPitch, const Fetch &fetch, float *out);
private:
    double m_position = 0;
    std::vector<float> m_tail;
    std::vector<float> m_source;
};
class AudioFeed : public QIODevice {
public:
    AudioFeed(bool floatSamples, const AudioOutputOptions &options, QObject *parent = nullptr); ~AudioFeed() override;
    void start(const SequenceSet &scene, qint64 sample, double speed = 1); void update(const SequenceSet &scene);
    void burst(const SequenceSet &scene, qint64 sample, qint64 count); void setLoop(qint64 from, qint64 to);
    static void loopFades(float *stereo, int count, qint64 at, qint64 from, qint64 to);
    void stop();
    float takePeak(int channel);
    void takeMeanSquares(double out[2]); void takeCorrelationSums(double out[3]);
    static double correlation(const double sums[3]);
    double momentaryLufs() const { return m_momentaryLufs.load(std::memory_order_relaxed); }
    double shortTermLufs() const { return m_shortTermLufs.load(std::memory_order_relaxed); }
    double truePeakDb() const { return m_truePeakDb.load(std::memory_order_relaxed); }
    void resetLoudness() { m_resetLoudness.store(true, std::memory_order_relaxed); }
    QVector<float> takeTrackPeaks();
    int takeMixPeaks(float out[8]);
    struct Meters {
        float peak[2] = {0, 0};
        double meanSquares[2] = {0, 0};
        double correlationSums[3] = {0, 0, 0};
        float mixPeaks[8] = {};
        int mixChannels = 2;
        QVector<float> trackPeaks;
    };
    void takeMeters(Meters *out);
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 1 << 20; }
    static void mapChannels(const float *stereo, qint64 frames, float *out, int channels, int left, int right);
    static std::atomic<int> solo;
    static std::atomic<float> monitorGain;
    static void applySolo(float *stereo, qint64 frames, int which);
    void setMuted(bool on) { m_muted.store(on, std::memory_order_relaxed); }
    bool muted() const { return m_muted.load(std::memory_order_relaxed); }
protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }
private:
    qint64 available() const { return qint64(m_buffer.size() / 2) - m_read; }
    void produce(); void resample(std::vector<float> &chunk, int mixRate);
    int m_swrIn = 0;
    const bool m_float;
    const AudioOutputOptions m_options;
    std::atomic<bool> m_muted{false};
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_ready;
    std::thread m_thread;
    bool m_quit = false;
    bool m_active = false;
    qint64 m_limit = -1;
    quint64 m_generation = 0; SequenceSet m_scene;
    QVector<float> m_trackPeaks;
    float m_mixPeaks[8] = {};
    int m_mixChannels = 2;
    qint64 m_next = 0;
    qint64 m_loopFrom = 0, m_loopTo = -1;
    double m_speed = 1;
    std::vector<float> m_buffer;
    std::vector<float> m_deviceOut, m_deviceMapped;
    qint64 m_read = 0;
    bool m_opening = false;
    qint64 m_openingSkip = 0;
    float m_peak[2] = {0, 0};
    double m_sumSquares[2] = {0, 0};
    double m_sumLR = 0, m_corrLL = 0, m_corrRR = 0;
    dsp::LoudnessMeter m_loudness;
    bool m_loudnessReady = false;
    std::atomic<bool> m_resetLoudness{false};
    std::atomic<double> m_momentaryLufs{-120}, m_shortTermLufs{-120}, m_truePeakDb{-120};
    qint64 m_squaredFrames = 0;
    SwrContext *m_swr = nullptr;
};

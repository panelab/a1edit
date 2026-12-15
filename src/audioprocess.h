#pragma once
#include "audiodsp.h"
#include <QSaveFile>
#include <QString>
#include <QVector>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
namespace audioprocess {
using Buffer = std::vector<float>;
struct Span {
    int64_t from = 0, to = 0;
    bool operator==(const Span &) const = default;
};
inline int64_t frames(const Buffer &b) { return int64_t(b.size() / 2); }
struct Stats {
    double peakDb = -200, rmsDb = -200, dcLeft = 0, dcRight = 0, lufs = -70, truePeakDb = -200, lra = 0;
    int64_t clipped = 0;
};
Stats stats(const Buffer &b, int rate);
double contrastDb(const Buffer &foreground, const Buffer &background);
void removeDc(Buffer &b);
double removeWowFlutter(Buffer &b, int rate, double amount);
void normalize(Buffer &b, double peakDb, bool removeDcOffset, bool independent);
bool normalizeLoudness(Buffer &b, int rate, double target, bool rms);
void amplify(Buffer &b, double db);
void reverse(Buffer &b);
void matchEq(Buffer &b, const Buffer &reference, int rate, double amount, double maxDb,
             const std::vector<double> &curveHz = {}, std::vector<double> *curveDb = nullptr);
void reverseReverb(Buffer &b, int rate, double roomSize, double decay, double mix);
enum SpectralMode { SpectralDelete, SpectralGain, SpectralKeepOnly };
void spectralEdit(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz, SpectralMode mode, double gainDb = 0);
bool spectralRepair(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz, const std::function<bool(double)> &progress = {});
enum SpectrumWindow { WindowHann, WindowHamming, WindowBlackman, WindowBlackmanHarris, WindowRectangular };
std::vector<double> plotSpectrum(const Buffer &b, int size, SpectrumWindow window);
double spectrumPeakHz(const std::vector<double> &db, int rate, double *peakDb = nullptr);
struct EqMove { double hz = 0, db = 0, q = 1.4; };
std::vector<EqMove> speechEqMoves(const std::vector<double> &db, int rate);
QString noteName(double hz, double *cents = nullptr);
enum Curve { Linear, Logarithmic, Exponential, SCurve, EqualPower };
double fadeGain(Curve curve, double x);
void fade(Buffer &b, int64_t from, int64_t to, bool in, Curve curve);
void adjustableFade(Buffer &b, int64_t from, int64_t to, double startPercent, double endPercent, Curve curve);
void studioFadeOut(Buffer &b, int64_t from, int64_t to, int rate);
void gainEnvelope(Buffer &b, int64_t from, int64_t to, const std::vector<std::pair<double, double>> &points, bool smooth);
Buffer pitchBend(const Buffer &b, int rate, double fromSemitones, double toSemitones);
Buffer pitchCurve(const Buffer &b, int rate, double start, double middle, double end, bool keepFormants);
Buffer speech(const QString &text, const QString &voice, int wordsPerMinute, int rate, QString *error = nullptr);
bool soundRemover(Buffer &b, int rate, int64_t from, int64_t to, double strength, double reduceDb);
void silence(Buffer &b, int64_t from, int64_t to);
void bleep(Buffer &b, int64_t from, int64_t to, int rate, double hz, double db);
void toMono(Buffer &b);
void repair(Buffer &b, int64_t from, int64_t to);
int clipFix(Buffer &b, double thresholdPercent, double reduceDb);
int fixDropouts(Buffer &b, int rate, double longestMs = 20);
QVector<Span> findClipping(const Buffer &b, int startRun = 3, int stopRun = 3, double level = 0.99);
QVector<Span> findSounds(const Buffer &b, int rate, double thresholdDb, double minSilence, double minSound);
QVector<Span> findSilences(const Buffer &b, int rate, double thresholdDb, double minDuration);
Buffer truncateSilence(const Buffer &b, int rate, double thresholdDb, double minDuration, int mode, double truncateTo,
                       double compressPercent, QVector<Span> *removed = nullptr);
QVector<int64_t> findBeats(const Buffer &b, int rate, double thresholdPercent);
double spectralCentroid(const Buffer &b, int rate);
double estimateBpm(const Buffer &b, int rate);
int64_t quietest(const Buffer &b, int rate, double seconds);
Buffer resample(const Buffer &b, double ratio);
Buffer changeSpeed(const Buffer &b, double percent);
Buffer changeTempo(const Buffer &b, int rate, double percent, double endPercent);
Buffer changePitch(const Buffer &b, int rate, double semitones, bool keepFormants);
Buffer paulstretch(const Buffer &b, int rate, double factor, double resolution);
enum Wave { Sine, Square, Sawtooth, SquareNoAlias, Triangle, SawtoothNoAlias, TriangleNoAlias };
Buffer tone(int rate, int64_t frames, Wave wave, double hz, double amplitude);
Buffer chirp(int rate, int64_t frames, Wave wave, double fromHz, double toHz, double fromAmp, double toAmp, bool logarithmic);
enum Noise { White, Pink, Brown };
Buffer noise(int rate, int64_t frames, Noise kind, double amplitude, uint32_t seed = 1);
void applyAdsr(Buffer &b, int rate, double attackMs, double decayMs, double sustain, double releaseMs);
Buffer dtmf(int rate, const QString &digits, double seconds, double duty, double amplitude);
Buffer rhythm(int rate, double bpm, int beats, int bars, int sound, double amplitude);
Buffer pluck(int rate, double hz, double seconds, double amplitude);
Buffer rissetDrum(int rate, double hz, double seconds, double decay, double centerHz, double width, double noiseMix, double amplitude);
Buffer roomTone(const Buffer &source, int rate, int64_t frames, bool matchLevel, double levelDb, uint32_t seed = 1);
Buffer countdown(int rate, double seconds, int beeps, double fps, double hz, double db);
constexpr int BlockFrames = 8192;
class StatsMeter {
public:
    explicit StatsMeter(int rate); void add(const float *samples, int frames); Stats result() const;
private:
    dsp::LoudnessMeter m_meter;
    double m_peak = 0, m_sum = 0, m_dc[2] = {0, 0};
    int64_t m_frames = 0, m_clipped = 0;
};
class MidFrames {
public:
    MidFrames(int size, int hop) : m_size(size), m_hop(hop) {}
    void add(const float *samples, int frames, const std::function<void(const float *, int64_t)> &frame);
private:
    int m_size, m_hop;
    int64_t m_start = 0;
    std::vector<float> m_pending;
};
class CentroidMeter {
public:
    explicit CentroidMeter(int rate); void add(const float *samples, int frames);
    double result() const { return m_total > 1e-12 ? m_weighted / m_total : 0.0; }
private:
    int m_rate;
    MidFrames m_frames; dsp::Fft m_fft;
    std::vector<std::complex<float>> m_frame;
    double m_weighted = 0, m_total = 0;
};
class TempoMeter {
public:
    explicit TempoMeter(int rate); void add(const float *samples, int frames);
    double result() const;
private:
    int m_rate;
    int64_t m_count = 0; MidFrames m_frames; dsp::Fft m_fft;
    std::vector<std::complex<float>> m_frame;
    std::vector<float> m_last;
    std::vector<double> m_flux;
};
class SilenceFinder {
public:
    SilenceFinder(int rate, double thresholdDb, double minDuration); void add(const float *samples, int frames);
    QVector<Span> finish();
private:
    void window(); void close(int64_t end);
    int m_rate;
    double m_threshold, m_minDuration;
    int64_t m_window, m_frames = 0, m_inWindow = 0, m_runStart = -1, m_windows = 0;
    double m_l = 0, m_r = 0;
    QVector<Span> m_out;
};
class BlockProcess {
public:
    static BlockProcess normalize(double peakDb, bool removeDcOffset, bool independent);
    static BlockProcess loudness(int rate, double target, bool rms);
    static BlockProcess amplify(double db);
    static BlockProcess removeDc();
    static BlockProcess fade(int64_t from, int64_t to, bool in, Curve curve);
    static BlockProcess adjustableFade(int64_t from, int64_t to, double startPercent, double endPercent, Curve curve);
    static BlockProcess studioFadeOut(int64_t from, int64_t to, int rate);
    static BlockProcess silence(int64_t from, int64_t to);
    static BlockProcess mono();
    bool needsAnalysis() const;
    void analyse(const float *samples, int frames);
    bool prepare(int64_t totalFrames);
    void apply(float *samples, int frames);
private:
    enum Kind { Normalize, Loudness, Rms, Amplify, RemoveDc, Fade, AdjustableFade, StudioFade, Silence, Mono };
    explicit BlockProcess(Kind kind) : m_kind(kind) {}
    Kind m_kind;
    double m_db = 0, m_a = 0, m_e = 0;
    bool m_removeDc = false, m_independent = false, m_in = true;
    int64_t m_from = 0, m_to = 0;
    int m_rate = 48000;
    Curve m_curve = Linear; dsp::LoudnessMeter m_meter;
    double m_sum[2] = {0, 0}, m_sumSq = 0;
    float m_min[2] = {1e30f, 1e30f}, m_max[2] = {-1e30f, -1e30f}, m_abs[2] = {0, 0};
    int64_t m_count = 0;
    float m_mean[2] = {0, 0}, m_gain[2] = {1, 1};
    bool m_scale[2] = {false, false};
    int64_t m_at = 0; dsp::Biquad m_lp;
};
bool runBlocks(BlockProcess &p, Buffer &b);
class WavWriter {
public:
    WavWriter(const QString &path, int rate, int64_t frames);
    bool write(const float *samples, int frames);
    bool commit();
private:
    QSaveFile m_file;
    int64_t m_left = 0;
    bool m_ok = false;
};
bool writeWav(const QString &path, const Buffer &b, int rate);
}

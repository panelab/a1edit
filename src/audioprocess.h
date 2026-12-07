#pragma once

#include "audiodsp.h"

#include <QSaveFile>
#include <QString>
#include <QVector>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

// Offline sound editing on whole stretches of audio, the operations
// Audacity runs on a selection: Normalize, Loudness Normalization, Amplify,
// Reverse, fades, Clip Fix, Repair, Truncate Silence, Find Clipping, Label
// Sounds, statistics, and the generators (Tone, Chirp, Noise, DTMF, Rhythm
// Track, Pluck, Risset Drum). Buffers are interleaved stereo floats.
namespace audioprocess {

using Buffer = std::vector<float>;
struct Span {
    int64_t from = 0, to = 0; // frames, `to` exclusive
    bool operator==(const Span &) const = default;
};

inline int64_t frames(const Buffer &b) { return int64_t(b.size() / 2); }

// ---- Levels ----
struct Stats {
    double peakDb = -200, rmsDb = -200, dcLeft = 0, dcRight = 0, lufs = -70, truePeakDb = -200, lra = 0;
    int64_t clipped = 0; // samples at or over full scale (|x| >= 0.99999)
};
Stats stats(const Buffer &b, int rate);
// Foreground vs background RMS difference in dB (Audacity's Contrast).
double contrastDb(const Buffer &foreground, const Buffer &background);

void removeDc(Buffer &b);
// Wow and flutter removal: the playback speed wobble of tape and vinyl
// (0.3 to 12 Hz), measured from the drift of the strongest partials and
// undone by resampling at the inverse speed. `amount` 0..1; the length
// stays the same. Returns the measured wobble, peak, in percent.
double removeWowFlutter(Buffer &b, int rate, double amount);
// Peak to `peakDb`; `independent` normalizes each channel on its own.
void normalize(Buffer &b, double peakDb, bool removeDcOffset, bool independent);
// Integrated loudness (LUFS) or RMS to `target`; false if silent.
bool normalizeLoudness(Buffer &b, int rate, double target, bool rms);
void amplify(Buffer &b, double db);

// ---- Editing ----
void reverse(Buffer &b);
// Match EQ: the long-term spectrum of `b` brought toward `reference`'s (what
// the two average over their sounding parts, compared in third-octave
// smoothing with the overall level difference taken out), by `amount`
// (0-100 %), each band's change held within +-`maxDb`; applied as a
// linear-phase FIR, so nothing moves in time. The curve it applied, in dB at
// `curveHz`, goes to `curveDb` when asked.
void matchEq(Buffer &b, const Buffer &reference, int rate, double amount, double maxDb,
             const std::vector<double> &curveHz = {}, std::vector<double> *curveDb = nullptr);
// Reverse Reverb: the sound reversed, run through Studio Reverb (wet only),
// and reversed back, so each sound is led in by its own reverb swelling up
// to it; `mix` (0-100 %) sets the swell against the dry sound.
void reverseReverb(Buffer &b, int rate, double roomSize, double decay, double mix);
// Spectral editing (Audacity's spectral selection tools) over [from, to)
// and lowHz..highHz, in 4096-point STFT frames at 75 % overlap with
// raised-cosine edges in time and frequency: Delete takes the band out,
// Gain boosts or cuts it by `gainDb`, Keep Only takes out everything else.
// The rest of the sound comes back untouched (bit-exact outside the range).
enum SpectralMode { SpectralDelete, SpectralGain, SpectralKeepOnly };
void spectralEdit(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz, SpectralMode mode, double gainDb = 0);
// Spectral repair (iZotope RX's Spectral Repair, Audition's Healing
// Brush): the area [from, to) x [lowHz, highHz] is refilled from the sound
// either side of it, each bin's level gliding from before to after; a
// cough, a chair creak or a dropout goes, the rest stays bit for bit.
// `progress` (0..1) returns false to stop; then `b` is untouched.
bool spectralRepair(Buffer &b, int rate, int64_t from, int64_t to, double lowHz, double highHz,
                    const std::function<bool(double)> &progress = {});
// Plot Spectrum (Audacity's Frequency Analysis): the mid's spectrum
// averaged over Hann/Hamming/Blackman/Blackman-Harris/Rectangular frames of
// `size` (a power of two) at half overlap, in dB per bin 0..size/2, a
// full-scale sine reading 0 dB at its bin whatever the window.
enum SpectrumWindow { WindowHann, WindowHamming, WindowBlackman, WindowBlackmanHarris, WindowRectangular };
std::vector<double> plotSpectrum(const Buffer &b, int size, SpectrumWindow window);
// The strongest bin's frequency, refined between bins (a parabola through
// the peak in dB), and its level; NaN for no peak.
double spectrumPeakHz(const std::vector<double> &db, int rate, double *peakDb = nullptr);
// Auto EQ for speech: from a long-term spectrum (plotSpectrum), up to one
// cut for mud (120-350 Hz) and one for boxiness (350-900 Hz) where a third
// of an octave stands over the two octaves around it: each bell takes out
// most of that excess (6 dB at most), at Q 1.4.
struct EqMove { double hz = 0, db = 0, q = 1.4; };
std::vector<EqMove> speechEqMoves(const std::vector<double> &db, int rate);
// A frequency as a note ("A4", "C#5") and how many cents off it is (A4 = 440 Hz).
QString noteName(double hz, double *cents = nullptr);
enum Curve { Linear, Logarithmic, Exponential, SCurve, EqualPower };
// Gain for a fade-in at position x (0..1) along `curve`.
double fadeGain(Curve curve, double x);
// Fade in (gain 0 → 1) or out over [from, to).
void fade(Buffer &b, int64_t from, int64_t to, bool in, Curve curve);
// Adjustable Fade: gain moves from `startPercent` to `endPercent` (0..100,
// over 100 boosts) along `curve`.
void adjustableFade(Buffer &b, int64_t from, int64_t to, double startPercent, double endPercent, Curve curve);
// Studio Fade Out: an S-curve fade with a low-pass closing from 20 kHz,
// the way a mixing engineer pulls a fader.
void studioFadeOut(Buffer &b, int64_t from, int64_t to, int rate);
// Gain Envelope (Audition's Gain and Fade Envelope): the gain runs through
// `points` ({position 0..1 over [from, to), dB}; -120 dB and under is
// silence), in straight lines or eased between them.
void gainEnvelope(Buffer &b, int64_t from, int64_t to, const std::vector<std::pair<double, double>> &points, bool smooth);
// Pitch Bender: the speed, and the pitch with it, glides from one number of
// semitones to another across the sound (a tape slowing down or winding
// up); the length changes with it.
Buffer pitchBend(const Buffer &b, int rate, double fromSemitones, double toSemitones);
// A pitch curve at the same length: `start` semitones gliding to `middle`
// by halfway and on to `end`, as Manual Pitch Correction's drawn line.
Buffer pitchCurve(const Buffer &b, int rate, double start, double middle, double end, bool keepFormants);
// Speech (Audition's Generate > Speech): `text` read out by the system's
// own voice (say on macOS, espeak-ng or espeak on Linux, the speech
// synthesizer on Windows), at `rate`. `voice` names one of the system's
// voices (empty: its default), `wordsPerMinute` the pace. Empty when the
// system has no voice to ask, with why in `error`.
Buffer speech(const QString &text, const QString &voice, int wordsPerMinute, int rate, QString *error = nullptr);
// Sound Remover: the sound in [from, to) is learnt (its level per
// frequency) and taken out of the whole buffer; `strength` scales the
// learnt level (1 is as heard), `reduceDb` is the deepest cut. False when
// the range is too short to learn from.
bool soundRemover(Buffer &b, int rate, int64_t from, int64_t to, double strength, double reduceDb);
void silence(Buffer &b, int64_t from, int64_t to);
// Bleep: [from, to) replaced by a tone of `hz` at `db` dBFS, crossfaded
// over 5 ms each end (censoring a word).
void bleep(Buffer &b, int64_t from, int64_t to, int rate, double hz, double db);
// Both channels become their average (Mix Stereo Down to Mono).
void toMono(Buffer &b);
// Rebuilds [from, to) from the sound either side (linear prediction).
void repair(Buffer &b, int64_t from, int64_t to);
// Clip Fix: runs at or over `thresholdPercent` of the peak are redrawn as
// the curve through their neighbours would go; the whole is first turned
// down `reduceDb` so the new peaks fit. Returns how many runs were fixed.
int clipFix(Buffer &b, double thresholdPercent, double reduceDb);
// Short runs of digital silence inside sound (dropouts), repaired; the count.
int fixDropouts(Buffer &b, int rate, double longestMs = 20);

// ---- Detection ----
// Runs of at least `startRun` samples at `level` (of full scale) or over,
// ended by `stopRun` samples under it (Audacity's Find Clipping).
QVector<Span> findClipping(const Buffer &b, int startRun = 3, int stopRun = 3, double level = 0.99);
// Stretches of sound above `thresholdDb` (RMS over 10 ms), gaps under
// `minSilence` seconds bridged, sounds under `minSound` dropped
// (Audacity's Label Sounds / Sound Finder).
QVector<Span> findSounds(const Buffer &b, int rate, double thresholdDb, double minSilence, double minSound);
// Silences at least `minDuration` seconds under `thresholdDb`.
QVector<Span> findSilences(const Buffer &b, int rate, double thresholdDb, double minDuration);
// Truncate Silence: each silence cut to `truncateTo` seconds (mode 0) or
// shortened to `compressPercent` of its length (mode 1, never under
// truncateTo), with 10 ms crossfades at the joins. `removed` gets the
// stretches taken out, in input frames.
Buffer truncateSilence(const Buffer &b, int rate, double thresholdDb, double minDuration, int mode, double truncateTo,
                       double compressPercent, QVector<Span> *removed = nullptr);
// Beat Finder: onsets of energy rising over `thresholdPercent` of the peak.
QVector<int64_t> findBeats(const Buffer &b, int rate, double thresholdPercent);
// Spectral centroid (the "brightness"): the power-weighted mean frequency
// in Hz, 0 for silence.
double spectralCentroid(const Buffer &b, int rate);
// Tempo in BPM (60..200) from the spectral flux's autocorrelation, 0 if
// nothing repeats clearly enough to call.
double estimateBpm(const Buffer &b, int rate);
// The quietest stretch of `seconds` (by RMS, stepping 100 ms; digital
// silence skipped): its start frame, or -1 if there is none.
int64_t quietest(const Buffer &b, int rate, double seconds);

// ---- Time and pitch ----
// Windowed-sinc resampling by `ratio` (2 = half as many samples, an
// octave up when played at the same rate). Change Speed: both tempo and
// pitch move by 1 + percent/100.
Buffer resample(const Buffer &b, double ratio);
Buffer changeSpeed(const Buffer &b, double percent);
// Change Tempo without changing pitch (WSOLA: overlapping 40 ms grains,
// each placed where it best continues the last). Sliding Stretch: the
// tempo change glides from `percent` to `endPercent` over the stretch.
Buffer changeTempo(const Buffer &b, int rate, double percent, double endPercent);
// Change Pitch without changing tempo: a phase vocoder (formants kept or not).
Buffer changePitch(const Buffer &b, int rate, double semitones, bool keepFormants);
// Paulstretch: extreme stretching by `factor` (spectra with random phases
// over windows of `resolution` seconds).
Buffer paulstretch(const Buffer &b, int rate, double factor, double resolution);

// ---- Generators ----
enum Wave { Sine, Square, Sawtooth, SquareNoAlias, Triangle, SawtoothNoAlias, TriangleNoAlias };
Buffer tone(int rate, int64_t frames, Wave wave, double hz, double amplitude);
Buffer chirp(int rate, int64_t frames, Wave wave, double fromHz, double toHz, double fromAmp, double toAmp, bool logarithmic);
enum Noise { White, Pink, Brown };
Buffer noise(int rate, int64_t frames, Noise kind, double amplitude, uint32_t seed = 1);
// DTMF: `digits` (0-9, A-D, *, #) spread over `seconds`, `duty` percent tone.
// Shapes a generated sound with an ADSR envelope: the attack rises from
// silence, decays to `sustain` (0-1) and the release ends at the last frame.
void applyAdsr(Buffer &b, int rate, double attackMs, double decayMs, double sustain, double releaseMs);
Buffer dtmf(int rate, const QString &digits, double seconds, double duty, double amplitude);
// Rhythm Track: `bars` of `beats` at `bpm`, first beat accented;
// sound 0 metronome tick, 1 click, 2 ping, 3 cowbell-ish.
Buffer rhythm(int rate, double bpm, int beats, int bars, int sound, double amplitude);
Buffer pluck(int rate, double hz, double seconds, double amplitude);
Buffer rissetDrum(int rate, double hz, double seconds, double decay, double centerHz, double width, double noiseMix, double amplitude);
// Room tone: noise with the spectrum (and, with `matchLevel`, the level)
// of the quietest second of `source`, per channel, to fill gaps in
// dialogue; with no source, a soft "air" (pink, dark above 8 kHz) at
// `levelDb` RMS.
Buffer roomTone(const Buffer &source, int rate, int64_t frames, bool matchLevel, double levelDb, uint32_t seed = 1);
// Countdown: `seconds` long, a beep of one frame (at `fps`) of `hz` at
// `db` dBFS at the start of each of the first `beeps` seconds; one beep
// is the 2-pop that sits two seconds before the picture starts.
Buffer countdown(int rate, double seconds, int beeps, double fps, double hz, double db);

// ---- Streaming ----
// The whole-clip operations above, run along the sound a block at a time so
// nothing the size of the clip is held: an hour of 48 kHz stereo float is
// 1.4 GB. The Buffer versions feed their buffer through these in blocks of
// BlockFrames, so both give the same samples.
constexpr int BlockFrames = 8192;

// stats() along the sound.
class StatsMeter {
public:
    explicit StatsMeter(int rate);
    void add(const float *samples, int frames); // interleaved stereo
    Stats result() const;
private:
    dsp::LoudnessMeter m_meter;
    double m_peak = 0, m_sum = 0, m_dc[2] = {0, 0};
    int64_t m_frames = 0, m_clipped = 0;
};

// The mid's frames of `size` every `hop` frames, from the start, as they fill.
class MidFrames {
public:
    MidFrames(int size, int hop) : m_size(size), m_hop(hop) {}
    // `frame` gets the frame's left + right sums (size of them) and its start.
    void add(const float *samples, int frames, const std::function<void(const float *, int64_t)> &frame);
private:
    int m_size, m_hop;
    int64_t m_start = 0; // frame index of m_pending[0]
    std::vector<float> m_pending;
};

// spectralCentroid() along the sound.
class CentroidMeter {
public:
    explicit CentroidMeter(int rate);
    void add(const float *samples, int frames);
    double result() const { return m_total > 1e-12 ? m_weighted / m_total : 0.0; }
private:
    int m_rate;
    MidFrames m_frames;
    dsp::Fft m_fft;
    std::vector<std::complex<float>> m_frame;
    double m_weighted = 0, m_total = 0;
};

// estimateBpm() along the sound; keeps one flux value per 512 frames.
class TempoMeter {
public:
    explicit TempoMeter(int rate);
    void add(const float *samples, int frames);
    double result() const;
private:
    int m_rate;
    int64_t m_count = 0;
    MidFrames m_frames;
    dsp::Fft m_fft;
    std::vector<std::complex<float>> m_frame;
    std::vector<float> m_last;
    std::vector<double> m_flux;
};

// findSilences() along the sound.
class SilenceFinder {
public:
    SilenceFinder(int rate, double thresholdDb, double minDuration);
    void add(const float *samples, int frames);
    QVector<Span> finish(); // closes the last window and the run it ends
private:
    void window();
    void close(int64_t end);
    int m_rate;
    double m_threshold, m_minDuration;
    int64_t m_window, m_frames = 0, m_inWindow = 0, m_runStart = -1, m_windows = 0;
    double m_l = 0, m_r = 0;
    QVector<Span> m_out;
};

// A level or gain change over the whole sound, in two passes where it
// needs the whole signal first (a peak, the integrated loudness, the DC
// offset): analyse() sees every block, prepare() works out the gain, then
// apply() changes the blocks in order from the first frame.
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
    // After the analysis, with the sound's length; false when there is
    // nothing to do (a silent sound to bring to a loudness).
    bool prepare(int64_t totalFrames);
    void apply(float *samples, int frames);

private:
    enum Kind { Normalize, Loudness, Rms, Amplify, RemoveDc, Fade, AdjustableFade, StudioFade, Silence, Mono };
    explicit BlockProcess(Kind kind) : m_kind(kind) {}
    Kind m_kind;
    // Settings.
    double m_db = 0, m_a = 0, m_e = 0;
    bool m_removeDc = false, m_independent = false, m_in = true;
    int64_t m_from = 0, m_to = 0;
    int m_rate = 48000;
    Curve m_curve = Linear;
    // Pass one.
    dsp::LoudnessMeter m_meter;
    double m_sum[2] = {0, 0}, m_sumSq = 0;
    float m_min[2] = {1e30f, 1e30f}, m_max[2] = {-1e30f, -1e30f}, m_abs[2] = {0, 0};
    int64_t m_count = 0;
    // Pass two.
    float m_mean[2] = {0, 0}, m_gain[2] = {1, 1};
    bool m_scale[2] = {false, false};
    int64_t m_at = 0;
    dsp::Biquad m_lp;
};
// Both passes over `b`, a block at a time; false as prepare().
bool runBlocks(BlockProcess &p, Buffer &b);

// A 32-bit float stereo WAV written as it comes: `frames` long, known up front.
class WavWriter {
public:
    WavWriter(const QString &path, int rate, int64_t frames);
    bool write(const float *samples, int frames);
    bool commit(); // false unless every frame came and the file is in place
private:
    QSaveFile m_file;
    int64_t m_left = 0;
    bool m_ok = false;
};

// 32-bit float WAV, stereo.
bool writeWav(const QString &path, const Buffer &b, int rate);

}

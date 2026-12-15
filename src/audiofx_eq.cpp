#include "audiorack.h"
#include "colorlut.h"
#include <QStringList>
#include <array>
#include <complex>
using namespace Qt::StringLiterals;
using namespace dsp;
static double filterCurveShapeDb(const ToneCurve &curve, bool linear, double range, double hz);
namespace {
using cplx = std::complex<double>;
using Band = SmoothFilter;
template <typename Bands>
void runBands(Bands &&bands, int count, float *samples, int frames, int rate, int step = 32) {
    const double k = SmoothFilter::glide(step, rate);
    for (int start = 0; start < frames; start += step) {
        const int end = std::min(frames, start + step);
        for (int b = 0; b < count; ++b) {
            Band &band = bands[b]; band.step(k, rate);
            if (!band.on) continue;
            for (int i = start; i < end; ++i) {
                samples[i * 2] = band.filter.run(samples[i * 2], 0); samples[i * 2 + 1] = band.filter.run(samples[i * 2 + 1], 1);
            }
        }
    }
}

void applyGain(Smoothed &gain, float *samples, int frames, int rate) {
    const double k = std::exp(-1.0 / (0.01 * rate));
    if (gain.settled() && std::abs(gain.target - 1) < 1e-9) return;
    for (int i = 0; i < frames; ++i) { const float g = float(gain.next(k)); samples[i * 2] *= g; samples[i * 2 + 1] *= g; }
}

int butterworthQs(int order, double *qs) {
    int n = 0;
    for (int k = 1; k <= order / 2; ++k) qs[n++] = 1 / (2 * std::cos(M_PI * (2 * k - 1) / (2.0 * order)));
    if (order % 2) qs[n++] = -1;
    return n;
}

const int kSlopes[6] = {1, 2, 3, 4, 6, 8};
const std::vector<double> &graphicBands(int count) {
    static const std::vector<double> ten{31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    static const std::vector<double> twenty{31, 44, 63, 88, 125, 180, 250, 355, 500, 710, 1000, 1400, 2000, 2800, 4000, 5600, 8000, 11000, 16000, 20000};
    static const std::vector<double> thirty{25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250,
                                            1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};
    return count == 10 ? ten : count == 20 ? twenty : thirty;
}
double graphicQ(int count) { return count == 10 ? 1.41 : count == 20 ? 2.87 : 4.32; }
struct Keys {
    std::vector<QString> list;
    Keys(const char *stem, int count) {
        for (int i = 1; i <= count; ++i) list.push_back(QString::fromLatin1(stem) + QString::number(i));
    }
    const QString &operator[](int i) const { return list[size_t(i)]; }
};
class SimpleNode : public AudioNode {
public:
    explicit SimpleNode(QString type) : m_type(std::move(type)) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        configure(e, time, m_band); runBands(&m_band, 1, samples, frames, rate);
    }
    void reset() override { m_band.reset(); }
    void configure(const Effect &e, double time, Band &band) const {
        if (m_type == "bass")
            band.set(LowShelf, 200, e.param(u"boost"_s, time), 0.707);
        else if (m_type == "treble")
            band.set(HighShelf, 4000, e.param(u"boost"_s, time), 0.707);
        else if (m_type == "bandpass")
            band.set(BandPass, e.param(u"center"_s, time), 0, e.param(u"q"_s, time));
        else if (e.param(u"notchOnly"_s, time) >= 0.5)
            band.set(BandPass, e.param(u"center"_s, time), 0, e.param(u"q"_s, time));
        else band.set(Notch, e.param(u"center"_s, time), 0, e.param(u"q"_s, time));
    }
private:
    QString m_type;
    Band m_band;
};
class FilterNode : public AudioNode {
public:
    static constexpr int kMax = 8;
    explicit FilterNode(QString type) : m_type(std::move(type)) {}
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        const int n = configure(m_type, e, time, m_bands);
        for (int b = n; b < kMax; ++b) m_bands[b].on = false;
        runBands(m_bands, kMax, samples, frames, rate); m_gain.set(dbToGain(outputDb(m_type, e, time))); applyGain(m_gain, samples, frames, rate);
    }
    void reset() override {
        for (auto &b : m_bands) b.reset();
        m_gain.reset();
    }
    static double outputDb(const QString &type, const Effect &e, double time) {
        if (type == "bassTreble") return e.param(u"volume"_s, time);
        return 0;
    }
    static int configure(const QString &type, const Effect &e, double time, Band *bands) {
        if (type == "eq") {
            bands[0].set(LowShelf, e.param(u"lowFrequency"_s, time), e.param(u"low"_s, time), 0.707);
            bands[1].set(Peak, e.param(u"midFrequency"_s, time), e.param(u"mid"_s, time), std::max(0.1, e.param(u"midQ"_s, time)));
            bands[2].set(HighShelf, e.param(u"highFrequency"_s, time), e.param(u"high"_s, time), 0.707);
            return 3;
        }
        if (type == "highpass" || type == "lowpass") {
            const bool high = type == "highpass";
            const int order = kSlopes[std::clamp(int(e.param(u"slope"_s, time)), 0, 5)];
            const double hz = e.param(u"cutoff"_s, time);
            const double resonance = std::clamp(e.param(u"resonance"_s, time), 0.0, 100.0) / 100;
            double qs[8];
            const int n = butterworthQs(order, qs);
            for (int i = 0; i < n; ++i) {
                if (qs[i] < 0) {
                    bands[i].set(high ? HighPass1 : LowPass1, hz, 0, 0.707);
                } else {
                    const double q = i == n - 1 || (i == n - 2 && qs[n - 1] < 0) ? qs[i] * (1 + resonance * 11) : qs[i];
                    bands[i].set(high ? HighPass : LowPass, hz, 0, q);
                }
            }
            return n;
        }
        if (type == "bassTreble") {
            const double bass = e.param(u"bass"_s, time);
            const double treble = e.param(u"link"_s, time) >= 0.5 ? bass : e.param(u"treble"_s, time);
            bands[0].set(LowShelf, 250, bass, 0.5); bands[1].set(HighShelf, 4000, treble, 0.5);
            return 2;
        }
        if (type == "tiltEq") {
            const double g = e.param(u"tilt"_s, time), pivot = e.param(u"pivot"_s, time);
            bands[0].set(LowShelf, pivot, -g / 2, 0.4); bands[1].set(HighShelf, pivot, g / 2, 0.4);
            return 2;
        }
        return 0;
    }
private:
    QString m_type;
    Band m_bands[kMax]; Smoothed m_gain;
};
class NotchNode : public AudioNode {
public:
    static void configure(const Effect &e, double time, Band *bands) {
        static const Keys on("notch", 6), freq("frequency", 6), gain("gain", 6);
        static const double widths[3] = {16, 40, 100};
        const double q = widths[std::clamp(int(e.param(u"width"_s, time)), 0, 2)];
        for (int i = 0; i < 6; ++i) bands[i].set(Peak, e.param(freq[i], time), e.param(gain[i], time), q, e.param(on[i], time) >= 0.5);
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        configure(e, time, m_bands); runBands(m_bands, 6, samples, frames, rate);
        m_output.set(dbToGain(e.param(u"output"_s, time))); applyGain(m_output, samples, frames, rate);
    }
    void reset() override {
        for (Band &b : m_bands) b.reset();
        m_output.reset();
    }
private:
    Band m_bands[6]; Smoothed m_output;
};
class LinearFir {
public:
    static constexpr int B = kFilterCurveBlock;
    template <typename DbAt>
    void design(DbAt &&dbAt, int taps, int rate) {
        const bool resized = taps != m_taps || m_input.empty();
        m_taps = taps; m_big.setup(taps); m_h.resize(size_t(taps));
        for (int k = 0; k <= taps / 2; ++k) {
            const float g = float(dbToGain(dbAt(double(k) * rate / taps)));
            m_h[size_t(k)] = g;
            if (k > 0 && k < taps / 2) m_h[size_t(taps - k)] = g;
        }
        m_big.inverse(m_h.data()); m_impulse.resize(size_t(taps));
        for (int n = 0; n < taps; ++n) {
            const double w = 0.42 - 0.5 * std::cos(2 * M_PI * n / taps) + 0.08 * std::cos(4 * M_PI * n / taps);
            m_impulse[size_t(n)] = float(m_h[size_t((n + taps / 2) % taps)].real() / taps * w);
        }
        const int parts = taps / B;
        m_fft.setup(2 * B);
        if (resized) m_filter.assign(size_t(parts), std::vector<std::complex<float>>(size_t(2 * B)));
        for (int p = 0; p < parts; ++p) {
            auto &spectrum = m_filter[size_t(p)];
            std::fill(spectrum.begin(), spectrum.end(), std::complex<float>());
            for (int n = 0; n < B; ++n) spectrum[size_t(n)] = m_impulse[size_t(p * B + n)];
            m_fft.forward(spectrum.data());
        }
        if (resized) {
            m_input.assign(size_t(2 * B), {}); m_output.assign(size_t(B), {});
            m_delayLine.assign(size_t(parts), std::vector<std::complex<float>>(size_t(2 * B))); m_sum.assign(size_t(2 * B), {});
            m_head = 0; m_fill = 0;
        }
    }
    bool ready() const { return m_taps > 0; }
    int latency() const { return m_taps > 0 ? B + m_taps / 2 : 0; }
    void process(float *samples, int frames) {
        for (int i = 0; i < frames; ++i) {
            m_input[size_t(B + m_fill)] = {samples[i * 2], samples[i * 2 + 1]}; samples[i * 2] = m_output[size_t(m_fill)].real();
            samples[i * 2 + 1] = m_output[size_t(m_fill)].imag();
            if (++m_fill == B) { m_fill = 0; block(); }
        }
    }
    void clear() {
        std::fill(m_input.begin(), m_input.end(), std::complex<float>());
        std::fill(m_output.begin(), m_output.end(), std::complex<float>());
        for (auto &spectrum : m_delayLine) std::fill(spectrum.begin(), spectrum.end(), std::complex<float>());
        m_fill = 0;
    }
private:
    void block() {
        const int parts = int(m_filter.size());
        m_head = (m_head + parts - 1) % parts;
        auto &newest = m_delayLine[size_t(m_head)];
        std::copy(m_input.begin(), m_input.end(), newest.begin());
        m_fft.forward(newest.data());
        std::fill(m_sum.begin(), m_sum.end(), std::complex<float>());
        for (int p = 0; p < parts; ++p) {
            const auto &x = m_delayLine[size_t((m_head + p) % parts)];
            const auto &h = m_filter[size_t(p)];
            for (int k = 0; k < 2 * B; ++k) m_sum[size_t(k)] += x[size_t(k)] * h[size_t(k)];
        }
        m_fft.inverse(m_sum.data());
        const float scale = 1.0f / (2 * B);
        for (int n = 0; n < B; ++n) m_output[size_t(n)] = m_sum[size_t(B + n)] * scale;
        std::copy(m_input.begin() + B, m_input.end(), m_input.begin());
    }
    Fft m_fft, m_big;
    std::vector<std::vector<std::complex<float>>> m_filter, m_delayLine;
    std::vector<std::complex<float>> m_input, m_output, m_sum, m_h;
    std::vector<float> m_impulse;
    int m_taps = 0, m_fill = 0, m_head = 0;
};
class ParametricNode : public AudioNode {
public:
    static constexpr int kBands = 7 + 8 + 8;
    static int configure(const Effect &e, double time, Band *bands) {
        static const Keys on("band", 5), freq("frequency", 5), gain("gain", 5), q("q", 5), kind("type", 5);
        static const Shape shapes[7] = {Peak, LowShelf, HighShelf, Notch, LowPass, HighPass, BandPass};
        const bool proportional = e.param(u"propQ"_s, time) >= 0.5;
        int n = 0;
        bands[n++].set(LowShelf, e.param(u"lowFrequency"_s, time), e.param(u"lowGain"_s, time), e.param(u"lowQ"_s, time), e.param(u"lowOn"_s, time) >= 0.5);
        for (int i = 0; i < 5; ++i) {
            const Shape shape = shapes[std::clamp(int(e.param(kind[i], time)), 0, 6)];
            const double db = e.param(gain[i], time);
            double width = e.param(q[i], time);
            if (proportional && shape == Peak) width *= std::clamp(std::abs(db) / 6, 0.3, 3.0);
            bands[n++].set(shape, e.param(freq[i], time), db, width, e.param(on[i], time) >= 0.5);
        }
        bands[n++].set(HighShelf, e.param(u"highFrequency"_s, time), e.param(u"highGain"_s, time), e.param(u"highQ"_s, time), e.param(u"highOn"_s, time) >= 0.5);
        for (int pass = 0; pass < 2; ++pass) {
            const bool high = pass == 0;
            const bool enabled = e.param(high ? u"hpOn"_s : u"lpOn"_s, time) >= 0.5;
            const double hz = e.param(high ? u"hpFrequency"_s : u"lpFrequency"_s, time);
            double qs[8];
            const int sections = butterworthQs(kSlopes[std::clamp(int(e.param(high ? u"hpSlope"_s : u"lpSlope"_s, time)), 0, 5)], qs);
            for (int s = 0; s < 8; ++s) {
                if (s < sections && qs[s] < 0)
                    bands[n++].set(high ? HighPass1 : LowPass1, hz, 0, 0.707, enabled);
                else bands[n++].set(high ? HighPass : LowPass, hz, 0, s < sections ? qs[s] : 0.707, enabled && s < sections);
            }
        }
        return n;
    }
    static double autoGainDb(const Effect &e, double time, double rate) {
        if (e.param(u"autoGain"_s, time) < 0.5) return 0;
        Band bands[kBands]; configure(e, time, bands);
        double sum = 0;
        const int points = 31;
        for (int p = 0; p < points; ++p) {
            const double hz = 40 * std::pow(12000.0 / 40, double(p) / (points - 1));
            for (int b = 0; b < 7; ++b) {
                const Shape shape = bands[b].shape;
                if (!bands[b].on || (shape != Peak && shape != LowShelf && shape != HighShelf)) continue;
                bands[b].step(0, rate); sum += bands[b].filter.responseDb(hz, rate);
            }
        }
        return std::clamp(-sum / points, -24.0, 24.0);
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        static const Keys dynKey("dynamic", 5), threshKey("threshold", 5), channelKey("channel", 5), gainKey("gain", 5), freqKey("frequency", 5), qKey("q", 5);
        if (const int listen = std::clamp(int(e.param(u"listen"_s, time)), 0, 9); listen > 0) {
            static const QString hzKeys[9] = {u"hpFrequency"_s, u"lowFrequency"_s, u"frequency1"_s, u"frequency2"_s, u"frequency3"_s,
                                              u"frequency4"_s, u"frequency5"_s, u"highFrequency"_s, u"lpFrequency"_s};
            static const QString qKeys[9] = {{}, u"lowQ"_s, u"q1"_s, u"q2"_s, u"q3"_s, u"q4"_s, u"q5"_s, u"highQ"_s, {}};
            const QString &qk = qKeys[listen - 1];
            m_listen.set(BandPass, e.param(hzKeys[listen - 1], time), 0, qk.isEmpty() ? 1.0 : std::max(0.3, e.param(qk, time)));
            runBands(&m_listen, 1, samples, frames, rate); return;
        }
        const int n = configure(e, time, m_bands);
        if (e.param(u"phase"_s, time) >= 0.5) {
            const int taps = linearTaps(rate);
            std::array<double, kBands * 4> now{};
            for (int b = 0; b < kBands; ++b) {
                const bool used = b < n && m_bands[b].on;
                now[size_t(b * 4)] = used ? m_bands[b].octave.target : 0; now[size_t(b * 4 + 1)] = used ? m_bands[b].gain.target : 0;
                now[size_t(b * 4 + 2)] = used ? m_bands[b].q.target : 0; now[size_t(b * 4 + 3)] = used ? 1 + int(m_bands[b].shape) : 0;
            }
            if (now != m_firKey || rate != m_firRate || !m_fir.ready()) {
                m_firKey = now; m_firRate = rate;
                for (int b = 0; b < n; ++b) { m_firBands[b] = m_bands[b]; m_firBands[b].step(0, rate); }
                m_fir.design([&](double hz) {
                    double db = 0;
                    for (int b = 0; b < n; ++b)
                        if (m_firBands[b].on) db += m_firBands[b].filter.responseDb(std::max(hz, 1.0), rate);
                    return std::clamp(db, -120.0, 48.0);
                }, taps, rate);
            }
            m_fir.process(samples, frames); m_linear = true; applyMaster(e, time, samples, frames, rate); return;
        }
        m_linear = false;
        int mode[kBands] = {};
        bool anyDynamic = false;
        double threshold[5] = {}, setGain[5] = {};
        for (int i = 0; i < 5; ++i) {
            mode[1 + i] = std::clamp(int(e.param(channelKey[i], time)), 0, 2); m_dynamic[i] = e.param(dynKey[i], time) >= 0.5 && m_bands[1 + i].on;
            anyDynamic |= m_dynamic[i]; threshold[i] = e.param(threshKey[i], time); setGain[i] = e.param(gainKey[i], time);
            if (m_dynamic[i]) {
                const double design[3] = {e.param(freqKey[i], time), std::max(0.3, e.param(qKey[i], time)), double(rate)};
                if (!std::equal(design, design + 3, m_detDesign[i])) {
                    m_detector[i].design(BandPass, design[0], 0, design[1], rate);
                    std::copy(design, design + 3, m_detDesign[i]);
                }
            }
        }
        bool anyMs = false;
        for (int b = 0; b < n; ++b) anyMs |= mode[b] != 0;
        if (!anyDynamic && !anyMs) {
            const bool quiet = e.param(u"ultraQuiet"_s, time) >= 0.5;
            runBands(m_bands, n, samples, frames, rate, quiet ? 1 : 32);
        } else {
            const double k = SmoothFilter::glide(32, rate);
            const double attack = coefficient(5, rate), release = coefficient(120, rate);
            for (int start = 0; start < frames; start += 32) {
                const int end = std::min(frames, start + 32);
                for (int i = 0; i < 5; ++i) {
                    if (!m_dynamic[i]) continue;
                    for (int s = start; s < end; ++s) {
                        const float l = samples[s * 2], r = samples[s * 2 + 1];
                        const float x = mode[1 + i] == 2 ? 0.5f * (l - r) : 0.5f * (l + r);
                        const double y = m_detector[i].run(x, 0);
                        m_env[i] = m_follow[i].run(y * y, attack, release);
                    }
                    const double levelDb = 10 * std::log10(std::max(2 * m_env[i], 1e-12));
                    const double amount = std::clamp((levelDb - threshold[i]) / 10, 0.0, 1.0);
                    m_bands[1 + i].gain.set(setGain[i] * amount);
                }
                for (int b = 0; b < n; ++b) {
                    Band &band = m_bands[b]; band.step(k, rate);
                    if (!band.on) continue;
                    if (mode[b] == 0) {
                        for (int s = start; s < end; ++s) {
                            samples[s * 2] = band.filter.run(samples[s * 2], 0); samples[s * 2 + 1] = band.filter.run(samples[s * 2 + 1], 1);
                        }
                    } else {
                        for (int s = start; s < end; ++s) {
                            float mid = 0.5f * (samples[s * 2] + samples[s * 2 + 1]), side = 0.5f * (samples[s * 2] - samples[s * 2 + 1]);
                            (mode[b] == 1 ? mid : side) = band.filter.run(mode[b] == 1 ? mid : side, 0); samples[s * 2] = mid + side;
                            samples[s * 2 + 1] = mid - side;
                        }
                    }
                }
            }
        }
        applyMaster(e, time, samples, frames, rate);
    }
    static int linearTaps(int rate) { return rate > 50000 ? 16384 : 8192; }
    void applyMaster(const Effect &e, double time, float *samples, int frames, int rate) {
        double offset = 0;
        if (e.param(u"autoGain"_s, time) >= 0.5) {
            std::array<double, 7 * 4> now{};
            for (int b = 0; b < 7; ++b) {
                now[size_t(b * 4)] = m_bands[b].octave.target; now[size_t(b * 4 + 1)] = m_bands[b].gain.target;
                now[size_t(b * 4 + 2)] = m_bands[b].q.target; now[size_t(b * 4 + 3)] = m_bands[b].on ? 1 + int(m_bands[b].shape) : 0;
            }
            if (now != m_autoKey || rate != m_autoRate) { m_autoKey = now; m_autoRate = rate; m_autoDb = autoGainDb(e, time, rate); }
            offset = m_autoDb;
        }
        m_master.set(dbToGain(e.param(u"master"_s, time) + offset)); applyGain(m_master, samples, frames, rate);
    }
    int latency() const override { return m_linear ? m_fir.latency() : 0; }
    void reset() override {
        for (Band &b : m_bands) b.reset();
        m_listen.reset(); m_fir.clear(); m_master.reset();
        for (int i = 0; i < 5; ++i) { m_detector[i].clear(); m_follow[i] = {}; m_env[i] = 0; }
    }
private:
    LinearFir m_fir;
    bool m_linear = false;
    Band m_firBands[kBands];
    std::array<double, kBands * 4> m_firKey{};
    int m_firRate = 0;
    bool m_dynamic[5] = {};
    Biquad m_detector[5];
    double m_detDesign[5][3] = {};
    Follower m_follow[5];
    double m_env[5] = {};
    Band m_bands[kBands]; Band m_listen; Smoothed m_master;
    std::array<double, 7 * 4> m_autoKey{};
    int m_autoRate = 0;
    double m_autoDb = 0;
};
class LoudnessContourNode : public AudioNode {
public:
    static void configure(const Effect &e, double time, Band *bands) {
        const double level = std::clamp(e.param(u"level"_s, time), 0.0, 40.0) * std::clamp(e.param(u"amount"_s, time) / 100, 0.0, 1.0);
        bands[0].set(LowShelf, 150, 0.3 * level, 0.6); bands[1].set(HighShelf, 10000, 0.1 * level, 0.6);
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        configure(e, time, m_bands); runBands(m_bands, 2, samples, frames, rate);
        m_output.set(dbToGain(e.param(u"output"_s, time))); applyGain(m_output, samples, frames, rate);
    }
    void reset() override {
        for (Band &b : m_bands) b.reset();
        m_output.reset();
    }
private:
    Band m_bands[2]; Smoothed m_output;
};
class GraphicNode : public AudioNode {
public:
    explicit GraphicNode(int count) : m_count(count), m_bands(size_t(count)), m_targets(size_t(count), 0.0), m_gains(size_t(count), 0.0) {}
    static void targets(const Effect &e, double time, int count, double *out) {
        static const Keys keys("band", 30);
        const double scale = e.param(u"range"_s, time) / 48.0;
        for (int i = 0; i < count; ++i) out[i] = e.param(keys[i], time) * scale;
    }
    static bool matched(const Effect &e, double time) { return e.param(u"accuracy"_s, time) >= 0.5; }
    static void solve(int count, const double *target, double *gains, int rate) {
        const std::vector<double> &centers = graphicBands(count);
        const double q = graphicQ(count);
        const double nyquistish = 0.45 * rate;
        auto response = [&](int band, double gain, double hz) {
            Biquad f; f.design(Peak, centers[size_t(band)], gain, q, rate);
            return f.responseDb(hz, rate);
        };
        double m[30][31];
        for (int j = 0; j < count; ++j)
            for (int i = 0; i < count; ++i) m[j][i] = centers[size_t(j)] < nyquistish ? response(i, 12, centers[size_t(j)]) / 12 : (i == j ? 1.0 : 0.0);
        for (int i = 0; i < count; ++i) gains[i] = target[i];
        for (int step = 0; step < 4; ++step) {
            double a[30][31];
            for (int j = 0; j < count; ++j) {
                double actual = 0;
                for (int i = 0; i < count; ++i)
                    actual += centers[size_t(j)] < nyquistish ? response(i, gains[i], centers[size_t(j)]) : (i == j ? gains[i] : 0.0);
                for (int i = 0; i < count; ++i) a[j][i] = m[j][i];
                a[j][count] = target[j] - actual;
            }
            for (int c = 0; c < count; ++c) {
                int pivot = c;
                for (int r = c + 1; r < count; ++r)
                    if (std::abs(a[r][c]) > std::abs(a[pivot][c])) pivot = r;
                if (pivot != c)
                    for (int k = 0; k <= count; ++k) std::swap(a[c][k], a[pivot][k]);
                for (int r = c + 1; r < count; ++r) {
                    const double f = a[r][c] / a[c][c];
                    for (int k = c; k <= count; ++k) a[r][k] -= f * a[c][k];
                }
            }
            double change = 0;
            for (int c = count - 1; c >= 0; --c) {
                double v = a[c][count];
                for (int k = c + 1; k < count; ++k) v -= a[c][k] * a[k][count];
                a[c][count] = v / a[c][c];
            }
            for (int i = 0; i < count; ++i) {
                const double next = std::clamp(gains[i] + a[i][count], -40.0, 40.0);
                change = std::max(change, std::abs(next - gains[i])); gains[i] = next;
            }
            if (change < 0.01) break;
        }
    }
    static void configure(const Effect &e, double time, int count, Band *bands, int rate = 48000) {
        const std::vector<double> &centers = graphicBands(count);
        const double q = graphicQ(count);
        double target[30], gains[30];
        targets(e, time, count, target);
        if (matched(e, time))
            solve(count, target, gains, rate);
        else std::copy(target, target + count, gains);
        for (int i = 0; i < count; ++i) bands[i].set(Peak, centers[size_t(i)], gains[i], q);
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        double target[30];
        targets(e, time, m_count, target);
        const bool match = matched(e, time);
        if (rate != m_rate || match != m_matched || !std::equal(target, target + m_count, m_targets.begin())) {
            std::copy(target, target + m_count, m_targets.begin());
            if (match)
                solve(m_count, target, m_gains.data(), rate);
            else std::copy(target, target + m_count, m_gains.begin());
            m_rate = rate; m_matched = match;
        }
        const std::vector<double> &centers = graphicBands(m_count);
        const double q = graphicQ(m_count);
        for (int i = 0; i < m_count; ++i) m_bands[size_t(i)].set(Peak, centers[size_t(i)], m_gains[size_t(i)], q);
        runBands(m_bands, m_count, samples, frames, rate); m_master.set(dbToGain(e.param(u"master"_s, time)));
        applyGain(m_master, samples, frames, rate);
    }
    void reset() override {
        for (Band &b : m_bands) b.reset();
        m_master.reset();
    }
private:
    int m_count;
    std::vector<Band> m_bands;
    std::vector<double> m_targets, m_gains;
    Smoothed m_master;
    int m_rate = 0;
    bool m_matched = false;
};
std::vector<double> landen(double k) {
    std::vector<double> v;
    for (int i = 0; i < 12 && k > 1e-15; ++i) { k = std::pow(k / (1 + std::sqrt(1 - k * k)), 2); v.push_back(k); }
    return v;
}
cplx cde(cplx u, double k) {
    const std::vector<double> v = landen(k);
    cplx w = std::cos(u * M_PI / 2.0);
    for (auto it = v.rbegin(); it != v.rend(); ++it) w = (1 + *it) * w / (1.0 + *it * w * w);
    return w;
}
cplx sne(cplx u, double k) {
    const std::vector<double> v = landen(k);
    cplx w = std::sin(u * M_PI / 2.0);
    for (auto it = v.rbegin(); it != v.rend(); ++it) w = (1 + *it) * w / (1.0 + *it * w * w);
    return w;
}
cplx asne(cplx w, double k) {
    const std::vector<double> v = landen(k);
    double previous = k;
    for (double vn : v) { w = w / (1.0 + std::sqrt(1.0 - w * w * previous * previous)) * 2.0 / (1 + vn); previous = vn; }
    return 1.0 - 2.0 / M_PI * std::acos(w);
}

struct Prototype {
    std::vector<cplx> poles, zeros;
    double dcGain = 1;
};
Prototype prototype(int type, int order, double rippleDb, double stopDb) {
    Prototype p;
    const int n = order;
    if (type == 1) {
        for (int k = 0; k < n; ++k) p.poles.push_back(std::polar(1.0, M_PI * (2 * k + n + 1) / (2.0 * n)));
    } else if (type == 2) {
        const double eps = std::sqrt(std::pow(10.0, rippleDb / 10) - 1);
        const double mu = std::asinh(1 / eps) / n;
        for (int k = 1; k <= n; ++k) {
            const double theta = M_PI * (2 * k - 1) / (2.0 * n);
            p.poles.push_back({-std::sinh(mu) * std::sin(theta), std::cosh(mu) * std::cos(theta)});
        }
        p.dcGain = n % 2 ? 1 : 1 / std::sqrt(1 + eps * eps);
    } else if (type == 3) {
        const double ep = std::sqrt(std::pow(10.0, rippleDb / 10) - 1), es = std::sqrt(std::pow(10.0, stopDb / 10) - 1);
        const double k1 = ep / es, k1p = std::sqrt(1 - k1 * k1);
        const int half = n / 2;
        double product = 1;
        for (int i = 1; i <= half; ++i) product *= sne((2.0 * i - 1) / n, k1p).real();
        const double kp = std::pow(k1p, n) * std::pow(product, 4);
        const double k = std::sqrt(1 - kp * kp);
        const cplx v0 = -cplx(0, 1) * asne(cplx(0, 1) / ep, k1) / double(n);
        for (int i = 1; i <= half; ++i) {
            const double ui = (2.0 * i - 1) / n;
            const cplx zeta = cde(ui, k);
            const cplx zero = cplx(0, 1) / (k * zeta);
            p.zeros.push_back(zero); p.zeros.push_back(std::conj(zero));
            const cplx pole = cplx(0, 1) * cde(ui - cplx(0, 1) * v0, k);
            p.poles.push_back(pole); p.poles.push_back(std::conj(pole));
        }
        if (n % 2) p.poles.push_back(cplx(0, 1) * sne(cplx(0, 1) * v0, k));
        p.dcGain = n % 2 ? 1 : 1 / std::sqrt(1 + ep * ep);
    } else {
        std::vector<double> a(size_t(n) + 1);
        auto factorial = [](int x) { double f = 1; for (int i = 2; i <= x; ++i) f *= i; return f; };
        for (int k = 0; k <= n; ++k) a[size_t(k)] = factorial(2 * n - k) / (std::pow(2.0, n - k) * factorial(k) * factorial(n - k));
        auto poly = [&](cplx s) { cplx y = 0; for (int k = n; k >= 0; --k) y = y * s + a[size_t(k)]; return y; };
        std::vector<cplx> roots(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) roots[size_t(i)] = std::pow(cplx(0.4, 0.9), i) * 2.0;
        for (int iteration = 0; iteration < 500; ++iteration) {
            double moved = 0;
            for (int i = 0; i < n; ++i) {
                cplx denominator = a[size_t(n)];
                for (int j = 0; j < n; ++j)
                    if (j != i) denominator *= roots[size_t(i)] - roots[size_t(j)];
                const cplx delta = poly(roots[size_t(i)]) / denominator;
                roots[size_t(i)] -= delta; moved = std::max(moved, std::abs(delta));
            }
            if (moved < 1e-14) break;
        }
        auto magnitude = [&](double w) { return std::abs(a[0] / poly(cplx(0, w))); };
        double lo = 0.01, hi = 100;
        for (int i = 0; i < 100; ++i) { const double mid = std::sqrt(lo * hi); (magnitude(mid) > M_SQRT1_2 ? lo : hi) = mid; }
        for (cplx r : roots) p.poles.push_back(r / lo);
    }
    return p;
}

class ScientificNode : public AudioNode {
public:
    static int design(const Effect &e, double time, double rate, Biquad *sections, int capacity) {
        const int type = std::clamp(int(e.param(u"type"_s, time)), 0, 3);
        const int mode = std::clamp(int(e.param(u"mode"_s, time)), 0, 3);
        const int order = std::clamp(int(e.param(u"order"_s, time)), 1, 12);
        const double ripple = std::max(0.01, e.param(u"ripple"_s, time)), stop = std::max(ripple + 1, e.param(u"attenuation"_s, time));
        double low = std::clamp(e.param(u"cutoff"_s, time), 10.0, rate * 0.45);
        double high = std::clamp(e.param(u"highCutoff"_s, time), 10.0, rate * 0.45);
        if (mode >= 2 && high < low * 1.01) high = low * 1.01;
        const Prototype proto = prototype(type, order, ripple, stop);
        auto warp = [rate](double hz) { return 2 * rate * std::tan(M_PI * hz / rate); };
        const double wl = warp(low), wh = warp(high), w0 = std::sqrt(wl * wh), bw = wh - wl;
        std::vector<cplx> poles, zeros;
        int atInfinity = 0, atOrigin = 0;
        const int extra = int(proto.poles.size() - proto.zeros.size());
        auto quadratic = [](cplx b, cplx c, std::vector<cplx> &into) {
            const cplx d = std::sqrt(b * b - 4.0 * c);
            into.push_back((-b + d) / 2.0); into.push_back((-b - d) / 2.0);
        };
        if (mode == 0) {
            for (cplx p : proto.poles) poles.push_back(p * wl);
            for (cplx z : proto.zeros) zeros.push_back(z * wl);
            atInfinity = extra;
        } else if (mode == 1) {
            for (cplx p : proto.poles) poles.push_back(wl / p);
            for (cplx z : proto.zeros) zeros.push_back(wl / z);
            atOrigin = extra;
        } else if (mode == 2) {
            for (cplx p : proto.poles) quadratic(-p * bw, w0 * w0, poles);
            for (cplx z : proto.zeros) quadratic(-z * bw, w0 * w0, zeros);
            atOrigin = extra; atInfinity = extra;
        } else {
            for (cplx p : proto.poles) quadratic(-bw / p, w0 * w0, poles);
            for (cplx z : proto.zeros) quadratic(-bw / z, w0 * w0, zeros);
            for (int i = 0; i < extra; ++i) { zeros.push_back(cplx(0, w0)); zeros.push_back(cplx(0, -w0)); }
        }
        auto toZ = [rate](cplx s) { return (2 * rate + s) / (2 * rate - s); };
        std::vector<cplx> zp, zz;
        for (cplx p : poles) zp.push_back(toZ(p));
        for (cplx z : zeros) zz.push_back(toZ(z));
        for (int i = 0; i < atInfinity; ++i) zz.push_back(-1);
        for (int i = 0; i < atOrigin; ++i) zz.push_back(1);
        auto pairUp = [](std::vector<cplx> roots) {
            std::vector<std::pair<cplx, cplx>> pairs;
            std::vector<cplx> real;
            std::sort(roots.begin(), roots.end(), [](cplx a, cplx b) { return std::abs(a) > std::abs(b); });
            std::vector<bool> used(roots.size(), false);
            for (size_t i = 0; i < roots.size(); ++i) {
                if (used[i]) continue;
                if (std::abs(roots[i].imag()) < 1e-9) { real.push_back(roots[i].real()); used[i] = true; continue; }
                size_t best = i;
                double bestDistance = 1e300;
                for (size_t j = i + 1; j < roots.size(); ++j)
                    if (!used[j] && std::abs(roots[j] - std::conj(roots[i])) < bestDistance) {
                        best = j; bestDistance = std::abs(roots[j] - std::conj(roots[i]));
                    }
                used[i] = used[best] = true; pairs.push_back({roots[i], std::conj(roots[i])});
            }
            for (size_t i = 0; i < real.size(); i += 2) pairs.push_back({real[i], i + 1 < real.size() ? real[i + 1] : cplx(0, 0)});
            return pairs;
        };
        const auto polePairs = pairUp(zp), zeroPairs = pairUp(zz);
        const int count = std::min<int>(capacity, int(polePairs.size()));
        for (int s = 0; s < count; ++s) {
            Biquad &b = sections[s];
            const auto [p1, p2] = polePairs[size_t(s)];
            b.a1 = -(p1 + p2).real(); b.a2 = (p1 * p2).real();
            if (size_t(s) < zeroPairs.size()) {
                const auto [z1, z2] = zeroPairs[size_t(s)];
                b.b0 = 1; b.b1 = -(z1 + z2).real(); b.b2 = (z1 * z2).real();
            } else { b.b0 = 1; b.b1 = 0; b.b2 = 0; }
        }
        double reference = 0;
        if (mode == 1)
            reference = rate / 2;
        else if (mode == 2) reference = rate / M_PI * std::atan(w0 / (2 * rate));
        double totalDb = 0;
        for (int s = 0; s < count; ++s) totalDb += sections[s].responseDb(reference, rate);
        const double scale = proto.dcGain / dbToGain(totalDb) * dbToGain(e.param(u"gain"_s, time));
        if (count > 0) { sections[0].b0 *= scale; sections[0].b1 *= scale; sections[0].b2 *= scale; }
        return count;
    }
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        static const QString keys[] = {u"type"_s, u"mode"_s, u"order"_s, u"ripple"_s, u"attenuation"_s, u"cutoff"_s, u"highCutoff"_s, u"gain"_s};
        double now[8];
        bool changed = m_count < 0 || rate != m_designedRate;
        m_designedRate = rate;
        for (int i = 0; i < 8; ++i) { now[i] = e.param(keys[i], time); changed |= now[i] != m_designed[i]; }
        if (changed) {
            Biquad fresh[kMax];
            const int count = design(e, time, rate, fresh, kMax);
            for (int s = 0; s < count; ++s) { fresh[s].z1 = m_sections[s].z1; fresh[s].z2 = m_sections[s].z2; m_sections[s] = fresh[s]; }
            if (count != m_count)
                for (int s = 0; s < kMax; ++s) m_sections[s].clear();
            m_count = count;
            std::copy(now, now + 8, m_designed);
        }
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                float x = samples[i * 2 + c];
                for (int s = 0; s < m_count; ++s) x = m_sections[s].run(x, c);
                samples[i * 2 + c] = std::isfinite(x) ? x : 0.0f;
            }
    }
    void reset() override {
        for (Biquad &b : m_sections) b.clear();
    }
    static constexpr int kMax = 24;
private:
    Biquad m_sections[kMax];
    int m_count = -1;
    double m_designed[8] = {};
    int m_designedRate = 0;
};
const double kFftPoints[8] = {30, 80, 200, 500, 1200, 3000, 7000, 16000};
double fftCurveDb(const double *gains, double hz) {
    const double x = std::log(std::max(hz, 1.0));
    if (x <= std::log(kFftPoints[0])) return gains[0];
    for (int i = 0; i < 7; ++i) {
        const double a = std::log(kFftPoints[i]), b = std::log(kFftPoints[i + 1]);
        if (x <= b) { const double t = (x - a) / (b - a), s = 0.5 - 0.5 * std::cos(M_PI * t); return gains[i] + (gains[i + 1] - gains[i]) * s; }
    }
    return gains[7];
}

class FftFilterNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        static const Keys keys("point", 8);
        static const int sizes[4] = {1024, 2048, 4096, 8192};
        const int size = sizes[std::clamp(int(e.param(u"fftSize"_s, time)), 0, 3)];
        if (size != m_stft.size()) { m_stft.setup(size); m_gains.assign(size_t(size) / 2 + 1, 1.0f); m_designedDb[0] = NAN; }
        double db[8];
        bool changed = rate != m_designedRate;
        for (int i = 0; i < 8; ++i) { db[i] = e.param(keys[i], time); changed |= db[i] != m_designedDb[i]; }
        if (changed) {
            for (size_t k = 0; k < m_gains.size(); ++k) m_gains[k] = float(dbToGain(fftCurveDb(db, double(k) * rate / size)));
            std::copy(db, db + 8, m_designedDb);
            m_designedRate = rate;
        }
        m_stft.process(samples, frames, [this](int, std::complex<float> *bins) {
            for (size_t k = 0; k < m_gains.size(); ++k) bins[k] *= m_gains[k];
        });
    }
    int latency() const override { return m_stft.size(); }
    void reset() override { m_stft.clear(); }
private:
    Stft m_stft;
    std::vector<float> m_gains;
    double m_designedDb[8] = {NAN};
    int m_designedRate = 0;
};
class FilterCurveNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override {
        const int taps = filterCurveTaps(e);
        const QString curve = e.strings.value(u"curve"_s).toString();
        const double range = e.param(u"range"_s, 0), scale = e.param(u"scale"_s, 0);
        if (taps != m_taps || rate != m_rate || curve != m_curve || range != m_range || scale != m_scale) {
            const ToneCurve parsed = ToneCurve::parse(curve);
            const bool linear = scale >= 0.5;
            m_fir.design([&](double hz) { return filterCurveShapeDb(parsed, linear, range, hz); }, taps, rate); m_taps = taps;
            m_rate = rate; m_curve = curve; m_range = range; m_scale = scale;
        }
        m_fir.process(samples, frames); m_gain.set(dbToGain(e.param(u"output"_s, time))); applyGain(m_gain, samples, frames, rate);
    }
    void reset() override { m_fir.clear(); }
    int latency() const override { return m_fir.latency(); }
private:
    LinearFir m_fir;
    int m_taps = 0, m_rate = 0;
    QString m_curve;
    double m_range = NAN, m_scale = NAN;
    Smoothed m_gain;
};
}

int filterCurveTaps(const Effect &e) {
    static const int taps[4] = {2048, 4096, 8192, 16384};
    return taps[std::clamp(int(e.param(u"length"_s, 0)), 0, 3)];
}

static double filterCurveShapeDb(const ToneCurve &curve, bool linear, double range, double hz) {
    const double x = linear ? hz / 20000.0 : std::log(std::max(hz, 1.0) / 20.0) / std::log(1000.0);
    return (curve.atFlat(std::clamp(x, 0.0, 1.0)) - 0.5) * 2 * std::max(1.0, range);
}

double filterCurveDb(const Effect &e, double hz) {
    const ToneCurve curve = ToneCurve::parse(e.strings.value(u"curve"_s).toString());
    return filterCurveShapeDb(curve, e.param(u"scale"_s, 0) >= 0.5, e.param(u"range"_s, 0), hz) + e.param(u"output"_s, 0);
}

std::unique_ptr<AudioNode> makeEqNode(const QString &type) {
    if (type == "bass" || type == "treble" || type == "bandpass" || type == "simpleNotch") return std::make_unique<SimpleNode>(type);
    if (type == "eq" || type == "highpass" || type == "lowpass" || type == "bassTreble" || type == "tiltEq") return std::make_unique<FilterNode>(type);
    if (type == "notch") return std::make_unique<NotchNode>();
    if (type == "parametricEq") return std::make_unique<ParametricNode>();
    if (type == "loudnessContour") return std::make_unique<LoudnessContourNode>();
    if (type == "graphicEq10") return std::make_unique<GraphicNode>(10);
    if (type == "graphicEq20") return std::make_unique<GraphicNode>(20);
    if (type == "graphicEq30") return std::make_unique<GraphicNode>(30);
    if (type == "scientificFilter") return std::make_unique<ScientificNode>();
    if (type == "fftFilter") return std::make_unique<FftFilterNode>();
    if (type == "filterCurve") return std::make_unique<FilterCurveNode>();
    return nullptr;
}

double eqResponseDb(const Effect &e, double hz, double rate) {
    auto total = [&](Band *bands, int count) {
        double db = 0;
        for (int i = 0; i < count; ++i) {
            bands[i].step(0, rate);
            if (bands[i].on) db += bands[i].filter.responseDb(hz, rate);
        }
        return db;
    };
    const QString &type = e.type;
    if (type == "bass" || type == "treble" || type == "bandpass" || type == "simpleNotch") {
        Band band; SimpleNode(type).configure(e, 0, band);
        return total(&band, 1);
    }
    if (type == "eq" || type == "highpass" || type == "lowpass" || type == "bassTreble" || type == "tiltEq") {
        Band bands[FilterNode::kMax];
        const int n = FilterNode::configure(type, e, 0, bands);
        return total(bands, n) + FilterNode::outputDb(type, e, 0);
    }
    if (type == "notch") { Band bands[6]; NotchNode::configure(e, 0, bands); return total(bands, 6) + e.param(u"output"_s, 0); }
    if (type == "parametricEq") {
        Band bands[ParametricNode::kBands];
        const int n = ParametricNode::configure(e, 0, bands);
        return total(bands, n) + e.param(u"master"_s, 0) + ParametricNode::autoGainDb(e, 0, rate);
    }
    if (type == "loudnessContour") { Band bands[2]; LoudnessContourNode::configure(e, 0, bands); return total(bands, 2) + e.param(u"output"_s, 0); }
    if (type.startsWith("graphicEq")) {
        const int count = type.mid(9).toInt();
        Band bands[30]; GraphicNode::configure(e, 0, count, bands, int(rate));
        return total(bands, count) + e.param(u"master"_s, 0);
    }
    if (type == "scientificFilter") {
        Biquad sections[ScientificNode::kMax];
        const int n = ScientificNode::design(e, 0, rate, sections, ScientificNode::kMax);
        double db = 0;
        for (int s = 0; s < n; ++s) db += sections[s].responseDb(hz, rate);
        return db;
    }
    if (type == "fftFilter") {
        static const Keys keys("point", 8);
        double db[8];
        for (int i = 0; i < 8; ++i) db[i] = e.param(keys[i], 0);
        return fftCurveDb(db, hz);
    }
    if (type == "filterCurve") return filterCurveDb(e, hz);
    return NAN;
}

std::vector<double> audiorack::graphicBandCenters(int count) { return graphicBands(count); }

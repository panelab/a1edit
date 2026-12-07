// The effects Audition and Audacity have that were missing here: the
// multi-voice Chorus, a standalone Shelf Filter and the Graphic Phase
// Shifter.
#include "audiorack.h"

#include <array>
#include <complex>
#include <vector>

using namespace Qt::StringLiterals;
using namespace dsp;

namespace {

// ---- Chorus ----------------------------------------------------------------------------
// Audition's Chorus: up to twelve voices, each the sound a little late and
// a little off pitch. Every voice reads one delay line at its own place
// (Delay Time, spread over Spread), swung by its own slow LFO (Delay Rate,
// Modulation Depth), and sits at its own spot across the stereo field.

class ChorusVoicesNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (rate != m_rate) {
            m_rate = rate;
            m_line.resize(size_t(rate * 0.4));
            m_phase = 0;
        }
        const int voices = std::clamp(int(e.param(u"voices"_s, time) + 0.5), 1, kMaxVoices);
        const double base = std::clamp(e.param(u"delayTime"_s, time), 1.0, 100.0) * 0.001 * rate;
        const double spread = std::clamp(e.param(u"spread"_s, time), 0.0, 200.0) * 0.001 * rate;
        const double lfoRate = std::clamp(e.param(u"delayRate"_s, time), 0.01, 10.0);
        const double depth = std::clamp(e.param(u"depth"_s, time) / 100, 0.0, 1.0);
        const float feedback = float(std::clamp(e.param(u"feedback"_s, time) / 100, 0.0, 0.9));
        const double width = std::clamp(e.param(u"width"_s, time) / 100, 0.0, 1.0);
        m_dry.set(std::clamp(e.param(u"dry"_s, time) / 100, 0.0, 1.0));
        m_wet.set(std::clamp(e.param(u"wet"_s, time) / 100, 0.0, 1.0));
        m_output.set(dbToGain(e.param(u"output"_s, time)));
        const double glide = std::exp(-1.0 / (0.01 * rate));
        // Each voice: its delay, how far it swings (never past its own
        // delay, at most 8 ms), its LFO's rate and start, and its pan.
        std::array<double, kMaxVoices> at{}, swing{};
        std::array<float, kMaxVoices> left{}, right{};
        for (int v = 0; v < voices; ++v) {
            const double f = voices > 1 ? double(v) / (voices - 1) : 0.0;
            at[v] = base + spread * f;
            swing[v] = depth * std::min(at[v] * 0.5, 0.008 * rate);
            const double pan = voices > 1 ? (f * 2 - 1) * width * (v % 2 ? -1 : 1) : 0.0;
            left[v] = float(std::sqrt(0.5 * (1 - pan)));
            right[v] = float(std::sqrt(0.5 * (1 + pan)));
        }
        const float level = 1.0f / std::sqrt(float(voices));
        for (int i = 0; i < frames; ++i) {
            const float inL = samples[i * 2], inR = samples[i * 2 + 1];
            m_line.write(inL + m_last[0] * feedback, inR + m_last[1] * feedback);
            float wl = 0, wr = 0, backL = 0, backR = 0;
            for (int v = 0; v < voices; ++v) {
                const double p = m_phase * (1 + 0.11 * v) + double(v) / voices;
                const double d = at[v] + swing[v] * std::sin(2 * M_PI * p);
                // Both channels of the voice, mixed to its place.
                const float a = m_line.readCubic(0, d), b = m_line.readCubic(1, d);
                backL += a;
                backR += b;
                const float mono = 0.5f * (a + b), side = 0.5f * (a - b);
                wl += (mono * left[v] * float(M_SQRT2) + side) * level;
                wr += (mono * right[v] * float(M_SQRT2) - side) * level;
            }
            m_line.advance();
            m_phase += lfoRate / rate;
            if (m_phase >= 1024)
                m_phase -= 1024;
            // What goes round again is the voices' mean, never louder than
            // the line itself: fed the summed, panned voices, twelve of them
            // at high Feedback ran away.
            m_last[0] = backL / float(voices);
            m_last[1] = backR / float(voices);
            const float dry = float(m_dry.next(glide)), wet = float(m_wet.next(glide)), out = float(m_output.next(glide));
            samples[i * 2] = (inL * dry + wl * wet) * out;
            samples[i * 2 + 1] = (inR * dry + wr * wet) * out;
        }
    }
    void reset() override
    {
        m_line.clear();
        m_last = {};
        m_phase = 0;
        m_dry.reset();
        m_wet.reset();
        m_output.reset();
    }

private:
    static constexpr int kMaxVoices = 12;
    int m_rate = 0;
    DelayLine m_line;
    std::array<float, 2> m_last{};
    double m_phase = 0;
    Smoothed m_dry, m_wet, m_output;
};

// ---- Shelf Filter ----------------------------------------------------------------------
// Audacity's Shelf Filter: one low or high shelf with its corner, gain and
// slope. Designed again only when a value moves.

class ShelfNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        const int kind = e.param(u"kind"_s, time) >= 0.5 ? 1 : 0;
        const double hz = std::clamp(e.param(u"frequency"_s, time), 10.0, rate * 0.45);
        const double gain = std::clamp(e.param(u"gain"_s, time), -30.0, 30.0);
        const double q = std::clamp(e.param(u"slope"_s, time), 0.1, 2.0);
        if (kind != m_kind || hz != m_hz || gain != m_gain || q != m_q || rate != m_rate) {
            m_kind = kind; m_hz = hz; m_gain = gain; m_q = q; m_rate = rate;
            m_filter.design(kind ? HighShelf : LowShelf, hz, gain, q, rate);
        }
        for (int i = 0; i < frames; ++i) {
            samples[i * 2] = m_filter.run(samples[i * 2], 0);
            samples[i * 2 + 1] = m_filter.run(samples[i * 2 + 1], 1);
        }
    }
    void reset() override { m_filter.clear(); }

private:
    Biquad m_filter;
    int m_kind = -1, m_rate = 0;
    double m_hz = 0, m_gain = 0, m_q = 0;
};

// ---- Graphic Phase Shifter -------------------------------------------------------------
// Audition's Graphic Phase Shifter: the phase of each frequency turned by
// a drawn amount, the levels left alone. Five points (60 Hz to 12 kHz)
// set the curve, joined in straight lines over the logarithm of frequency
// and held flat beyond the ends; each STFT bin is turned by the curve's
// angle there. On the left, the right or both channels (one side alone
// widens or narrows a stereo image, or lines up two microphones).

class GraphicPhaseNode : public AudioNode {
public:
    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        static const int sizes[3] = {1024, 2048, 4096};
        const int size = sizes[std::clamp(int(e.param(u"fftSize"_s, time)), 0, 2)];
        std::array<double, 5> degrees{};
        static const QString keys[5] = {u"phase1"_s, u"phase2"_s, u"phase3"_s, u"phase4"_s, u"phase5"_s};
        for (int k = 0; k < 5; ++k)
            degrees[size_t(k)] = std::clamp(e.param(keys[k], time), -180.0, 180.0);
        if (size != m_stft.size() || rate != m_rate || degrees != m_degrees) {
            if (size != m_stft.size())
                m_stft.setup(size);
            m_rate = rate;
            m_degrees = degrees;
            static const double at[5] = {60, 250, 1000, 4000, 12000};
            const int bins = size / 2 + 1;
            m_turn.assign(size_t(bins), {1, 0});
            for (int b = 1; b < bins; ++b) {
                const double hz = double(b) * rate / size;
                double angle = degrees[4];
                if (hz <= at[0]) {
                    angle = degrees[0];
                } else {
                    for (int k = 0; k + 1 < 5; ++k)
                        if (hz <= at[k + 1]) {
                            const double f = std::log(hz / at[k]) / std::log(at[k + 1] / at[k]);
                            angle = degrees[size_t(k)] + (degrees[size_t(k + 1)] - degrees[size_t(k)]) * f;
                            break;
                        }
                }
                m_turn[size_t(b)] = std::polar(1.0f, float(angle * M_PI / 180));
            }
            // DC and Nyquist stay real.
            m_turn[0] = m_turn[size_t(bins - 1)] = {1, 0};
        }
        const int channel = std::clamp(int(e.param(u"channel"_s, time)), 0, 2); // both, left, right
        const int bins = m_stft.size() / 2 + 1;
        m_stft.processStereo(samples, frames, [&](std::complex<float> *l, std::complex<float> *r) {
            for (int b = 0; b < bins; ++b) {
                if (channel != 2)
                    l[b] *= m_turn[size_t(b)];
                if (channel != 1)
                    r[b] *= m_turn[size_t(b)];
            }
        });
    }
    void reset() override { m_stft.clear(); }
    int latency() const override { return m_stft.latency(); }

private:
    Stft m_stft;
    int m_rate = 0;
    std::array<double, 5> m_degrees{{1e9, 0, 0, 0, 0}};
    std::vector<std::complex<float>> m_turn;
};

}

std::unique_ptr<AudioNode> makeMoreNode(const QString &type)
{
    if (type == "chorusVoices")
        return std::make_unique<ChorusVoicesNode>();
    if (type == "shelf")
        return std::make_unique<ShelfNode>();
    if (type == "graphicPhase")
        return std::make_unique<GraphicPhaseNode>();
    return nullptr;
}

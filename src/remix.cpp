#include "remix.h"

#include "audiodecoder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace remix {

namespace {

constexpr int kRate = 22050;
constexpr double kHop = 0.05; // seconds per feature
constexpr int kBands = 8;

struct Feature {
    std::array<float, kBands> bands{};
    float loudness = 0; // log energy
    float onset = 0;    // how much louder than just before
};

// One feature per hop: Goertzel magnitudes at octave-spaced frequencies,
// normalized, plus loudness.
std::vector<Feature> features(const QString &path, double in, double duration)
{
    AudioDecoder decoder(path, kRate, 2, false, false);
    std::vector<Feature> out;
    if (!decoder.isOpen())
        return out;
    const int hop = int(kRate * kHop);
    const int count = int(duration / kHop);
    std::vector<float> stereo(size_t(hop) * 2);
    std::vector<float> mono(hop);
    static const double freqs[kBands] = {80, 160, 320, 640, 1280, 2560, 5120, 9000};
    out.reserve(count);
    const qint64 first = std::llround(in * kRate);
    for (int i = 0; i < count; ++i) {
        decoder.read(first + qint64(i) * hop, hop, stereo.data());
        double energy = 0;
        for (int s = 0; s < hop; ++s) {
            mono[s] = 0.5f * (stereo[2 * s] + stereo[2 * s + 1]);
            energy += double(mono[s]) * mono[s];
        }
        Feature f;
        double norm = 0;
        for (int b = 0; b < kBands; ++b) {
            const double w = 2 * M_PI * freqs[b] / kRate, coeff = 2 * std::cos(w);
            double s1 = 0, s2 = 0;
            for (int s = 0; s < hop; ++s) {
                const double s0 = mono[s] + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double power = std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2);
            f.bands[b] = float(std::log1p(power));
            norm += double(f.bands[b]) * f.bands[b];
        }
        norm = std::sqrt(norm);
        if (norm > 1e-9)
            for (float &v : f.bands)
                v = float(v / norm);
        f.loudness = float(10 * std::log10(energy / hop + 1e-10));
        out.push_back(f);
    }
    for (size_t i = 1; i < out.size(); ++i)
        out[i].onset = std::max(0.0f, out[i].loudness - out[i - 1].loudness);
    return out;
}

double alike(const Feature &a, const Feature &b)
{
    double dot = 0;
    for (int i = 0; i < kBands; ++i)
        dot += double(a.bands[i]) * b.bands[i];
    const double level = std::exp(-std::abs(a.loudness - b.loudness) / 6);
    return dot * level;
}

// How alike the sound is around a jump from hop `a` to hop `a + shift`
// (2 s either side), with a little favor for a jump on a beat; -1 when the
// jump doesn't fit.
double jumpScore(const std::vector<Feature> &f, int a, int shift)
{
    const int n = int(f.size());
    const int window = 40, margin = 20;
    const int b = a + shift;
    if (a < margin || a >= n - margin || b < margin || b >= n - margin || std::abs(shift) < 2)
        return -1;
    double sum = 0;
    int count = 0;
    for (int k = -window; k <= window; k += 2) {
        const int i = a + k, j = b + k;
        if (i < 0 || j < 0 || i >= n || j >= n)
            continue;
        sum += alike(f[i], f[j]);
        ++count;
    }
    if (!count)
        return -1;
    const double beat = std::min(1.0, double(f[a].onset + f[b].onset) / 12);
    return sum / count * (0.9 + 0.1 * beat);
}

// The best jump of `shift` hops with its cut in [from, to), or -1.
int bestJump(const std::vector<Feature> &f, int shift, int from, int to, double *score)
{
    int best = -1;
    double bestScore = -1;
    for (int a = std::max(0, from); a < std::min(int(f.size()), to); ++a)
        if (const double s = jumpScore(f, a, shift); s > bestScore) {
            bestScore = s;
            best = a;
        }
    if (score)
        *score = bestScore;
    return best;
}

}

QVector<Jump> plan(const QString &path, double in, double duration, double target, const Options &options, int *variations)
{
    if (variations)
        *variations = 0;
    QVector<Jump> out;
    if (duration <= 0 || target <= 0 || std::abs(duration - target) < kHop)
        return out;
    const std::vector<Feature> f = features(path, in, duration);
    const int n = int(f.size());
    const int total = int(std::lround((duration - target) / kHop));
    const int segments = std::clamp(options.segments, 1, 4);
    // Pieces at least 2 s long between cuts.
    const int minPiece = 40;
    // The first jump's candidates, best first, at least a second apart.
    const int firstShift = total / segments;
    struct Candidate {
        int a;
        double score;
    };
    std::vector<Candidate> ranked;
    for (int a = 0; a < (segments > 1 ? n / segments : n); ++a)
        if (const double s = jumpScore(f, a, firstShift); s >= 0)
            ranked.push_back({a, s});
    std::sort(ranked.begin(), ranked.end(), [](const Candidate &x, const Candidate &y) { return x.score > y.score; });
    std::vector<Candidate> distinct;
    for (const Candidate &c : ranked) {
        if (std::any_of(distinct.begin(), distinct.end(), [&](const Candidate &d) { return std::abs(d.a - c.a) < 20; }))
            continue;
        distinct.push_back(c);
        if (distinct.size() >= 5)
            break;
    }
    if (distinct.empty())
        return out;
    if (variations)
        *variations = int(distinct.size());
    const Candidate first = distinct[size_t(std::clamp(options.variation, 0, int(distinct.size()) - 1))];
    // With several segments, each jump takes its share of the change; the
    // first sits in the first part of the music, the rest after it, each
    // cut a piece past where the one before picked up.
    int a = first.a, done = 0;
    double score = first.score;
    for (int i = 0; i < segments; ++i) {
        const int shift = i == segments - 1 ? total - done : firstShift;
        if (i > 0) {
            const int from = out.isEmpty() ? 0 : int(std::lround((out.last().to - in) / kHop)) + minPiece;
            a = bestJump(f, shift, from, n, &score);
            if (a < 0 || score < 0)
                return {};
        }
        // The first jump of a multi-cut plan must leave room for the rest.
        if (i == 0 && segments > 1 && a + shift + minPiece * (segments - 1) >= n)
            return {};
        Jump jump;
        jump.from = in + a * kHop;
        jump.to = in + (a + shift) * kHop;
        jump.score = std::clamp(score, 0.0, 1.0);
        out.append(jump);
        done += shift;
    }
    return out;
}

Jump find(const QString &path, double in, double duration, double target)
{
    Jump best;
    if (duration <= 0 || target <= 0 || std::abs(duration - target) < kHop)
        return best;
    const std::vector<Feature> f = features(path, in, duration);
    const int n = int(f.size());
    const int shift = int(std::lround((duration - target) / kHop)); // hops skipped (negative: repeated)
    // Compare 2 s either side, and keep a second clear of the ends so the
    // music starts and ends as it did.
    const int window = 40, margin = 20;
    double bestScore = -1;
    int bestA = -1;
    for (int a = margin; a < n - margin; ++a) {
        const int b = a + shift;
        if (b < margin || b >= n - margin || std::abs(shift) < 2)
            continue;
        double sum = 0;
        int count = 0;
        for (int k = -window; k <= window; k += 2) {
            const int i = a + k, j = b + k;
            if (i < 0 || j < 0 || i >= n || j >= n)
                continue;
            sum += alike(f[i], f[j]);
            ++count;
        }
        if (!count)
            continue;
        // A jump on a beat (both sides rising) hides best.
        const double beat = std::min(1.0, double(f[a].onset + f[b].onset) / 12);
        const double score = sum / count * (0.9 + 0.1 * beat);
        if (score > bestScore) {
            bestScore = score;
            bestA = a;
        }
    }
    if (bestA < 0)
        return best;
    best.from = in + bestA * kHop;
    best.to = in + (bestA + shift) * kHop;
    best.score = std::clamp(bestScore, 0.0, 1.0);
    return best;
}

}

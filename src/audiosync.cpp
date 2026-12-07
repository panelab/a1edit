#include "audiosync.h"

#include "audiodecoder.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace audiosync {

void BlockReader::read(qint64 sample, int frames, float *out)
{
    if (frames <= 0)
        return;
    if (frames > m_window) {
        m_decoder.read(sample, frames, out);
        return;
    }
    if (m_start < 0 || sample < m_start || sample + frames > m_start + m_frames) {
        // Walking backwards: the window ends at this read; else it starts here.
        const bool back = m_start >= 0 && sample < m_start;
        m_start = back ? std::max<qint64>(0, sample + frames - m_window) : sample;
        m_frames = m_window;
        m_buffer.assign(size_t(m_frames) * m_channels, 0.0f);
        m_decoder.read(m_start, int(m_frames), m_buffer.data());
    }
    std::copy_n(m_buffer.data() + size_t(sample - m_start) * m_channels, size_t(frames) * m_channels, out);
}

QVector<float> envelope(const QString &path, qint64 startUs, int hops)
{
    AudioDecoder decoder(path, 48000);
    QVector<float> out;
    if (!decoder.isOpen() || hops <= 0)
        return out;
    constexpr int hop = 480;
    constexpr int perBlock = 200; // two seconds a read
    out.reserve(hops);
    std::vector<float> buffer(size_t(hop) * perBlock * 2);
    const qint64 first = qMax<qint64>(0, startUs) * 48 / 1000;
    for (int done = 0; done < hops; done += perBlock) {
        const int count = std::min(perBlock, hops - done);
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        decoder.read(first + qint64(done) * hop, count * hop, buffer.data());
        for (int k = 0; k < count; ++k) {
            double sum = 0;
            const float *at = buffer.data() + size_t(k) * hop * 2;
            for (int s = 0; s < hop * 2; ++s)
                sum += double(at[s]) * at[s];
            out.append(float(std::sqrt(sum / (hop * 2))));
        }
    }
    for (int i = out.size() - 1; i > 0; --i)
        out[i] = std::max(0.0f, out[i] - out[i - 1]);
    return out;
}

namespace {

void fft(std::vector<std::complex<double>> &x, bool inverse)
{
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = 2 * M_PI / double(len) * (inverse ? 1 : -1);
        const std::complex<double> step(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1);
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<double> u = x[i + k], v = x[i + k + len / 2] * w;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
    if (inverse)
        for (auto &v : x)
            v /= double(n);
}

double score(const QVector<float> &a, const QVector<float> &b, int lag, bool evenOnly)
{
    double sum = 0;
    for (int i = 0; i < a.size(); i += evenOnly ? 2 : 1) {
        const int j = i + lag;
        if (j >= 0 && j < b.size())
            sum += double(a[i]) * b[j];
    }
    return sum;
}

}

int bestLag(const QVector<float> &a, const QVector<float> &b, int minLag, int maxLag, bool evenOnly)
{
    if (a.isEmpty() || b.isEmpty() || maxLag < minLag)
        return 0;
    size_t n = 1;
    while (n < size_t(a.size() + b.size()))
        n <<= 1;
    std::vector<std::complex<double>> fa(n), fb(n);
    for (int i = 0; i < a.size(); i += evenOnly ? 2 : 1)
        fa[size_t(i)] = a[i];
    for (int j = 0; j < b.size(); ++j)
        fb[size_t(j)] = b[j];
    fft(fa, false);
    fft(fb, false);
    for (size_t k = 0; k < n; ++k)
        fa[k] = std::conj(fa[k]) * fb[k];
    fft(fa, true);
    // c[lag] = sum a[i] b[i + lag], at index lag mod n.
    struct Candidate { double value; int lag; };
    std::vector<Candidate> top;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        const double v = fa[size_t((lag % qint64(n) + qint64(n)) % qint64(n))].real();
        top.push_back({v, lag});
    }
    // The few largest by FFT, then scored exactly: rounding can't swap a
    // near tie the direct search would have settled the other way.
    const size_t keep = std::min<size_t>(8, top.size());
    std::partial_sort(top.begin(), top.begin() + keep, top.end(),
                      [](const Candidate &x, const Candidate &y) { return x.value > y.value || (x.value == y.value && x.lag < y.lag); });
    int best = top[0].lag;
    double bestScore = -1;
    std::sort(top.begin(), top.begin() + keep, [](const Candidate &x, const Candidate &y) { return x.lag < y.lag; });
    for (size_t k = 0; k < keep; ++k)
        if (const double s = score(a, b, top[k].lag, evenOnly); s > bestScore) {
            bestScore = s;
            best = top[k].lag;
        }
    return best;
}

}

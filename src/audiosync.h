#pragma once

#include <QString>
#include <QVector>
#include <vector>

// Lining sounds up by their claps: the multicam sync, Synchronize and Merge
// Clips.
class AudioDecoder;

namespace audiosync {

// Serves a decoder's read(sample, frames, out) from a window of about two
// seconds read in one go, refilled ahead (or behind, when the reads walk
// backwards). Per-frame reads of a clip asked the decoder for 1/30 s at a
// time, each a seek when the frame's samples overlapped the last read.
class BlockReader {
public:
    BlockReader(AudioDecoder &decoder, int channels, int windowFrames = 96000)
        : m_decoder(decoder), m_channels(channels), m_window(windowFrames) {}
    void read(qint64 sample, int frames, float *out);

private:
    AudioDecoder &m_decoder;
    int m_channels;
    int m_window;
    qint64 m_start = -1;
    qint64 m_frames = 0;
    std::vector<float> m_buffer;
};


// A loudness envelope at 100 per second (`hops` of them) from `startUs`,
// rises only so a clap stands out against steady sound. Read in large
// blocks rather than a seek per 10 ms.
QVector<float> envelope(const QString &path, qint64 startUs, int hops = 12000);

// The lag in [minLag, maxLag] (hops) where sum over i of a[i] * b[i + lag]
// is largest (ties: the smallest lag). `evenOnly` counts only even i, as
// the original search did. By FFT, then the best few candidates scored
// exactly, so it matches a direct search without its 12,001 x 12,000 steps.
int bestLag(const QVector<float> &a, const QVector<float> &b, int minLag, int maxLag, bool evenOnly = true);

}

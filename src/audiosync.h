#pragma once
#include <QString>
#include <QVector>
#include <vector>
class AudioDecoder;
namespace audiosync {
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
QVector<float> envelope(const QString &path, qint64 startUs, int hops = 12000);
int bestLag(const QVector<float> &a, const QVector<float> &b, int minLag, int maxLag, bool evenOnly = true);
}

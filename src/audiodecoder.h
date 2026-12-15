#pragma once
#include "ffmpeg.h"
#include <QString>
#include <vector>
class AudioDecoder {
public:
    explicit AudioDecoder(const QString &path, int sampleRate = 48000, int channels = 2, bool raw = false); ~AudioDecoder();
    AudioDecoder(const AudioDecoder &) = delete; AudioDecoder &operator=(const AudioDecoder &) = delete;
    bool isOpen() const { return m_open; }
    int sampleRate() const { return m_rate; }
    bool atEnd() const { return m_eof && available() == 0; }
    int outputChannels() const { return m_out; }
    bool raw() const { return m_raw; }
    void read(qint64 sample, int frames, float *out);
    static void setMixdown(const QString &type);
    static QString mixdown();
    static std::vector<double> mixdownMatrix(const AVChannelLayout &layout, const QString &type);
    void setPick(int channel, int right = -1);
    int pick() const { return m_pick; }
    void setSurround(bool on);
    bool surround() const { return m_surround; }
    bool conformed() const { return m_conformed; }
    int channelCount() const { return m_codec ? m_codec->ch_layout.nb_channels : 0; }
private:
    void seek(qint64 sample);
    bool decodeMore();
    bool setUpResampler(const AVFrame *frame);
    void append(const AVFrame *frame);
    qint64 available() const { return qint64(m_fifo.size() / size_t(m_out)) - m_head; }
    int m_rate;
    int m_out = 2;
    bool m_raw = false;
    bool m_open = false;
    bool m_conformed = false;
    AVFormatContext *m_format = nullptr; AVCodecContext *m_codec = nullptr; AVPacket *m_packet = nullptr; AVFrame *m_frame = nullptr;
    SwrContext *m_swr = nullptr;
    int m_swrFormat = -1;
    int m_swrRate = 0;
    int m_swrMixdown = -1;
    int m_pick = -1;
    int m_pickRight = -1;
    int m_swrPickRight = -1;
    int m_swrPick = -1;
    bool m_surround = false;
    bool m_swrSurround = false;
    AVChannelLayout m_swrLayout{};
    int m_stream = -1;
    AVRational m_timeBase{1, 1};
    qint64 m_startPts = 0;
    std::vector<float> m_fifo;
    qint64 m_head = 0;
    qint64 m_fifoStart = 0;
    qint64 m_floor = 0;
    bool m_positioned = false;
    bool m_inputDone = false;
    int m_readErrors = 0;
    bool m_eof = false;
    int m_failures = 0;
};

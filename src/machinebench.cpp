#include "machinebench.h"

#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QThread>
#include <algorithm>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace machinebench {
namespace {

QMutex &storedMutex()
{
    static QMutex mutex;
    return mutex;
}
Result &storedResult()
{
    static Result result;
    return result;
}

// The clip read straight from the resource: no temporary file.
struct Reader {
    QByteArray data;
    qint64 at = 0;
};
int readPacket(void *opaque, uint8_t *buffer, int size)
{
    auto *reader = static_cast<Reader *>(opaque);
    const qint64 left = reader->data.size() - reader->at;
    if (left <= 0)
        return AVERROR_EOF;
    const int n = int(std::min<qint64>(size, left));
    memcpy(buffer, reader->data.constData() + reader->at, size_t(n));
    reader->at += n;
    return n;
}
int64_t seekPacket(void *opaque, int64_t offset, int whence)
{
    auto *reader = static_cast<Reader *>(opaque);
    if (whence == AVSEEK_SIZE)
        return reader->data.size();
    const qint64 base = (whence & ~AVSEEK_FORCE) == SEEK_CUR ? reader->at : (whence & ~AVSEEK_FORCE) == SEEK_END ? reader->data.size() : 0;
    const qint64 to = base + offset;
    if (to < 0 || to > reader->data.size())
        return -1;
    reader->at = to;
    return to;
}

// Frames decoded per second of wall time, opening excluded; 0 on failure.
double decodeFps(const QString &resource)
{
    QFile file(resource);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    Reader reader{file.readAll(), 0};
    constexpr int kBuffer = 64 * 1024;
    auto *buffer = static_cast<uint8_t *>(av_malloc(kBuffer));
    AVIOContext *io = avio_alloc_context(buffer, kBuffer, 0, &reader, readPacket, nullptr, seekPacket);
    AVFormatContext *format = avformat_alloc_context();
    AVCodecContext *codec = nullptr;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    double fps = 0;
    format->pb = io;
    if (avformat_open_input(&format, nullptr, nullptr, nullptr) == 0 && avformat_find_stream_info(format, nullptr) >= 0) {
        const int stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        const AVCodec *decoder = stream >= 0 ? avcodec_find_decoder(format->streams[stream]->codecpar->codec_id) : nullptr;
        if (decoder && (codec = avcodec_alloc_context3(decoder))
            && avcodec_parameters_to_context(codec, format->streams[stream]->codecpar) >= 0) {
            // Playback's threads (videodecoder.cpp): up to 8.
            codec->thread_count = std::clamp(QThread::idealThreadCount(), 1, 8);
            codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
            if (avcodec_open2(codec, decoder, nullptr) == 0) {
                int frames = 0;
                QElapsedTimer timer;
                timer.start();
                auto drain = [&] {
                    while (avcodec_receive_frame(codec, frame) == 0) {
                        ++frames;
                        av_frame_unref(frame);
                    }
                };
                while (av_read_frame(format, packet) >= 0) {
                    if (packet->stream_index == stream && avcodec_send_packet(codec, packet) >= 0)
                        drain();
                    av_packet_unref(packet);
                }
                avcodec_send_packet(codec, nullptr);
                drain();
                const qint64 ns = timer.nsecsElapsed();
                if (frames >= 30 && ns > 0)
                    fps = frames * 1e9 / double(ns);
            }
        }
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
    if (io) {
        av_freep(&io->buffer);
        avio_context_free(&io);
    }
    return fps;
}

} // namespace

Result run()
{
    Result result;
    result.h264Fps = decodeFps(QStringLiteral(":/bench/h264.mp4"));
    result.hevcFps = decodeFps(QStringLiteral(":/bench/hevc.mp4"));
    return result;
}

bool slow(const Result &result)
{
    return result.valid() && (result.h264Fps < 60 || result.hevcFps < 45);
}

void setStored(const Result &result)
{
    QMutexLocker lock(&storedMutex());
    storedResult() = result;
}

Result stored()
{
    QMutexLocker lock(&storedMutex());
    return storedResult();
}

} // namespace machinebench

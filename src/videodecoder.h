#pragma once
#include <map>
#include "ffmpeg.h"
#include <QImage>
#include <QSize>
#include <QString>
#include <future>
#include <memory>
namespace rawsdk { class Clip; }
namespace imageseq { struct Run; }
namespace hdr {
constexpr float kReferenceWhite = 203.0f;
constexpr float kPeak = 1000.0f;
struct ToneMap {
    enum Method { Clip, Neutral, Filmic, HuePreserve, ByChannel };
    int method = Neutral;
    float gain = 1;
    float contrast = 0;
    float knee = 0.8f;
    float highlightSat = 1;
    bool gamutCompress = false;
    bool operator==(const ToneMap &) const = default;
};
void toSdr(float rgb[3], int transfer, const ToneMap &map = {});
void toSdrFromLight(float light[3], const ToneMap &map = {});
int workingTransfer(const QString &workingColorSpace);
void encodeHdr(float rgb[3], int transfer);
void decodeHdr(float rgb[3], int transfer);
void sdrToHdr(float rgb[3], int transfer, float white);
void sdrImageToHdr(uchar *rgba64, qsizetype pixels, int transfer, float white);
int toneMapMethod(const QString &name);
}

struct VideoFrame {
    enum Format { RGBA, YUV420P, NV12, YUV420P16, P010 };
    enum Transfer { Sdr = 0, Pq = 1, Hlg = 2 };
    Format format = YUV420P;
    int width = 0;
    int height = 0;
    int colorspace = 709;
    bool fullRange = false;
    int bits = 8;
    int transfer = Sdr;
    bool deep() const { return format == YUV420P16 || format == P010; }
    float sampleScale() const;
    int rotation = 0;
    QSize display;
    std::shared_ptr<AVFrame> frame;
    const uint8_t *data(int plane) const { return frame->data[plane]; }
    int stride(int plane) const { return frame->linesize[plane]; }
    QImage toImage(QSize maxSize = {}, const hdr::ToneMap &map = {}) const;
    QImage toSignal(QSize maxSize = {}) const;
private:
    QImage convertImage(QSize maxSize, const hdr::ToneMap &map, bool signal) const;
public:
};
using VideoFramePtr = std::shared_ptr<const VideoFrame>;
class VideoDecoder {
public:
    explicit VideoDecoder(const QString &path, bool hardware = true, bool deferHardware = false);
    void setScrubCache(bool on) {
        m_scrubCache = on;
        if (!on) dropBehind();
    }
    ~VideoDecoder(); VideoDecoder(const VideoDecoder &) = delete; VideoDecoder &operator=(const VideoDecoder &) = delete;
    bool isOpen() const { return m_open; }
    bool isHardware() const { return m_hardware; }
    bool isHardwarePending() const { return m_hardwarePending; }
    bool isStill() const { return m_still; }
    QString error() const { return m_error; }
    QSize displaySize() const { return m_display; }
    QImage frameAt(qint64 us, QSize maxSize = {});
    VideoFramePtr frame(qint64 us);
    qint64 keyframeBefore(qint64 us) const;
    QImage keyframeAt(qint64 us, QSize maxSize = {});
    void setDraft(bool on) { m_draft = on; }
    void setPreferSoftware(bool on);
    static AVPixelFormat pickFormat(AVCodecContext *context, const AVPixelFormat *formats);
    static void setScrubBudget(qint64 allBytes);
    static qint64 scrubBudget();
    static int hardwareDecoderLimit(qint64 vramMb, bool integrated);
    static void setFastDecode(bool on);
    static bool fastDecode();
    static bool hardwarePays(int codecId, int width, int height, int cores = 0);
    static bool hardwareFailedFor(const QString &path);
    static void forgetHardwareFailures();
private:
    bool openCodec(bool hardware);
    void closeCodec(); void seek(qint64 us);
    bool decodeInto(AVFrame *frame, qint64 *us);
    bool download(AVFrame *frame);
    void fallBackToSoftware();
    QImage convert(const AVFrame *frame, qint64 us, QSize maxSize);
    bool position(qint64 us);
    VideoFramePtr normalize();
    QString m_path;
    QString m_alphaMode;
    std::unique_ptr<rawsdk::Clip> m_raw;
    double m_rawFps = 0;
    qint64 m_rawFrames = 0;
    qint64 rawIndex(qint64 us) const;
    std::shared_ptr<const imageseq::Run> m_sequence;
    double m_sequenceFps = 30;
    QString m_sequenceFile;
    std::unique_ptr<VideoDecoder> m_sequenceStill;
    VideoDecoder *sequenceStill(qint64 us);
    struct PrefetchedStill {
        QString file;
        std::unique_ptr<VideoDecoder> decoder;
    };
    std::future<PrefetchedStill> m_sequenceNext;
    QString m_sequenceNextFile;
    qint64 m_sequenceIndex = -1;
    int m_logTransfer = -1;
    int m_logOverride = -1;
    int m_logGeneration = -1;
    QString m_error;
    AVFormatContext *m_format = nullptr; AVCodecContext *m_codec = nullptr; AVPacket *m_packet = nullptr; AVFrame *m_cur = nullptr;
    AVFrame *m_next = nullptr; AVFrame *m_transfer = nullptr; SwsContext *m_sws = nullptr; AVPixelFormat m_hwFormat = AV_PIX_FMT_NONE;
    int m_stream = -1;
    AVRational m_timeBase{1, 1};
    qint64 m_startPts = 0;
    qint64 m_framePeriodUs = 0;
    bool m_skippable = false;
    int m_rotation = 0;
    QSize m_display;
    bool m_open = false;
    bool m_hardware = false;
    bool m_hardwarePending = false;
    bool openPending();
    bool m_still = false;
    bool m_stillTried = false;
    bool m_inputDone = false;
    bool m_eof = false;
    bool m_hasCur = false;
    bool m_hasNext = false;
    bool m_promoted = false;
    qint64 m_curUs = 0;
    qint64 m_nextUs = 0;
    qint64 m_seekUs = 0;
    qint64 m_lastUs = 0;
    int m_failures = 0;
    int m_hwType = 0;
    bool m_hwReported = false;
    bool m_hwErrored = false;
    qint64 m_wantUs = -1;
    bool m_countedHardware = false;
    bool m_countedThreads = false;
    QImage m_image;
    qint64 m_imageUs = -1;
    QSize m_imageSize;
    SwsContext *m_normalizeSws = nullptr; VideoFramePtr m_frame;
    qint64 m_frameUs = -1;
    struct Cached { VideoFramePtr frame; qint64 until; qint64 bytes; };
    std::map<qint64, Cached> m_back;
    qint64 m_backBytes = 0;
    void dropBehind();
    bool m_refill = false;
    bool m_scrubCache = true;
    bool m_draft = false;
    bool m_preferSoftware = false;
    std::unique_ptr<VideoDecoder> m_soft;
    bool m_softPlaying = false;
    double m_softCostUs = 0;
    void keepBehind(qint64 from, qint64 until); VideoFramePtr cachedBehind(qint64 us, qint64 *start) const;
};

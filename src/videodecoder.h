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

// HDR to the Rec. 709 sequence, the same math as toSdr() in shaders/fx.frag.
// `rgb` holds non-linear Rec. 2020 R'G'B' (PQ or HLG encoded); it comes back
// as display-referred Rec. 709 in 0..1. HDR reference white (203 nits, BT.2408)
// lands near SDR white and highlights up to the 1000 nit peak roll off into it.
namespace hdr {
constexpr float kReferenceWhite = 203.0f;
constexpr float kPeak = 1000.0f;
// How HDR fits into SDR: the sequence's Auto Tone Map Media and method, and
// at export Tone Mapping and SDR Conform.
struct ToneMap {
    // Clip cuts at white; Neutral (Premiere's Max RGB) rolls the brightest
    // channel off; Filmic curves each channel with a toe and shoulder; Hue
    // Preservation rolls luminance off and keeps each color's ratios; By
    // Channel rolls each channel off on its own (bright colors go to white).
    enum Method { Clip, Neutral, Filmic, HuePreserve, ByChannel };
    int method = Neutral;
    float gain = 1;       // SDR Conform brightness, on linear light
    float contrast = 0;   // SDR Conform contrast, -1..1 around mid grey
    float knee = 0.8f;    // SDR Conform soft knee: where Neutral starts rolling off
    // Color Management > Sequence Clip (Premiere 26): how much color the
    // rolled-off highlights keep (1 all, 0 none), and Input Gamut
    // Compression, which pulls Rec. 2020 colors past Rec. 709 back inside
    // toward their own brightness instead of cutting channels at zero.
    float highlightSat = 1;
    bool gamutCompress = false;
    bool inverseGraphics = false;
    bool operator==(const ToneMap &) const = default;
};
void toSdr(float rgb[3], int transfer, const ToneMap &map = {});
// The same from linear Rec. 2020 light relative to HDR Graphics White, to
// linear Rec. 709 0..1 (before the display gamma).
void toSdrFromLight(float light[3], const ToneMap &map = {});
// The same for `n` pixels, a channel per array.
void toSdrFromLight(float *r, float *g, float *b, int n, const ToneMap &map);
// HDR timelines. A sequence's working color space as a transfer: 0 for
// Rec. 709 (and anything else SDR), 1 PQ, 2 HLG.
int workingTransfer(const QString &workingColorSpace);
// Linear Rec. 2020 light in nits to PQ or HLG (HLG's inverse OOTF for a
// 1000 nit display), and back. The same math as fx.frag's.
void encodeHdr(float rgb[3], int transfer);
void decodeHdr(float rgb[3], int transfer);
// An SDR Rec. 709 color (0..1, BT.1886) as an HDR signal: white at
// `white` nits (HDR Graphics White), Rec. 2020 primaries.
void sdrToHdr(float rgb[3], int transfer, float white);
// A 16-bit RGBA picture (QImage::Format_RGBA64, straight alpha) from SDR
// to `transfer`, in place:
// the software path's frames for an HDR export of an HDR sequence.
void sdrImageToHdr(uchar *rgba64, qsizetype pixels, int transfer, float white);
// "clip", "neutral" (or "maxrgb"), "filmic", "hue", "channel" to a Method.
int toneMapMethod(const QString &name);
}

// A decoded picture ready for the GPU: 8-bit YUV 4:2:0 planes, NV12 (from
// hardware decoders) or RGBA for sources with alpha or RGB content. Sources
// deeper than 8 bits keep their precision as 16-bit samples: 4:2:0 planes
// with the value in the low bits (yuv420p10, yuv420p12) or P010, the
// hardware decoders' layout, with the value in the high bits. The planes are
// shared with libav, so passing a frame around never copies it.
struct VideoFrame {
    enum Format { RGBA, YUV420P, NV12, YUV420P16, P010, RGBA64 };
    enum Transfer { Sdr = 0, Pq = 1, Hlg = 2 }; // 3 and up: camera log (colorpipe::LogTransfer)
    Format format = YUV420P;
    int width = 0;
    int height = 0;
    int colorspace = 709; // 601, 709 or 2020
    bool fullRange = false;
    int bits = 8;          // significant bits per sample
    int transfer = Sdr;    // HDR frames are tone-mapped to Rec. 709 when drawn
    bool deep() const { return format == RGBA64 || format == YUV420P16 || format == P010; }
    // What a 16-bit texture's normalized sample is multiplied by to read as
    // a fraction of the source's own code range.
    float sampleScale() const;
    int rotation = 0;
    QSize display;        // after pixel aspect and rotation
    std::shared_ptr<AVFrame> frame;
    const uint8_t *data(int plane) const { return frame->data[plane]; }
    int stride(int plane) const { return frame->linesize[plane]; }
    QImage toImage(QSize maxSize = {}, const hdr::ToneMap &map = {}) const;
    // The picture as its own code values, 16 bits a channel (Format_RGBA64,
    // straight alpha), not tone-mapped: the software HDR path's input.
    QImage toSignal(QSize maxSize = {}) const;

private:
    QImage convertImage(QSize maxSize, const hdr::ToneMap &map, bool signal) const;

public:
};
using VideoFramePtr = std::shared_ptr<const VideoFrame>;


// Decodes one video file for one reader. Sequential requests decode forward;
// anything else seeks to the keyframe before it. Frames come back as QImage
// scaled down on the way out, so a 4K source costs a 4K decode but only a
// preview-sized conversion. Hardware decoding (NVDEC or VAAPI) is used when
// the codec allows and falls back to software on any failure.
class VideoDecoder {
public:
    // deferHardware: opened paused (a monitor at rest, a preroll ahead of
    // playback), a stream that would decode on the GPU opens no hardware
    // decoder yet. Its frames come from the software twin, which seeks far
    // quicker; the hardware decoder opens the first time a frame needs it,
    // when playback has outgrown the twin. Preroll opened both for every
    // clip in the next 1.5 s, holding GPU decoder sessions (#68).
    explicit VideoDecoder(const QString &path, bool hardware = true, bool deferHardware = false);
    // Stepping back keeps the frames decoded on the way (up to 384 MB) for
    // the monitors' frame-by-frame scrubbing. Thumbnail decoders turn it
    // off: they jump about a file and never read those frames back.
    void setScrubCache(bool on)
    {
        m_scrubCache = on;
        if (!on)
            dropBehind();
    }
    ~VideoDecoder();

    VideoDecoder(const VideoDecoder &) = delete;
    VideoDecoder &operator=(const VideoDecoder &) = delete;

    bool isOpen() const { return m_open; }
    bool isHardware() const { return m_hardware; }
    bool isHardwarePending() const { return m_hardwarePending; } // deferHardware, not opened yet
    bool hasSoftwareTwin() const { return bool(m_soft); }
    bool isStill() const { return m_still; }
    QString error() const { return m_error; }
    QSize displaySize() const { return m_display; }

    // The frame shown at `us` (microseconds from the start of the media):
    // the last one whose timestamp is not after it. Past the end it holds the
    // last frame. Never scales up beyond the native size.
    QImage frameAt(qint64 us, QSize maxSize = {});
    // The same frame, unscaled and in a GPU-friendly layout.
    VideoFramePtr frame(qint64 us);
    // The keyframe at or before `us`, from the container's index, in
    // microseconds (-1 when the file has no index, or is a still or RAW).
    qint64 keyframeBefore(qint64 us) const;
    // That keyframe's picture, decoding no other frame: a timeline thumbnail
    // costs one decode instead of up to a whole group of pictures.
    QImage keyframeAt(qint64 us, QSize maxSize = {});
    // Scrubbing: frame() lands on the keyframe before a target that would
    // need a long decode (a seek back, a jump past the next keyframe, or a
    // long way ahead), so a drag across long-GOP 4K stays live. The monitor
    // turns it off when the drag rests and shows the exact frame.
    void setDraft(bool on) { m_draft = on; }
    // Paused or scrubbing: a hardware decoder hands frame() to a software
    // twin (made on first use). Measured on 1080p60 H.264 with a 5 s GOP,
    // VideoToolbox took 145 ms a step back and 1075 ms a jump, software 12
    // and 81: every hardware seek restarts its pipeline, decodes every
    // frame (it can't skip the unreferenced ones) and copies each back from
    // the GPU. Playback goes on in software while it keeps up, then moves to
    // the hardware decoder, which plays 4K for little CPU.
    void setPreferSoftware(bool on);

    static AVPixelFormat pickFormat(AVCodecContext *context, const AVPixelFormat *formats);

    // How much the scrub caches may hold: all decoders together, and one of
    // them (three eighths of that, capped at 256 MB). Set from the RAM
    // allowed and halved under memory pressure (main.cpp); 512 MB until then.
    static void setScrubBudget(qint64 allBytes);
    static qint64 scrubBudget();
    static qint64 perDecoderScrubBudget();
    static qint64 scrubCachedBytes();
    // Whether hardware decoding is worth it for a stream: every frame is
    // copied back from the GPU and uploaded again, so for H.264 up to
    // 1080p on four cores or more, software is quicker. `cores` 0 asks the
    // machine.
    // How many hardware decoders may be open at once on a GPU with this
    // much memory: one per 300 MB, three at most on 2 GB or PC shared memory,
    // and 4..12 on Apple Silicon unified memory (dedicated Media Engine).
    static int hardwareDecoderLimit(qint64 vramMb, bool integrated, quint32 vendorId = 0);
    static int openSoftwareDecoders();
    // Playback that can't keep up (Player's Auto resolution gave up):
    // software decoders skip the in-loop deblocking filter while it's on.
    static void setFastDecode(bool on);
    static bool fastDecode();
    static bool hardwarePays(int codecId, int width, int height, int cores = 0);
    // Files whose hardware decode failed: later decoders (preroll, the
    // source monitor, export) open them in software at once.
    static bool hardwareFailedFor(const QString &path);
    static void forgetHardwareFailures();

private:
    bool openCodec(bool hardware);
    bool openStillNative();
    void closeCodec();
    void seek(qint64 us);
    bool decodeInto(AVFrame *frame, qint64 *us);
    // A hardware frame copied to memory, in place; false when that failed
    // and the decoder went over to software.
    bool download(AVFrame *frame);
    // Reopens on the CPU and goes back to `us` (the frame being asked
    // for, not the last seek, which may be minutes behind).
    void fallBackToSoftware();
    QImage convert(const AVFrame *frame, qint64 us, QSize maxSize);
    bool position(qint64 us);
    VideoFramePtr normalize();

    QString m_path;
    QString m_alphaMode; // Interpret Footage > Alpha Channel, read when opened
    // Camera RAW (.braw, .r3d) through the vendor's SDK instead of FFmpeg.
    std::unique_ptr<rawsdk::Clip> m_raw;
    double m_rawFps = 0;
    qint64 m_rawFrames = 0;
    qint64 rawIndex(qint64 us) const;
    // Image sequences (imageseq.h): each number is a still of its own,
    // decoded by a still decoder kept for the file last shown.
    std::shared_ptr<const imageseq::Run> m_sequence;
    double m_sequenceFps = 30;
    QString m_sequenceFile;
    std::unique_ptr<VideoDecoder> m_sequenceStill;
    VideoDecoder *sequenceStill(qint64 us);
    // The neighbouring still (in the direction it's played), opened and
    // decoded on a worker while this one shows: opening a container and a
    // codec per still on the render thread kept sequences from playing.
    struct PrefetchedStill {
        QString file;
        std::unique_ptr<VideoDecoder> decoder;
    };
    std::future<PrefetchedStill> m_sequenceNext;
    QString m_sequenceNextFile;
    qint64 m_sequenceIndex = -1;
    int m_logTransfer = -1; // the file's camera log encoding, once looked up
    int m_logOverride = -1; // Source Settings' choice, -1 for none
    int m_logGeneration = -1;
    QString m_error;
    AVFormatContext *m_format = nullptr;
    AVCodecContext *m_codec = nullptr;
    AVPacket *m_packet = nullptr;
    AVFrame *m_cur = nullptr;
    AVFrame *m_next = nullptr;
    AVFrame *m_transfer = nullptr;
    SwsContext *m_sws = nullptr;
    AVPixelFormat m_hwFormat = AV_PIX_FMT_NONE;

    int m_stream = -1;
    AVRational m_timeBase{1, 1};
    qint64 m_startPts = 0;
    // A frame's length, for decoding ahead to a far target: the frames
    // nothing refers to are skipped until the last stretch (position()).
    qint64 m_framePeriodUs = 0;
    bool m_skippable = false; // the codec has such frames (B-frames)
    int m_rotation = 0;
    QSize m_display;

    bool m_open = false;
    bool m_hardware = false;
    bool m_hardwarePending = false; // deferHardware: the GPU decoder opens on first need
    bool openPending();             // opens it (software if the GPU refuses); false when nothing opens
    bool m_still = false;
    bool m_stillTried = false; // the probe's queued packet was tried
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
    int m_hwType = 0;         // the AVHWDeviceType in use while m_hardware
    bool m_hwReported = false; // its first good frame was reported (ffmpeg.h)
    bool m_hwErrored = false;  // the fallback under way is for decode errors
    qint64 m_wantUs = -1;     // what position() is working towards
    bool m_countedHardware = false; // counted among the open hardware decoders
    bool m_countedThreads = false; // this decoder's share of the thread budget is taken

    QImage m_stillImage; // upright straight RGBA8888 decoded natively (SVG / macOS ImageIO / fallback)
    QImage m_image;
    qint64 m_imageUs = -1;
    QSize m_imageSize;
    SwsContext *m_normalizeSws = nullptr;
    VideoFramePtr m_frame;
    qint64 m_frameUs = -1;
    // Scrubbing backward: a seek goes back to the keyframe and decodes up
    // to the target, so the frames passed on the way are kept here (start
    // us -> frame and the us it lasts until) and the next steps back are
    // free. Bounded by bytes, the frames nearest the last target kept.
    struct Cached { VideoFramePtr frame; qint64 until; qint64 bytes; };
    std::map<qint64, Cached> m_back;
    qint64 m_backBytes = 0;
    void dropBehind(); // empties m_back, giving its bytes back to the shared budget
    bool m_refill = false;
    bool m_scrubCache = true;
    bool m_draft = false;
    bool m_preferSoftware = false;
    std::unique_ptr<VideoDecoder> m_soft;
    // Playback started from a pause plays on in the twin, already at the
    // frame (a hardware seek there cost a second and 30 dropped frames on
    // long-GOP files), for as long as it keeps up; then hardware takes over.
    bool m_softPlaying = false;
    double m_softCostUs = 0; // the twin's decode time, smoothed
    void keepBehind(qint64 from, qint64 until);
    VideoFramePtr cachedBehind(qint64 us, qint64 *start) const;
};

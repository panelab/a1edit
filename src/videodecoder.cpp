#include "videodecoder.h"
#include "gpuinfo.h"
#include <array>
#include <atomic>

#include <QFileInfo>
#include <QElapsedTimer>
#include "mediainfo.h"

#include "colorlut.h"
#include "hdrsoft.h"
#include "imageload.h"
#include "imageseq.h"
#include "parallel.h"
#include "wideloop.h"
#include "rawsdk.h"

#include <QMutex>
#include <QSet>
#include <QThread>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <vector>
#include <cstring>

namespace {
// Jumping further ahead than this seeks rather than decoding every frame.
constexpr qint64 kForwardDecodeLimitUs = 3'000'000;
constexpr int kMaxFramesPerRequest = 20'000;
}

VideoDecoder::VideoDecoder(const QString &path, bool hardware, bool deferHardware)
    : m_path(path)
{
    if (imageseq::isPattern(path)) {
        m_sequence = imageseq::scan(path);
        // The rate the pool probed it at; a decoder opened before any probe
        // counts at 30.
        m_sequenceFps = imageseq::rate(path, 30);
        VideoDecoder *first = sequenceStill(0);
        if (!first || !first->isOpen()) {
            m_error = first ? first->error() : QStringLiteral("no files");
            return;
        }
        m_display = first->displaySize();
        m_open = true;
        return;
    }
    if (rawsdk::vendorFor(path) != rawsdk::None) {
        m_raw = rawsdk::open(path, &m_error);
        if (!m_raw)
            return;
        const rawsdk::ClipInfo info = m_raw->info();
        m_rawFps = info.fps > 0 ? info.fps : 24;
        m_rawFrames = info.frames;
        m_display = QSize(info.width, info.height);
        m_still = info.frames == 1;
        m_open = true;
        return;
    }
    if (imageload::preferNative(path) && openStillNative())
        return;
    int result = avformat_open_input(&m_format, path.toUtf8().constData(), nullptr, nullptr);
    if (result < 0) {
        m_format = nullptr;
        if (openStillNative())
            return;
        m_error = ff::errorString(result);
        return;
    }
    ff::tuneFastProbe(m_format);
    if ((result = avformat_find_stream_info(m_format, nullptr)) < 0) {
        if (openStillNative())
            return;
        m_error = ff::errorString(result);
        return;
    }
    m_stream = av_find_best_stream(m_format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (m_stream < 0) {
        if (openStillNative())
            return;
        m_error = "no video stream";
        return;
    }
    // Only the chosen stream is read; the demuxer skips the rest cheaply.
    for (unsigned i = 0; i < m_format->nb_streams; ++i)
        if (int(i) != m_stream)
            m_format->streams[i]->discard = AVDISCARD_ALL;

    const AVStream *stream = m_format->streams[m_stream];
    m_timeBase = stream->time_base;
    // Time zero is the file's start, as AudioDecoder counts it: a picture
    // that starts after the sound (or before it) keeps that offset, so the
    // two line up instead of both being pulled to their own first packet.
    if (m_format->start_time != AV_NOPTS_VALUE)
        m_startPts = av_rescale_q(m_format->start_time, AV_TIME_BASE_Q, m_timeBase);
    else
        m_startPts = stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0;
    m_rotation = ff::displayRotation(stream);
    m_alphaMode = MediaInfo::interpretedAlpha(m_path);
    if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
        m_framePeriodUs = av_rescale(1'000'000, stream->avg_frame_rate.den, stream->avg_frame_rate.num);
    {
        const AVCodecID id = stream->codecpar->codec_id;
        m_skippable = id == AV_CODEC_ID_H264 || id == AV_CODEC_ID_HEVC || id == AV_CODEC_ID_MPEG2VIDEO || id == AV_CODEC_ID_MPEG4;
    }

    const AVCodecParameters *par = stream->codecpar;
    double width = par->width;
    const AVRational sar = av_guess_sample_aspect_ratio(m_format, const_cast<AVStream *>(stream), nullptr);
    if (sar.num > 0 && sar.den > 0)
        width = width * sar.num / sar.den;
    m_display = QSize(qMax(2, int(width + 0.5)), qMax(2, par->height));
    const QString demuxer = QString::fromUtf8(m_format->iformat->name);
    m_still = demuxer.startsWith("image2") || demuxer.endsWith("_pipe") || demuxer == "ico" || stream->nb_frames == 1;
    if (m_rotation == 0 && m_still)
        m_rotation = ff::exifRotation(m_path);
    if (m_rotation == 90 || m_rotation == 270)
        m_display.transpose();

    m_packet = av_packet_alloc();
    m_cur = av_frame_alloc();
    m_next = av_frame_alloc();
    m_transfer = av_frame_alloc();
    if (!m_packet || !m_cur || !m_next || !m_transfer) {
        m_error = "out of memory";
        return;
    }
    if (hardware && deferHardware && !m_still && !hardwareFailedFor(m_path)
        && hardwarePays(par->codec_id, par->width, par->height)) {
        // Only when the GPU would really take it: otherwise the software
        // decoder opens now, as it would have, and no twin is made.
        m_hardwarePending = true;
        m_open = true;
        return;
    }
    if (!openCodec(hardware && !m_still) && !(hardware && openCodec(false))) {
        if (openStillNative())
            return;
        return;
    }
    m_open = true;
}

bool VideoDecoder::openStillNative()
{
    QImage img = imageload::loadNative(m_path);
    if (img.isNull())
        return false;
    closeCodec();
    if (m_format)
        avformat_close_input(&m_format);
    m_stream = -1;
    if (img.format() != QImage::Format_RGBA8888)
        img = std::move(img).convertToFormat(QImage::Format_RGBA8888);
    m_alphaMode = MediaInfo::interpretedAlpha(m_path);
    if (!m_alphaMode.isEmpty()) {
        const int mode = m_alphaMode == QLatin1String("ignore") ? 0
                       : m_alphaMode == QLatin1String("invert") ? 1 : 2;
        uchar *const base = img.bits();
        const qsizetype stride = img.bytesPerLine();
        const int w = img.width();
        const int h = img.height();
        for (int y = 0; y < h; ++y) {
            uchar *px = base + y * stride;
            if (mode == 0) {
                for (int x = 0; x < w; ++x, px += 4)
                    px[3] = 255;
            } else if (mode == 1) {
                for (int x = 0; x < w; ++x, px += 4)
                    px[3] = uchar(255 - px[3]);
            } else {
                for (int x = 0; x < w; ++x, px += 4) {
                    const unsigned a = px[3];
                    if (a > 0 && a < 255) {
                        px[0] = uchar(std::min(255u, (px[0] * 255u + a / 2) / a));
                        px[1] = uchar(std::min(255u, (px[1] * 255u + a / 2) / a));
                        px[2] = uchar(std::min(255u, (px[2] * 255u + a / 2) / a));
                    }
                }
            }
        }
    }
    m_stillImage = std::move(img);
    m_still = true;
    m_rotation = 0; // already upright; never double-rotate EXIF
    m_display = m_stillImage.size();
    m_error.clear();
    m_open = true;
    return true;
}

bool VideoDecoder::openPending()
{
    if (!m_hardwarePending)
        return m_open;
    m_hardwarePending = false;
    if (openCodec(true))
        return m_open;
    // Hardware didn't open: this decoder will itself decode in software, so
    // drop the twin before openCodec(false) splits the software thread budget.
    m_soft.reset();
    m_softPlaying = false;
    m_softCostUs = 0;
    if (!openCodec(false))
        m_open = false;
    return m_open;
}

VideoDecoder::~VideoDecoder()
{
    dropBehind();
    closeCodec();
    sws_freeContext(m_sws);
    sws_freeContext(m_normalizeSws);
    av_frame_free(&m_cur);
    av_frame_free(&m_next);
    av_frame_free(&m_transfer);
    av_packet_free(&m_packet);
    if (m_format)
        avformat_close_input(&m_format);
}

namespace {
QMutex g_failedMutex;
QSet<QString> g_hardwareFailed;
// Software decoders open on foreground threads, to share the cores between
// them: each took min(cores, 8) frame threads, so ten of them on a 4-thread
// i3 ran dozens of decode threads.
std::atomic<int> g_softwareDecoders{0};
std::atomic<bool> g_fastDecode{false};
// Hardware decoders open in the whole process. Each compositor (program,
// source, export, preroll) keeps its own, counted by RAM alone, and every
// 4K H.265 one holds about 300 MB of the card for its surfaces: eight of
// them ran a 2 GB card out. Past the limit a stream opens in software.
std::atomic<int> g_hardwareDecoders{0};
}

bool VideoDecoder::hardwareFailedFor(const QString &path)
{
    QMutexLocker lock(&g_failedMutex);
    return g_hardwareFailed.contains(path);
}

void VideoDecoder::forgetHardwareFailures()
{
    QMutexLocker lock(&g_failedMutex);
    g_hardwareFailed.clear();
}

void VideoDecoder::setFastDecode(bool on) { g_fastDecode.store(on, std::memory_order_relaxed); }
bool VideoDecoder::fastDecode() { return g_fastDecode.load(std::memory_order_relaxed); }
int VideoDecoder::openSoftwareDecoders() { return g_softwareDecoders.load(std::memory_order_relaxed); }

int VideoDecoder::hardwareDecoderLimit(qint64 vramMb, bool integrated, quint32 vendorId)
{
    if (vramMb <= 0)
        return 8; // unknown: what a 4 GB card takes
    const int byMemory = int(qMin<qint64>(vramMb / 300, 16));
    // Apple Silicon uses unified memory with dedicated Media Engine decoders:
    // scale with available memory instead of clamping to the 3-decoder PC iGPU cap.
    if (integrated && vendorId == gpuinfo::kApple)
        return qBound(4, byMemory, 12);
    // Shared memory is the machine's RAM, wanted for frames too.
    return qBound(2, integrated || vramMb <= 2048 ? qMin(byMemory, 3) : byMemory, 16);
}

static int hardwareLimitNow()
{
    static std::atomic<int> known{0};
    if (const int limit = known.load(std::memory_order_relaxed))
        return limit;
    if (!gpuinfo::drawingKnown())
        return 8; // before the first frame
    const gpuinfo::Adapter adapter = gpuinfo::drawing();
    const int limit = VideoDecoder::hardwareDecoderLimit(adapter.usableMb(), adapter.integrated, adapter.vendorId);
    known.store(limit, std::memory_order_relaxed);
    return limit;
}

bool VideoDecoder::hardwarePays(int codecId, int width, int height, int cores)
{
    // Asked for by hand: always.
    if (!qEnvironmentVariableIsEmpty("A1EDIT_HWACCEL"))
        return true;
    if (cores <= 0)
        cores = QThread::idealThreadCount();
    if (cores <= 4)
        return true;
    if (codecId != AV_CODEC_ID_H264 && codecId != AV_CODEC_ID_MPEG2VIDEO && codecId != AV_CODEC_ID_MPEG4)
        return true; // HEVC, AV1, VP9, ProRes: heavy on the CPU
    return qint64(width) * height > 1920ll * 1088;
}

AVPixelFormat VideoDecoder::pickFormat(AVCodecContext *context, const AVPixelFormat *formats)
{
    const auto *self = static_cast<const VideoDecoder *>(context->opaque);
    for (const AVPixelFormat *format = formats; *format != AV_PIX_FMT_NONE; ++format)
        if (*format == self->m_hwFormat)
            return *format;
    // The hardware can't take this profile (10-bit 4:2:2 H.264, say), so take
    // the first software format and decode on the CPU instead.
    for (const AVPixelFormat *format = formats; *format != AV_PIX_FMT_NONE; ++format) {
        const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(*format);
        if (descriptor && !(descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL))
            return *format;
    }
    return AV_PIX_FMT_NONE;
}

bool VideoDecoder::openCodec(bool hardware)
{
    closeCodec();
    const AVStream *stream = m_format->streams[m_stream];
    const AVCodecID codecId = stream->codecpar->codec_id;
    const AVPixelFormat sourceFormat = AVPixelFormat(stream->codecpar->format);
    if (hardware && (hardwareFailedFor(m_path) || !hardwarePays(codecId, stream->codecpar->width, stream->codecpar->height)))
        hardware = false;
    if (hardware && g_hardwareDecoders.load(std::memory_order_relaxed) >= hardwareLimitNow())
        hardware = false;
    // The device type this stream decodes on, when hardware is wanted and
    // a device of that type opens and takes the codec and pixel format.
    const auto hardwareFor = [&](const AVCodec *codec, AVPixelFormat *format, AVBufferRef **device) {
        if (!hardware || !codec)
            return AV_HWDEVICE_TYPE_NONE;
        for (const AVHWDeviceType type : ff::preferredHardware()) {
            if (!ff::hardwareCanDecode(type, codecId, sourceFormat))
                continue;
            AVPixelFormat found = AV_PIX_FMT_NONE;
            for (int i = 0;; ++i) {
                const AVCodecHWConfig *config = avcodec_get_hw_config(codec, i);
                if (!config)
                    break;
                if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && config->device_type == type) {
                    found = config->pix_fmt;
                    break;
                }
            }
            if (found == AV_PIX_FMT_NONE)
                continue;
            AVBufferRef *opened = ff::sharedHardwareDevice(type);
            if (!opened)
                continue; // the next type, before giving up on hardware
            *format = found;
            *device = opened;
            return type;
        }
        return AV_HWDEVICE_TYPE_NONE;
    };
    const AVCodec *decoder = avcodec_find_decoder(codecId);
    AVPixelFormat hardwareFormat = AV_PIX_FMT_NONE;
    AVBufferRef *hardwareDevice = nullptr;
    AVHWDeviceType hardwareType = AV_HWDEVICE_TYPE_NONE;
    if (codecId == AV_CODEC_ID_AV1) {
        // FFmpeg's own "av1" decoder is the one with hardware support and
        // has no software path at all; libdav1d (the default when built
        // in) and libaom decode on the CPU and have no hardware. So: the
        // native one when the GPU takes it, a software one otherwise, and
        // never the native one without a device (it failed every frame).
        const AVCodec *native = avcodec_find_decoder_by_name("av1");
        const AVCodec *software = avcodec_find_decoder_by_name("libdav1d");
        if (!software)
            software = avcodec_find_decoder_by_name("libaom-av1");
        hardwareType = hardwareFor(native, &hardwareFormat, &hardwareDevice);
        decoder = hardwareType != AV_HWDEVICE_TYPE_NONE ? native : software;
        if (!decoder) {
            m_error = "this FFmpeg has no software AV1 decoder (libdav1d), and the GPU doesn't decode AV1";
            return false;
        }
    } else {
        hardwareType = hardwareFor(decoder, &hardwareFormat, &hardwareDevice);
    }
    if (!decoder) {
        av_buffer_unref(&hardwareDevice);
        m_error = "no decoder for " + QString::fromUtf8(avcodec_get_name(codecId));
        return false;
    }
    m_codec = avcodec_alloc_context3(decoder);
    if (!m_codec || avcodec_parameters_to_context(m_codec, stream->codecpar) < 0) {
        av_buffer_unref(&hardwareDevice);
        m_error = "can't set up the decoder";
        closeCodec();
        return false;
    }
    m_codec->pkt_timebase = stream->time_base;

    m_hardware = false;
    if (hardwareType != AV_HWDEVICE_TYPE_NONE) {
        m_codec->hw_device_ctx = hardwareDevice;
        m_codec->get_format = &VideoDecoder::pickFormat;
        m_codec->opaque = this;
        // The current and the next frame are held on the GPU (download()):
        // room for both beyond what the decoder itself keeps.
        m_codec->extra_hw_frames = 3;
        m_hwFormat = hardwareFormat;
        m_hwType = int(hardwareType);
        m_hardware = true;
        ++g_hardwareDecoders;
        m_countedHardware = true;
    }
    if (!m_hardware) {
        // As many threads as cores, but one on a background thread
        // (parallel.h): thumbnails and waveforms already run side by side
        // there, and threads of their own would crowd out playback.
        // The cores are shared between the software decoders open: the
        // first gets them all, the next ones what an even split leaves, and
        // on four threads or fewer none gets more than half.
        const int cores = QThread::idealThreadCount();
        int threads = 1;
        if (!isBackgroundThread()) {
            const int open = g_softwareDecoders.fetch_add(1) + 1;
            m_countedThreads = true;
            threads = qBound(1, cores / open, 8);
            if (cores <= 4)
                threads = qMin(threads, qMax(1, cores / 2));
            else
                threads = qMax(threads, 2);
            // Each frame thread holds a picture of its own: 8K in 16 bits
            // with alpha is 265 MB, and eight of them took over 2 GB. The
            // threads together stay within about 1.3 GB.
            const AVPixFmtDescriptor *format = av_pix_fmt_desc_get(m_codec->pix_fmt);
            const qint64 frameBytes = format ? qint64(m_codec->width) * m_codec->height * av_get_bits_per_pixel(format) / 8 : 0;
            if (frameBytes > 0)
                threads = qMin(threads, qMax(2, int((qint64(1360) << 20) / frameBytes)));
        }
        m_codec->thread_count = threads;
        m_codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }

    const int result = avcodec_open2(m_codec, decoder, nullptr);
    if (result < 0) {
        m_error = ff::errorString(result);
        closeCodec();
        return false;
    }
    m_inputDone = false;
    m_eof = false;
    // A1EDIT_PERF: which decoder each file got, to tell a slow GPU decode
    // from a stream that went to the CPU (the hardware limit, a failed
    // device, a deferred opening that never happened).
    static const bool perf = qEnvironmentVariableIntValue("A1EDIT_PERF") > 0;
    if (perf)
        qInfo("decoder %s: %s %s, %d thread(s), %d hardware / %d software open%s", qPrintable(QFileInfo(m_path).fileName()),
              decoder->name, m_hardware ? av_hwdevice_get_type_name(AVHWDeviceType(m_hwType)) : "software",
              m_codec->thread_count, g_hardwareDecoders.load(), g_softwareDecoders.load(),
              isBackgroundThread() ? " (background)" : "");
    return true;
}

void VideoDecoder::closeCodec()
{
    if (m_codec)
        avcodec_free_context(&m_codec);
    if (m_countedThreads) {
        --g_softwareDecoders;
        m_countedThreads = false;
    }
    if (m_countedHardware) {
        --g_hardwareDecoders;
        m_countedHardware = false;
    }
    m_hardware = false;
    m_hwFormat = AV_PIX_FMT_NONE;
}

void VideoDecoder::fallBackToSoftware()
{
    if (!m_hardware)
        return;
    {
        // The next decoder for this file needn't find out again.
        QMutexLocker lock(&g_failedMutex);
        g_hardwareFailed.insert(m_path);
    }
    if (m_hwErrored)
        ff::hardwareDecodeResult(AVHWDeviceType(m_hwType), false);
    m_hwErrored = false;
    m_soft.reset();
    m_softPlaying = false;
    m_softCostUs = 0;
    if (!openCodec(false)) {
        m_open = false;
        return;
    }
    // Back to the frame being asked for: the last seek may be ten minutes
    // behind it, and decoding from there froze playback at the failure.
    seek(m_wantUs >= 0 ? m_wantUs : m_seekUs);
}

void VideoDecoder::seek(qint64 us)
{
    const qint64 target = av_rescale_q(qMax<qint64>(0, us), AV_TIME_BASE_Q, m_timeBase) + m_startPts;
    if (av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD) < 0)
        av_seek_frame(m_format, m_stream, target, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_ANY);
    if (m_codec)
        avcodec_flush_buffers(m_codec);
    av_frame_unref(m_cur);
    av_frame_unref(m_next);
    m_hasCur = m_hasNext = m_promoted = false;
    m_inputDone = m_eof = false;
    m_seekUs = us;
}

bool VideoDecoder::decodeInto(AVFrame *frame, qint64 *us)
{
    for (int guard = 0; guard < 100'000; ++guard) {
        int result = avcodec_receive_frame(m_codec, frame);
        if (result == 0) {
            // A1EDIT_GPU_FAIL=hw-decode: every hardware frame counts as the
            // driver handing back a software one, the fallback's case.
            static const bool failDecode = qgetenv("A1EDIT_GPU_FAIL").split(',').contains("hw-decode");
            if (m_hardware && (frame->format != m_hwFormat || failDecode)) {
                // pickFormat found the hardware can't take this stream (10-bit
                // 4:2:2 H.264, say) and the codec went on in software, on the
                // one thread a hardware decoder is opened with, and still
                // marked as hardware (no frame skipping, a software twin
                // built beside it). Opened again as a software decoder.
                av_frame_unref(frame);
                fallBackToSoftware();
                return false;
            }
            // A hardware frame stays on the GPU until it is looked at
            // (download()): frames decoded on the way to a later one, while
            // playback catches up or a seek runs on from a keyframe, were
            // each copied to memory and thrown away, 25 MB a 4K 10-bit
            // frame, which on an APU reading back from the GPU took longer
            // than decoding it.
            qint64 pts = frame->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE)
                pts = frame->pts;
            *us = pts == AV_NOPTS_VALUE ? m_lastUs + 1 : av_rescale_q(pts - m_startPts, m_timeBase, AV_TIME_BASE_Q);
            m_lastUs = *us;
            m_failures = 0;
            return true;
        }
        if (result == AVERROR_EOF) {
            m_eof = true;
            return false;
        }
        if (result != AVERROR(EAGAIN)) {
            // A hardware decoder that errors is retried in software; a
            // software one that keeps erroring is a broken file, so stop.
            // (One bad packet isn't a broken driver: a few errors pass first.)
            if (m_hardware && ++m_failures > 3) {
                m_hwErrored = true;
                fallBackToSoftware();
                return false;
            }
            if (m_hardware)
                continue;
            if (++m_failures > 64) {
                m_eof = true;
                return false;
            }
            continue;
        }
        if (m_inputDone) {
            m_eof = true;
            return false;
        }
        result = av_read_frame(m_format, m_packet);
        if (result < 0) {
            avcodec_send_packet(m_codec, nullptr);
            m_inputDone = true;
            continue;
        }
        if (!m_hardware) {
            // Read by the decoder (and its frame threads) with each packet.
            const AVDiscard filter = g_fastDecode.load(std::memory_order_relaxed) ? AVDISCARD_ALL : AVDISCARD_DEFAULT;
            if (m_codec->skip_loop_filter != filter)
                m_codec->skip_loop_filter = filter;
        }
        if (m_packet->stream_index == m_stream && avcodec_send_packet(m_codec, m_packet) < 0 && m_hardware
            && ++m_failures > 8) {
            av_packet_unref(m_packet);
            fallBackToSoftware();
            return false;
        }
        av_packet_unref(m_packet);
    }
    m_eof = true;
    return false;
}

bool VideoDecoder::position(qint64 us)
{
    if (!m_open || !m_codec)
        return false;

    if (m_still) {
        if (!m_hasCur) {
            // The image2 demuxer can't seek back over a single file (Targa,
            // SGI...), but the probe's packet is still queued: read that
            // first, and seek only if it didn't decode.
            qint64 at = 0;
            if (!m_stillTried) {
                m_stillTried = true;
                m_hasCur = decodeInto(m_cur, &at);
            }
            if (!m_hasCur) {
                seek(0);
                m_hasCur = decodeInto(m_cur, &at);
            }
            m_curUs = 0;
        }
        return m_hasCur;
    }

    us = qMax<qint64>(0, us);
    m_wantUs = us;
    const bool before = m_hasCur && us < m_curUs && !(m_promoted && us >= m_seekUs);
    const bool farAhead = m_hasCur && us > m_curUs + kForwardDecodeLimitUs && !(m_eof && !m_hasNext);
    if ((!m_hasCur && !m_hasNext) || before || farAhead) {
        seek(us);
        m_refill = before && m_scrubCache;
    }

    // Decoding far ahead (a seek lands on the keyframe before the target,
    // a fast scrub runs ahead of the decoder) passes frames nobody will
    // see. Those no other frame refers to (most B-frames) needn't be
    // decoded at all, which saves a third or more of the way on long-GOP
    // camera files. The last stretch decodes everything, with room for the
    // frames still inside a threaded decoder and B-frame reordering, so
    // the target itself is never one skipped.
    qint64 margin = m_framePeriodUs * (2 * qMax(1, m_codec->thread_count) + 16);
    // Stepping back fills the scrub cache on the way: decode everything
    // that may be kept there (about what fits in its budget), so a cached
    // frame never stands in for one that was skipped.
    if (m_refill && m_codec->width > 0 && m_codec->height > 0)
        margin = qMax(margin, m_framePeriodUs * qMin<qint64>(240, perDecoderScrubBudget() / (qint64(m_codec->width) * m_codec->height * 3 / 2)));
    const bool skipAhead = m_skippable && !m_hardware && m_framePeriodUs > 0;
    for (int i = 0; i < kMaxFramesPerRequest && m_open; ++i) {
        if (!m_hasNext) {
            if (m_eof)
                break;
            if (skipAhead)
                m_codec->skip_frame = m_hasCur && us - m_curUs > margin ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            qint64 at = 0;
            if (!decodeInto(m_next, &at)) {
                if (!m_open)
                    return false;
                if (!m_eof) // fell back to software, which reseeked
                    continue;
                break;
            }
            m_hasNext = true;
            m_nextUs = at;
        }
        // Containers that store times in milliseconds (MKV, WebM, FLV) put
        // 29.97 fps frames up to half a millisecond after the requested
        // frame time: a small tolerance keeps them from showing a frame late.
        if (m_nextUs <= us + qMin<qint64>(1000, qMax<qint64>(0, m_framePeriodUs / 4))) {
            if (m_refill && m_hasCur && m_codec->skip_frame == AVDISCARD_DEFAULT)
                keepBehind(m_curUs, m_nextUs);
            av_frame_unref(m_cur);
            av_frame_move_ref(m_cur, m_next);
            m_hasCur = true;
            m_hasNext = false;
            m_promoted = false;
            m_curUs = m_nextUs;
            continue;
        }
        break;
    }
    if (skipAhead && m_codec)
        m_codec->skip_frame = AVDISCARD_DEFAULT;
    if (!m_hasCur && m_hasNext) {
        // Asked for a time before the first frame (or the seek landed late):
        // show the first frame we have.
        av_frame_unref(m_cur);
        av_frame_move_ref(m_cur, m_next);
        m_hasCur = true;
        m_hasNext = false;
        m_promoted = true;
        m_curUs = m_nextUs;
    }
    return m_hasCur;
}

bool VideoDecoder::download(AVFrame *frame)
{
    if (!m_hardware || frame->format != m_hwFormat || m_hwFormat == AV_PIX_FMT_NONE)
        return true;
    av_frame_unref(m_transfer);
    if (av_hwframe_transfer_data(m_transfer, frame, 0) < 0) {
        av_frame_unref(m_transfer);
        m_hwErrored = true;
        fallBackToSoftware(); // seeks again: the caller's frame is gone
        return false;
    }
    if (!m_hwReported) {
        m_hwReported = true;
        ff::hardwareDecodeResult(AVHWDeviceType(m_hwType), true);
    }
    av_frame_copy_props(m_transfer, frame);
    av_frame_unref(frame);
    av_frame_move_ref(frame, m_transfer);
    return true;
}

VideoDecoder *VideoDecoder::sequenceStill(qint64 us)
{
    const qint64 index = qint64(std::floor(qMax<qint64>(0, us) * m_sequenceFps / 1e6 + 1e-3));
    const QString file = m_sequence->fileFor(index);
    if (file.isEmpty())
        return nullptr;
    if (file != m_sequenceFile || !m_sequenceStill) {
        std::unique_ptr<VideoDecoder> still;
        if (m_sequenceNext.valid() && m_sequenceNextFile == file) {
            still = m_sequenceNext.get().decoder; // usually ready by now
            m_sequenceNextFile.clear();
        }
        if (!still)
            still = std::make_unique<VideoDecoder>(file, false);
        // A still that won't decode keeps the frame before it on screen.
        if (!still->isOpen() && m_sequenceStill)
            return m_sequenceStill.get();
        m_sequenceStill = std::move(still);
        m_sequenceFile = file;
    }
    // Start on the next still once the last prefetch is done (a future in
    // flight is never replaced: dropping it would wait for it here).
    const qint64 step = index >= m_sequenceIndex ? 1 : -1;
    m_sequenceIndex = index;
    const QString next = index + step >= 0 ? m_sequence->fileFor(index + step) : QString();
    const bool idle = !m_sequenceNext.valid() || m_sequenceNext.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    if (!next.isEmpty() && next != m_sequenceFile && next != m_sequenceNextFile && idle) {
        m_sequenceNextFile = next;
        m_sequenceNext = std::async(std::launch::async, [next] {
            PrefetchedStill fetched{next, std::make_unique<VideoDecoder>(next, false)};
            if (fetched.decoder->isOpen())
                fetched.decoder->frame(0);
            return fetched;
        });
    }
    return m_sequenceStill.get();
}

qint64 VideoDecoder::rawIndex(qint64 us) const
{
    return qBound<qint64>(0, qint64(std::floor(us * m_rawFps / 1e6 + 1e-3)), std::max<qint64>(0, m_rawFrames - 1));
}

QImage VideoDecoder::frameAt(qint64 us, QSize maxSize)
{
    openPending();
    if (m_sequence) {
        VideoDecoder *still = m_open ? sequenceStill(us) : nullptr;
        if (still) {
            const QImage image = still->frameAt(0, maxSize);
            if (!image.isNull())
                m_image = image;
        }
        return m_image;
    }
    if (m_raw) {
        const qint64 index = rawIndex(us);
        if (m_imageUs == index && m_imageSize == maxSize && !m_image.isNull())
            return m_image;
        QImage image = m_raw->frame(index, maxSize);
        if (image.isNull())
            return m_image;
        if (!maxSize.isEmpty() && (image.width() > maxSize.width() || image.height() > maxSize.height()))
            image = image.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_image = image.convertToFormat(QImage::Format_RGB32);
        m_imageUs = index;
        m_imageSize = maxSize;
        return m_image;
    }
    if (!m_stillImage.isNull()) {
        QSize target = m_display;
        if (maxSize.isValid() && (target.width() > maxSize.width() || target.height() > maxSize.height()))
            target = target.scaled(maxSize, Qt::KeepAspectRatio);
        target = target.expandedTo(QSize(2, 2));
        if (m_imageUs == 0 && m_imageSize == target && !m_image.isNull())
            return m_image;
        QImage out = m_stillImage;
        if (out.size() != target)
            out = out.convertToFormat(QImage::Format_ARGB32_Premultiplied)
                     .scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_image = out.convertToFormat(QImage::Format_ARGB32);
        m_imageUs = 0;
        m_imageSize = target;
        return m_image;
    }
    if (!position(us) || !download(m_cur))
        return m_image;
    return convert(m_cur, m_still ? 0 : m_curUs, maxSize);
}

qint64 VideoDecoder::keyframeBefore(qint64 us) const
{
    if (!m_open || m_still || m_raw || !m_format || m_stream < 0)
        return -1;
    AVStream *stream = m_format->streams[m_stream];
    const int64_t ts = av_rescale_q(qMax<qint64>(0, us), AV_TIME_BASE_Q, m_timeBase) + m_startPts;
    const int index = av_index_search_timestamp(stream, ts, AVSEEK_FLAG_BACKWARD);
    const AVIndexEntry *entry = index >= 0 ? avformat_index_get_entry(stream, index) : nullptr;
    if (!entry)
        return -1;
    return qMax<qint64>(0, av_rescale_q(entry->timestamp - m_startPts, m_timeBase, AV_TIME_BASE_Q));
}

QImage VideoDecoder::keyframeAt(qint64 us, QSize maxSize)
{
    openPending();
    if (m_raw || m_still || !m_open || !m_codec)
        return frameAt(us, maxSize);
    seek(us);
    // Only keyframes reach the decoder's output: the first one out is the
    // keyframe the seek landed on.
    m_codec->skip_frame = AVDISCARD_NONKEY;
    qint64 at = 0;
    const bool decoded = decodeInto(m_cur, &at);
    if (m_codec)
        m_codec->skip_frame = AVDISCARD_DEFAULT;
    if (!decoded) {
        m_hasCur = m_hasNext = false;
        return m_open ? frameAt(us, maxSize) : QImage();
    }
    m_curUs = at; // normalize() (HDR) reads the current frame
    if (!download(m_cur))
        return m_open ? frameAt(us, maxSize) : QImage();
    const QImage image = convert(m_cur, at, maxSize);
    // The next request (keyframe or exact) starts from a fresh seek.
    av_frame_unref(m_cur);
    m_hasCur = m_hasNext = false;
    return image;
}

void VideoDecoder::setPreferSoftware(bool on)
{
    if (on == m_preferSoftware)
        return;
    m_preferSoftware = on;
    m_softCostUs = 0;
    // Playing again: the twin plays on from where it stands (if it's there).
    if (!on)
        m_softPlaying = m_soft && m_soft->isOpen();
    else
        m_softPlaying = false;
}

VideoFramePtr VideoDecoder::frame(qint64 us)
{
    if ((m_preferSoftware || m_softPlaying) && (m_hardware || m_hardwarePending) && !m_still && !m_sequence && !m_raw) {
        if (!m_soft)
            m_soft = std::make_unique<VideoDecoder>(m_path, false);
        if (m_soft->isOpen()) {
            m_soft->setScrubCache(m_scrubCache && m_preferSoftware);
            m_soft->setDraft(m_draft);
            QElapsedTimer timer;
            timer.start();
            VideoFramePtr picture = m_soft->frame(us);
            if (!m_preferSoftware) {
                // Playing: it stays while it decodes in well under a frame.
                m_softCostUs = m_softCostUs * 0.8 + timer.nsecsElapsed() / 1000.0 * 0.2;
                if (m_framePeriodUs > 0 && m_softCostUs > m_framePeriodUs * 0.6) {
                    m_softPlaying = false; // too heavy for software: hardware from here
                    m_soft->setScrubCache(false);
                    if (m_hardware && m_codec) {
                        m_soft.reset();
                        m_softCostUs = 0;
                    }
                }
            }
            if (picture)
                return picture;
        }
    }
    // Playback outgrew the twin (or it has nothing here): the GPU decoder
    // a paused opening put off opens now.
    if (m_hardwarePending && !openPending())
        return m_frame;
    if (m_soft && !m_preferSoftware && !m_softPlaying && m_open && m_codec) {
        // Hardware (or our own codec after openPending) took over playback:
        // release the twin so its contexts, thread pool and g_softwareDecoders
        // slot aren't kept alongside the active decoder. Pausing later
        // recreates m_soft lazily on demand.
        m_soft.reset();
        m_softCostUs = 0;
    }
    if (m_sequence) {
        VideoDecoder *still = m_open ? sequenceStill(us) : nullptr;
        if (still)
            if (VideoFramePtr picture = still->frame(0))
                m_frame = picture;
        return m_frame;
    }
    if (m_raw) {
        // The SDK's RGBA picture as a frame the renderers take as it is.
        const qint64 index = rawIndex(us);
        if (m_frame && m_frameUs == index)
            return m_frame;
        const QImage image = m_raw->frame(index).convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull())
            return m_frame;
        std::shared_ptr<AVFrame> av(av_frame_alloc(), [](AVFrame *f) { av_frame_free(&f); });
        if (!av)
            return m_frame;
        av->format = AV_PIX_FMT_RGBA;
        av->width = image.width();
        av->height = image.height();
        if (av_frame_get_buffer(av.get(), 32) < 0)
            return m_frame;
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(av->data[0] + size_t(y) * av->linesize[0], image.constScanLine(y), size_t(image.width()) * 4);
        auto result = std::make_shared<VideoFrame>();
        result->format = VideoFrame::RGBA;
        result->width = image.width();
        result->height = image.height();
        result->fullRange = true;
        result->display = m_display;
        result->frame = av;
        m_frame = result;
        m_frameUs = index;
        return m_frame;
    }
    if (!m_stillImage.isNull()) {
        if (m_frame)
            return m_frame;
        std::shared_ptr<AVFrame> av(av_frame_alloc(), [](AVFrame *f) { av_frame_free(&f); });
        if (!av)
            return m_frame;
        av->format = AV_PIX_FMT_RGBA;
        av->width = m_stillImage.width();
        av->height = m_stillImage.height();
        if (av_frame_get_buffer(av.get(), 32) < 0)
            return m_frame;
        for (int y = 0; y < m_stillImage.height(); ++y)
            std::memcpy(av->data[0] + size_t(y) * av->linesize[0],
                        m_stillImage.constScanLine(y),
                        size_t(m_stillImage.width()) * 4);
        auto result = std::make_shared<VideoFrame>();
        result->format = VideoFrame::RGBA;
        result->width = m_stillImage.width();
        result->height = m_stillImage.height();
        result->fullRange = true;
        result->rotation = 0;
        result->display = m_display;
        result->frame = av;
        m_frame = result;
        m_frameUs = 0;
        return m_frame;
    }
    if (!m_still && m_hasCur && us < m_curUs) {
        qint64 start = 0;
        if (VideoFramePtr hit = cachedBehind(qMax<qint64>(0, us), &start)) {
            m_frame = hit;
            m_frameUs = start;
            return m_frame;
        }
    }
    if (m_draft && !m_still && m_codec && m_framePeriodUs > 0) {
        const qint64 key = keyframeBefore(us);
        const bool seeking = !m_hasCur || us < m_curUs || key > m_curUs;
        if (key >= 0 && seeking && us - key > m_framePeriodUs * 8)
            us = key;
        else if (!seeking && us - m_curUs > m_framePeriodUs * 24 && m_frame)
            return m_frame; // the drag outruns the decoder: hold the frame
    }
    const bool ok = position(us);
    m_refill = false;
    if (!ok)
        return m_frame;
    const qint64 at = m_still ? 0 : m_curUs;
    if (m_frame && m_frameUs == at)
        return m_frame;
    VideoFramePtr normalized = normalize();
    if (normalized) {
        m_frame = normalized;
        m_frameUs = at;
    }
    return m_frame;
}

namespace {
// Every decoder's scrub cache together: bounded so multi-track scrubbing stays
// responsive without pinning gigabytes of decoded YUV frames in RAM.
std::atomic<qint64> g_scrubBytes{0};
std::atomic<qint64> g_scrubBudgetAll{512ll << 20};
}

void VideoDecoder::setScrubBudget(qint64 allBytes)
{
    g_scrubBudgetAll = qBound<qint64>(64ll << 20, allBytes, 768ll << 20);
}

qint64 VideoDecoder::scrubBudget()
{
    return g_scrubBudgetAll;
}

qint64 VideoDecoder::perDecoderScrubBudget()
{
    return qMin<qint64>(g_scrubBudgetAll.load() * 3 / 8, 256ll << 20);
}

qint64 VideoDecoder::scrubCachedBytes()
{
    return g_scrubBytes.load();
}

void VideoDecoder::dropBehind()
{
    g_scrubBytes -= m_backBytes;
    m_back.clear();
    m_backBytes = 0;
}

void VideoDecoder::keepBehind(qint64 from, qint64 until)
{
    const qint64 kScrubBudgetAll = g_scrubBudgetAll, kBudget = perDecoderScrubBudget();
    if (m_back.count(from))
        return;
    VideoFramePtr frame = normalize();
    if (!frame)
        return;
    const qint64 bytes = qint64(frame->width) * frame->height * (frame->format == VideoFrame::RGBA64 ? 8 : frame->format == VideoFrame::RGBA ? 4 : frame->deep() ? 3 : 2) * 3 / 4;
    m_back.emplace(from, Cached{frame, until, bytes});
    m_backBytes += bytes;
    g_scrubBytes += bytes;
    // Keep the frames nearest the one just decoded: drop from whichever end
    // lies farther from it, past this decoder's budget or everyone's.
    while ((m_backBytes > kBudget || g_scrubBytes.load() > kScrubBudgetAll) && m_back.size() > 1) {
        auto first = m_back.begin();
        auto last = std::prev(m_back.end());
        auto drop = (from - first->first) >= (last->first - from) ? first : last;
        m_backBytes -= drop->second.bytes;
        g_scrubBytes -= drop->second.bytes;
        m_back.erase(drop);
    }
}

VideoFramePtr VideoDecoder::cachedBehind(qint64 us, qint64 *start) const
{
    auto it = m_back.upper_bound(us);
    if (it == m_back.begin())
        return nullptr;
    --it;
    if (us >= it->second.until)
        return nullptr;
    *start = it->first;
    return it->second.frame;
}

VideoFramePtr VideoDecoder::normalize()
{
    if (!download(m_cur))
        return nullptr;
    const AVFrame *src = m_cur;
    if (src->width <= 0 || src->height <= 0 || src->format < 0)
        return nullptr;
    auto result = std::make_shared<VideoFrame>();
    result->width = src->width;
    result->height = src->height;
    result->rotation = m_rotation;
    result->display = m_display;
    switch (src->colorspace) {
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        result->colorspace = 601;
        break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        result->colorspace = 2020;
        break;
    case AVCOL_SPC_BT709:
        result->colorspace = 709;
        break;
    default:
        result->colorspace = src->height >= 720 ? 709 : 601;
    }
    const AVPixelFormat format = AVPixelFormat(src->format);
    result->fullRange = src->color_range == AVCOL_RANGE_JPEG || format == AV_PIX_FMT_YUVJ420P || format == AV_PIX_FMT_YUVJ422P
                        || format == AV_PIX_FMT_YUVJ444P || format == AV_PIX_FMT_YUVJ440P || format == AV_PIX_FMT_YUVJ411P;
    // The frame's own tag, or the stream's where a decoder leaves the frame
    // untagged (some builds' ProRes decoder does), so HDR isn't read as SDR.
    AVColorTransferCharacteristic trc = src->color_trc;
    if (trc == AVCOL_TRC_UNSPECIFIED && m_codec)
        trc = m_codec->color_trc;
    if (trc == AVCOL_TRC_UNSPECIFIED && m_format && m_stream >= 0 && m_stream < int(m_format->nb_streams))
        trc = m_format->streams[m_stream]->codecpar->color_trc;
    result->transfer = trc == AVCOL_TRC_SMPTE2084 ? VideoFrame::Pq : trc == AVCOL_TRC_ARIB_STD_B67 ? VideoFrame::Hlg : VideoFrame::Sdr;
    // HDR without a matrix tag is Rec. 2020 in practice.
    if (result->transfer != VideoFrame::Sdr && src->colorspace == AVCOL_SPC_UNSPECIFIED)
        result->colorspace = 2020;
    // Project Settings > Color Manage Auto Detected Log: camera log footage
    // is converted to the Rec. 709 sequence like HDR is.
    // Source Settings can say otherwise, for this file only.
    if (const int generation = colorpipe::logGeneration(); generation != m_logGeneration) {
        m_logGeneration = generation;
        m_logOverride = colorpipe::logOverride(m_path);
    }
    // Color Management > Preserve RGB: no input color management at all,
    // HDR and log files taken as the plain values they hold.
    if (m_logOverride == colorpipe::PreserveRgb || colorpipe::options().passthrough) {
        result->transfer = VideoFrame::Sdr;
    } else if (m_logOverride >= 0) {
        // An override says what the file is, whatever its tags: HDR files
        // too (Rec. 709 takes a mistagged one as SDR).
        result->transfer = m_logOverride;
        if (colorpipe::uses601(m_logOverride))
            result->colorspace = 601;
        else if (src->colorspace == AVCOL_SPC_UNSPECIFIED
                 && (m_logOverride == colorpipe::Rec2020Scene || m_logOverride == colorpipe::Rec2100HlgScene || m_logOverride == colorpipe::Rec2100PqScene))
            result->colorspace = 2020;
    } else if (result->transfer == VideoFrame::Sdr) {
        if (colorpipe::options().manageLog) {
            if (m_logTransfer < 0)
                m_logTransfer = colorpipe::logTransferFor(m_path);
            if (m_logTransfer > 0)
                result->transfer = m_logTransfer;
        }
    }

    auto shared = [](AVFrame *frame) { return std::shared_ptr<AVFrame>(frame, [](AVFrame *f) { av_frame_free(&f); }); };
    if (format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_YUVJ420P || format == AV_PIX_FMT_NV12) {
        AVFrame *copy = av_frame_clone(src);
        if (!copy)
            return nullptr;
        result->format = format == AV_PIX_FMT_NV12 ? VideoFrame::NV12 : VideoFrame::YUV420P;
        result->frame = shared(copy);
        return result;
    }
    // 10 and 12-bit 4:2:0 and P010 go to the GPU as they are, as 16-bit
    // textures, so the extra precision survives until the shader grades it.
    if (format == AV_PIX_FMT_YUV420P10LE || format == AV_PIX_FMT_YUV420P12LE || format == AV_PIX_FMT_P010LE) {
        AVFrame *copy = av_frame_clone(src);
        if (!copy)
            return nullptr;
        result->format = format == AV_PIX_FMT_P010LE ? VideoFrame::P010 : VideoFrame::YUV420P16;
        result->bits = format == AV_PIX_FMT_YUV420P12LE ? 12 : 10;
        result->frame = shared(copy);
        return result;
    }

    // Everything else is converted once on the CPU: RGB and alpha sources to
    // RGBA, other 8-bit YUV layouts (4:2:2, 4:4:4) to 4:2:0, and deeper YUV
    // ones (10-bit 4:2:2 ProRes, say) to 10 or 12-bit 4:2:0, keeping their depth.
    const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(format);
    const bool rgba = descriptor && (descriptor->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL));
    const int depth = descriptor ? descriptor->comp[0].depth : 8;
    const AVPixelFormat target = rgba ? (depth > 8 ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA)
                               : depth > 10 ? AV_PIX_FMT_YUV420P12LE : depth > 8 ? AV_PIX_FMT_YUV420P10LE : AV_PIX_FMT_YUV420P;
    m_normalizeSws = sws_getCachedContext(m_normalizeSws, src->width, src->height, format, src->width, src->height,
                                          target, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_normalizeSws)
        return nullptr;
    // The file's matrix and range: YUV to YUV keeps the range it came in
    // (a full-range yuvj422p stays full, as `fullRange` says), YUV to RGBA
    // decodes with the right matrix and range.
    if (!(descriptor && (descriptor->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL)))) {
        const int *coefficients = sws_getCoefficients(result->colorspace == 601 ? SWS_CS_ITU601 : result->colorspace == 2020 ? SWS_CS_BT2020
                                                                                                                            : SWS_CS_ITU709);
        const int range = result->fullRange ? 1 : 0;
        sws_setColorspaceDetails(m_normalizeSws, coefficients, range, coefficients, rgba ? 1 : range, 0, 1 << 16, 1 << 16);
    }
    AVFrame *out = av_frame_alloc();
    if (!out)
        return nullptr;
    out->format = target;
    out->width = src->width;
    out->height = src->height;
    if (av_frame_get_buffer(out, 32) < 0
        || sws_scale(m_normalizeSws, src->data, src->linesize, 0, src->height, out->data, out->linesize) <= 0) {
        av_frame_free(&out);
        return nullptr;
    }
    if (rgba && !m_alphaMode.isEmpty() && (descriptor->flags & AV_PIX_FMT_FLAG_ALPHA)) {
        // Interpret Footage > Alpha Channel: opaque, inverted, or colors
        // that were stored multiplied by alpha, divided back out.
        // The mode chosen once, rows side by side, and premultiplied colors
        // divided out by a table (an integer divide per channel before).
        const int mode = m_alphaMode == "ignore" ? 0 : m_alphaMode == "invert" ? 1 : 2;
        static const std::array<uint8_t, 256 * 256> unpremultiply = [] {
            std::array<uint8_t, 256 * 256> table{};
            for (int a = 1; a < 256; ++a)
                for (int c = 0; c < 256; ++c)
                    table[size_t(a) * 256 + c] = uint8_t(std::min(255, (c * 255 + a / 2) / a));
            return table;
        }();
        uint8_t *const base = out->data[0];
        const size_t stride = size_t(out->linesize[0]);
        const int width = out->width;
        parallelFor(out->height, qint64(width) * out->height, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                uint8_t *px = base + size_t(y) * stride;
                if (target == AV_PIX_FMT_RGBA64LE) {
                    auto *p = reinterpret_cast<quint16 *>(px);
                    for (int x = 0; x < width; ++x, p += 4) {
                        if (mode == 0) p[3] = 65535;
                        else if (mode == 1) p[3] = 65535 - p[3];
                        else if (p[3])
                            for (int k = 0; k < 3; ++k)
                                p[k] = quint16(std::min(65535u, (p[k] * 65535u + p[3] / 2) / p[3]));
                    }
                    continue;
                }
                if (mode == 0) {
                    for (int x = 0; x < width; ++x, px += 4)
                        px[3] = 255;
                } else if (mode == 1) {
                    for (int x = 0; x < width; ++x, px += 4)
                        px[3] = uint8_t(255 - px[3]);
                } else {
                    for (int x = 0; x < width; ++x, px += 4)
                        if (px[3] > 0 && px[3] < 255) {
                            const uint8_t *row = unpremultiply.data() + size_t(px[3]) * 256;
                            px[0] = row[px[0]];
                            px[1] = row[px[1]];
                            px[2] = row[px[2]];
                        }
                }
            }
        });
    }
    result->format = target == AV_PIX_FMT_RGBA64LE ? VideoFrame::RGBA64 : rgba ? VideoFrame::RGBA : target == AV_PIX_FMT_YUV420P ? VideoFrame::YUV420P : VideoFrame::YUV420P16;
    result->bits = target == AV_PIX_FMT_RGBA64LE ? 16 : target == AV_PIX_FMT_YUV420P12LE ? 12 : target == AV_PIX_FMT_YUV420P10LE ? 10 : 8;
    result->fullRange = rgba ? true : result->fullRange;
    // RGB stills aren't guessed to be camera log (the auto detection reads
    // video files), but their HDR tags and a Source Settings override stand.
    if (rgba && m_logOverride < 0 && trc != AVCOL_TRC_SMPTE2084 && trc != AVCOL_TRC_ARIB_STD_B67)
        result->transfer = VideoFrame::Sdr;
    result->frame = shared(out);
    return result;
}

float VideoFrame::sampleScale() const
{
    if (format == YUV420P16)
        return 65535.0f / float((1 << bits) - 1);
    if (format == P010)
        return 65535.0f / (1023.0f * 64.0f);
    return 1.0f;
}

namespace hdr {

namespace {
float pqToNits(float e)
{
    constexpr float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::clamp(e, 0.0f, 1.0f), 1.0f / m2);
    return 10000.0f * std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
}
float hlgToScene(float e)
{
    constexpr float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    e = std::clamp(e, 0.0f, 1.0f);
    return e <= 0.5f ? e * e / 3.0f : (std::exp((e - c) / a) + b) / 12.0f;
}
}

void toSdr(float rgb[3], int transfer, const ToneMap &map)
{
    if (transfer >= colorpipe::SLog3) {
        colorpipe::logToSdr(rgb, transfer);
        return;
    }
    // Project Settings > HDR Graphics White: the nits sequence white is.
    const float kReferenceWhite = std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f);
    float l[3];
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            l[i] = pqToNits(rgb[i]) / kReferenceWhite;
    } else {
        // HLG: scene light through the BT.2100 OOTF for a 1000 nit display
        // (system gamma 1.2).
        for (int i = 0; i < 3; ++i)
            l[i] = hlgToScene(rgb[i]);
        const float y = 0.2627f * l[0] + 0.6780f * l[1] + 0.0593f * l[2];
        const float gain = kPeak * std::pow(std::max(y, 1e-6f), 0.2f) / kReferenceWhite;
        for (float &v : l)
            v *= gain;
    }
    toSdrFromLight(l, map);
    // Display-referred Rec. 709 (BT.1886, gamma 2.4).
    for (int i = 0; i < 3; ++i)
        rgb[i] = std::pow(l[i], 1.0f / 2.4f);
}

void toSdrFromLight(float l[3], const ToneMap &map)
{
    const float kReferenceWhite = std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f);
    // Rec. 2020 primaries to Rec. 709, in linear light.
    float c[3] = {1.6605f * l[0] - 0.5876f * l[1] - 0.0728f * l[2],
                  -0.1246f * l[0] + 1.1329f * l[1] - 0.0083f * l[2],
                  -0.0182f * l[0] - 0.1006f * l[1] + 1.1187f * l[2]};
    if (map.gamutCompress) {
        // Out of gamut (a channel below zero): toward the color's own
        // luma, landing a little inside the Rec. 709 edge so the
        // weakest channel keeps a trace of itself.
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        const float mn = std::min({c[0], c[1], c[2]});
        if (mn < 0 && y > 0) {
            const float t = 0.92f * y / (y - mn);
            for (float &v : c)
                v = y + (v - y) * t;
        }
    }
    // Shift negative primaries together so clipping cannot erase hue differences.
    if (map.method == ToneMap::HuePreserve) {
        const float floor = std::min({0.f, c[0], c[1], c[2]});
        for (float &v : c) v -= floor;
    }
    // SDR Conform: brightness as a gain, contrast as a power around mid grey.
    for (float &v : c) {
        v = std::max(v, 0.0f) * map.gain;
        if (map.contrast != 0)
            v = 0.18f * std::pow(v / 0.18f, 1.0f + map.contrast);
    }
    if (map.method == ToneMap::Filmic) {
        // A filmic curve on each channel (Narkowicz's ACES fit): a toe, a
        // shoulder, and bright colors run toward white.
        for (float &v : c) {
            const float x = v * 0.6f;
            v = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f);
        }
    } else if (map.method == ToneMap::Neutral) {
        // Highlights roll off on the brightest channel, so hues hold: linear
        // up to the knee, then an extended Reinhard curve that reaches 1 at
        // the peak.
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        const float white = std::max(1.01f, (kPeak / kReferenceWhite - knee) / (1.0f - knee));
        const float m = std::max({c[0], c[1], c[2]});
        if (m > knee) {
            const float u = (m - knee) / (1.0f - knee);
            const float mapped = knee + (1.0f - knee) * u * (1.0f + u / (white * white)) / (1.0f + u);
            for (float &v : c)
                v *= mapped / m;
        }
    } else if (map.method == ToneMap::HuePreserve || map.method == ToneMap::ByChannel) {
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        const float white = std::max(1.01f, (kPeak / kReferenceWhite - knee) / (1.0f - knee));
        auto roll = [&](float v) {
            if (v <= knee)
                return v;
            const float u = (v - knee) / (1.0f - knee);
            return knee + (1.0f - knee) * u * (1.0f + u / (white * white)) / (1.0f + u);
        };
        if (map.method == ToneMap::ByChannel) {
            for (float &v : c)
                v = roll(v);
        } else {
            // Roll luminance and fit the peak with a common scale.
            const float y = .2126f*c[0] + .7152f*c[1] + .0722f*c[2];
            const float peak = std::max({c[0], c[1], c[2], 1.f});
            const float scale = std::min(1.f/peak, y > knee ? roll(y)/y : 1.f);
            for (float &v : c) v *= scale;
        }
    } // Clip: whatever passes white is cut there.
    if (map.highlightSat < 1 && map.method != ToneMap::Clip) {
        // Highlight Saturation: the rolled-off top end toward white.
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        const float m = std::max({c[0], c[1], c[2]});
        const float w = std::clamp((m - knee) / (1.0f - knee), 0.0f, 1.0f);
        const float keep = 1 - (1 - std::max(map.highlightSat, 0.0f)) * w * w * (3 - 2 * w);
        const float y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        for (float &v : c)
            v = y + (v - y) * keep;
    }
    for (int i = 0; i < 3; ++i)
        l[i] = std::clamp(c[i], 0.0f, 1.0f);
}

// Neutral without SDR Conform's contrast or Highlight Saturation (what
// sequences start with), step for step as above.
A1_PIXEL_MATH_BEGIN
A1_WIDE_LOOP static void neutralFromLight(float *__restrict r, float *__restrict g, float *__restrict b, int n, float gain, float knee,
                                          float white, bool compress)
{
    const auto top = [](float x, float y) { return x < y ? y : x; };
    const auto low = [](float x, float y) { return y < x ? y : x; };
    for (int i = 0; i < n; ++i) {
        float c0 = 1.6605f * r[i] - 0.5876f * g[i] - 0.0728f * b[i];
        float c1 = -0.1246f * r[i] + 1.1329f * g[i] - 0.0083f * b[i];
        float c2 = -0.0182f * r[i] - 0.1006f * g[i] + 1.1187f * b[i];
        const float y = 0.2126f * c0 + 0.7152f * c1 + 0.0722f * c2;
        const float mn = low(low(c0, c1), c2);
        const bool pull = compress & (mn < 0) & (y > 0);
        const float t = 0.92f * y / (pull ? y - mn : 1.0f);
        c0 = pull ? y + (c0 - y) * t : c0;
        c1 = pull ? y + (c1 - y) * t : c1;
        c2 = pull ? y + (c2 - y) * t : c2;
        c0 = top(c0, 0.0f) * gain;
        c1 = top(c1, 0.0f) * gain;
        c2 = top(c2, 0.0f) * gain;
        const float m = top(top(c0, c1), c2);
        const float u = (m - knee) / (1.0f - knee);
        const float mapped = knee + (1.0f - knee) * u * (1.0f + u / (white * white)) / (1.0f + u);
        const float scale = m > knee ? mapped / (m > knee ? m : 1.0f) : 1.0f;
        r[i] = low(top(c0 * scale, 0.0f), 1.0f);
        g[i] = low(top(c1 * scale, 0.0f), 1.0f);
        b[i] = low(top(c2 * scale, 0.0f), 1.0f);
    }
}
A1_PIXEL_MATH_END

void toSdrFromLight(float *r, float *g, float *b, int n, const ToneMap &map)
{
    if (map.method == ToneMap::Neutral && map.contrast == 0 && map.highlightSat >= 1) {
        const float reference = std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f);
        const float knee = std::clamp(map.knee, 0.3f, 0.98f);
        neutralFromLight(r, g, b, n, map.gain, knee, std::max(1.01f, (kPeak / reference - knee) / (1.0f - knee)), map.gamutCompress);
        return;
    }
    for (int i = 0; i < n; ++i) {
        float l[3] = {r[i], g[i], b[i]};
        toSdrFromLight(l, map);
        r[i] = l[0];
        g[i] = l[1];
        b[i] = l[2];
    }
}

int workingTransfer(const QString &space)
{
    if (space == QLatin1String("acescct")) return colorpipe::AcesCct;
    return space == QLatin1String("rec2100pq") ? int(VideoFrame::Pq) : space == QLatin1String("rec2100hlg") ? int(VideoFrame::Hlg) : 0;
}

namespace {
float nitsToPq(float nits)
{
    constexpr float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::clamp(nits / 10000.0f, 0.0f, 1.0f), m1);
    return std::pow((c1 + c2 * p) / (1.0f + c3 * p), m2);
}
float sceneToHlg(float l)
{
    constexpr float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
    l = std::max(l, 0.0f);
    return l <= 1.0f / 12.0f ? std::sqrt(3.0f * l) : a * std::log(12.0f * l - b) + c;
}
}

void encodeHdr(float rgb[3], int transfer)
{
    if (transfer == colorpipe::AcesCct) {
        // Rec. 2020 display light to AP1, with diffuse white at scene 1.
        const float r = rgb[0], g = rgb[1], b = rgb[2];
        rgb[0] = .974903f*r + .019578f*g + .005519f*b;
        rgb[1] = .002170f*r + .995587f*g + .002243f*b;
        rgb[2] = .004781f*r + .024553f*g + .970666f*b;
        const float white = std::clamp(colorpipe::options().hdrWhite.load(), 50.f, 1000.f);
        for (int i = 0; i < 3; ++i) {
            const float x = rgb[i] / white;
            rgb[i] = x <= .0078125f ? 10.54023774f*x + .072905534f : (std::log2(x) + 9.72f) / 17.52f;
        }
        return;
    }
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            rgb[i] = nitsToPq(rgb[i]);
        return;
    }
    // HLG: display light back to scene light through the inverse OOTF of a
    // 1000 nit display (system gamma 1.2), then the OETF.
    float d[3] = {std::max(rgb[0], 0.0f) / kPeak, std::max(rgb[1], 0.0f) / kPeak, std::max(rgb[2], 0.0f) / kPeak};
    const float yd = 0.2627f * d[0] + 0.6780f * d[1] + 0.0593f * d[2];
    const float gain = yd > 0 ? std::pow(yd, 1.0f / 1.2f - 1.0f) : 0.0f;
    for (int i = 0; i < 3; ++i)
        rgb[i] = sceneToHlg(d[i] * gain);
}

void decodeHdr(float rgb[3], int transfer)
{
    if (transfer == colorpipe::AcesCct) {
        const float white = std::clamp(colorpipe::options().hdrWhite.load(), 50.f, 1000.f);
        auto light = [white](float x) {
            return white * (x <= .15525114f ? (x - .072905534f) / 10.54023774f : std::exp2(x*17.52f - 9.72f));
        };
        const float r = light(rgb[0]), g = light(rgb[1]), b = light(rgb[2]);
        rgb[0] = 1.025816f*r - .020030f*g - .005786f*b;
        rgb[1] = -.002225f*r + 1.004534f*g - .002309f*b;
        rgb[2] = -.004997f*r - .025311f*g + 1.030308f*b;
        return;
    }
    if (transfer == VideoFrame::Pq) {
        for (int i = 0; i < 3; ++i)
            rgb[i] = pqToNits(rgb[i]);
        return;
    }
    for (int i = 0; i < 3; ++i)
        rgb[i] = hlgToScene(rgb[i]);
    const float y = 0.2627f * rgb[0] + 0.6780f * rgb[1] + 0.0593f * rgb[2];
    const float gain = kPeak * std::pow(std::max(y, 1e-6f), 0.2f);
    for (int i = 0; i < 3; ++i)
        rgb[i] *= gain;
}

void sdrToHdr(float rgb[3], int transfer, float white)
{
    // BT.1886 to linear, Rec. 709 primaries to Rec. 2020, white to nits.
    const float l[3] = {std::pow(std::clamp(rgb[0], 0.0f, 1.0f), 2.4f), std::pow(std::clamp(rgb[1], 0.0f, 1.0f), 2.4f),
                        std::pow(std::clamp(rgb[2], 0.0f, 1.0f), 2.4f)};
    rgb[0] = (0.6274f * l[0] + 0.3293f * l[1] + 0.0433f * l[2]) * white;
    rgb[1] = (0.0691f * l[0] + 0.9195f * l[1] + 0.0114f * l[2]) * white;
    rgb[2] = (0.0164f * l[0] + 0.0880f * l[1] + 0.8956f * l[2]) * white;
    encodeHdr(rgb, transfer);
}

void sdrImageToHdr(uchar *data, qsizetype pixels, int transfer, float white)
{
    if (transfer == colorpipe::AcesCct) {
        auto *p = reinterpret_cast<quint16 *>(data);
        for (qsizetype i = 0; i < pixels; ++i, p += 4) {
            float rgb[3] = {p[0]/65535.f, p[1]/65535.f, p[2]/65535.f};
            sdrToHdr(rgb, transfer, white);
            for (int k = 0; k < 3; ++k)
                p[k] = quint16(std::clamp(rgb[k], 0.f, 1.f)*65535.f + .5f);
        }
        return;
    }
    // A table per channel to linear light; the primaries mix; then a fine
    // table from linear (0..1 of white) to the signal, interpolated. Made
    // once per transfer and white, shared by the threads.
    constexpr int kSteps = 4096;
    struct Tables {
        std::vector<float> toLinear, encode;
        int transfer = -1;
        float white = 0;
    };
    static std::mutex mutex;
    static std::shared_ptr<const Tables> cached;
    std::shared_ptr<const Tables> tables;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!cached || cached->transfer != transfer || cached->white != white) {
            auto made = std::make_shared<Tables>();
            made->toLinear.resize(65536);
            for (int i = 0; i < 65536; ++i)
                made->toLinear[size_t(i)] = std::pow(i / 65535.0f, 2.4f);
            made->encode.resize(kSteps + 2);
            for (int i = 0; i <= kSteps + 1; ++i) {
                // Greys: HLG's inverse OOTF depends on luma, which for a
                // grey is the level, so this is exact for greys and close
                // for colors.
                float v[3] = {white * i / kSteps, white * i / kSteps, white * i / kSteps};
                encodeHdr(v, transfer);
                made->encode[size_t(i)] = v[0];
            }
            made->transfer = transfer;
            made->white = white;
            cached = made;
        }
        tables = cached;
    }
    const float *toLinear = tables->toLinear.data(), *encode = tables->encode.data();
    auto signal = [encode](float linear) {
        const float x = std::clamp(linear, 0.0f, 1.0f) * kSteps;
        const int i = int(x);
        const float f = x - float(i);
        return encode[i] + (encode[i + 1] - encode[i]) * f;
    };
    quint16 *all = reinterpret_cast<quint16 *>(data);
    constexpr int kChunk = 4096;
    const int chunks = int((pixels + kChunk - 1) / kChunk);
    parallelFor(chunks, pixels, [&](int begin, int end) {
        for (qsizetype n = qsizetype(begin) * kChunk, last = std::min(pixels, qsizetype(end) * kChunk); n < last; ++n) {
            quint16 *p = all + n * 4;
            const float l0 = toLinear[p[0]], l1 = toLinear[p[1]], l2 = toLinear[p[2]];
            p[0] = quint16(signal(0.6274f * l0 + 0.3293f * l1 + 0.0433f * l2) * 65535.0f + 0.5f);
            p[1] = quint16(signal(0.0691f * l0 + 0.9195f * l1 + 0.0114f * l2) * 65535.0f + 0.5f);
            p[2] = quint16(signal(0.0164f * l0 + 0.0880f * l1 + 0.8956f * l2) * 65535.0f + 0.5f);
        }
    });
}

}

int hdr::toneMapMethod(const QString &name)
{
    if (name == QLatin1String("clip"))
        return ToneMap::Clip;
    if (name == QLatin1String("filmic"))
        return ToneMap::Filmic;
    if (name == QLatin1String("hue"))
        return ToneMap::HuePreserve;
    if (name == QLatin1String("channel"))
        return ToneMap::ByChannel;
    return ToneMap::Neutral;
}

QImage VideoFrame::toImage(QSize maxSize, const hdr::ToneMap &map) const
{
    return convertImage(maxSize, map, false);
}

QImage VideoFrame::toSignal(QSize maxSize) const
{
    return convertImage(maxSize, {}, true);
}

QImage VideoFrame::convertImage(QSize maxSize, const hdr::ToneMap &map, bool signal) const
{
    if (!frame)
        return {};
    QSize target = display.isValid() ? display : QSize(width, height);
    if (maxSize.isValid() && (target.width() > maxSize.width() || target.height() > maxSize.height()))
        target = target.scaled(maxSize, Qt::KeepAspectRatio);
    target = target.expandedTo(QSize(2, 2));
    const QSize scaled = (rotation == 90 || rotation == 270) ? target.transposed() : target;
    const AVPixelFormat source = format == RGBA64 ? AV_PIX_FMT_RGBA64LE : format == RGBA ? AV_PIX_FMT_RGBA : format == NV12 ? AV_PIX_FMT_NV12
                               : format == P010 ? AV_PIX_FMT_P010LE
                               : format == YUV420P16 ? (bits == 12 ? AV_PIX_FMT_YUV420P12LE : AV_PIX_FMT_YUV420P10LE)
                               : AV_PIX_FMT_YUV420P;
    // HDR goes through 16-bit R'G'B' so tone mapping starts from the full
    // precision, then down to 8 bits after it.
    const bool toneMap = !signal && transfer != Sdr && format != RGBA && format != RGBA64;
    // An 8-bit source's signal goes out at 8 bits and is widened after:
    // nothing to keep below that, and swscale's 8-bit 4:2:0 to RGBA64 is
    // wrong on Apple Silicon (bright green came out near black).
    const bool narrow = format == RGBA || format == YUV420P || format == NV12;
    const bool deepOut = toneMap || (signal && !narrow);
    // One scaler per thread, reused while the sizes and formats stay
    // (making one builds its filter tables, about a millisecond, per frame).
    struct SwsFree { void operator()(SwsContext *c) const { sws_freeContext(c); } };
    thread_local std::unique_ptr<SwsContext, SwsFree> cached;
    const bool yuv = format != RGBA && format != RGBA64;
    // Deep Y'CbCr to 16-bit R'G'B': swscale only scales (to 16-bit 4:4:4)
    // and the matrix is done here. Its own Y'CbCr to RGBA64 is wrong on
    // Apple Silicon (bright green came out near black, 8 and 10-bit alike).
    const bool ownMatrix = deepOut && yuv;
    SwsContext *sws = sws_getCachedContext(cached.release(), width, height, source, scaled.width(), scaled.height(),
                                           ownMatrix ? AV_PIX_FMT_YUV444P16LE : deepOut ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA,
                                           SWS_BILINEAR, nullptr, nullptr, nullptr);
    cached.reset(sws);
    if (!sws)
        return {};
    if (yuv && !ownMatrix) {
        const int *coefficients = sws_getCoefficients(colorspace == 601 ? SWS_CS_ITU601 : colorspace == 2020 ? SWS_CS_BT2020 : SWS_CS_ITU709);
        sws_setColorspaceDetails(sws, coefficients, fullRange ? 1 : 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    }
    QImage image(scaled, deepOut ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    if (image.isNull())
        return {};
    if (ownMatrix) {
        const int w = scaled.width(), h = scaled.height();
        std::vector<quint16> yuvPlanes(size_t(w) * h * 3);
        uint8_t *planes[4] = {reinterpret_cast<uint8_t *>(yuvPlanes.data()), reinterpret_cast<uint8_t *>(yuvPlanes.data() + size_t(w) * h),
                              reinterpret_cast<uint8_t *>(yuvPlanes.data() + size_t(w) * h * 2), nullptr};
        int strides[4] = {w * 2, w * 2, w * 2, 0};
        if (sws_scale(sws, frame->data, frame->linesize, 0, height, planes, strides) <= 0)
            return {};
        // Kr, Kb of the file's matrix; code values at 16 bits (swscale
        // widens 8, 10 and 12-bit samples to it), limited range unless full.
        // Fixed point at 2^13 (sums stay under 2^31): a 4K frame's matrix in
        // 11 ms on one core, where floats with rounding took 43 to 91.
        const double kr = colorspace == 601 ? 0.299 : colorspace == 2020 ? 0.2627 : 0.2126;
        const double kb = colorspace == 601 ? 0.114 : colorspace == 2020 ? 0.0593 : 0.0722;
        const double kg = 1 - kr - kb;
        const double unit = 8192, ky = 65535.0 / (fullRange ? 65535 : 60160 - 4096) * unit, kc = 65535.0 / (fullRange ? 65535 : 61440 - 4096) * unit;
        const int yBlack = fullRange ? 0 : 4096, cy = int(std::lround(ky));
        const int crR = int(std::lround(2 * (1 - kr) * kc)), cbB = int(std::lround(2 * (1 - kb) * kc));
        const int cbG = int(std::lround(-2 * (1 - kb) * kb / kg * kc)), crG = int(std::lround(-2 * (1 - kr) * kr / kg * kc));
        uchar *const base = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const quint16 *const ys = yuvPlanes.data(), *const cbs = ys + size_t(w) * h, *const crs = cbs + size_t(w) * h;
        parallelFor(h, qint64(w) * h, [&](int from, int to) {
            const auto code = [](int v) { return quint16(v < 0 ? 0 : v > 65535 ? 65535 : v); };
            for (int y = from; y < to; ++y) {
                const size_t row = size_t(y) * w;
                quint16 *out = reinterpret_cast<quint16 *>(base + y * stride);
                for (int x = 0; x < w; ++x, out += 4) {
                    const int l = cy * (ys[row + x] - yBlack) + 4096; // + half a step, rounding
                    const int cb = cbs[row + x] - 32768, cr = crs[row + x] - 32768;
                    out[0] = code((l + crR * cr) >> 13);
                    out[1] = code((l + cbG * cb + crG * cr) >> 13);
                    out[2] = code((l + cbB * cb) >> 13);
                    out[3] = 65535;
                }
            }
        });
    } else {
        uint8_t *planes[4] = {image.bits(), nullptr, nullptr, nullptr};
        int strides[4] = {int(image.bytesPerLine()), 0, 0, 0};
        if (sws_scale(sws, frame->data, frame->linesize, 0, height, planes, strides) <= 0)
            return {};
    }
    if (toneMap) {
        // Rows side by side: several pow/exp per pixel made a 4K frame
        // tens of milliseconds on one core.
        QImage sdr(image.size(), QImage::Format_RGBA8888);
        const QImage &deep = image;
        uchar *const outBase = sdr.bits(); // detached once, here, not per row on many threads
        const qsizetype outStride = sdr.bytesPerLine();
        parallelFor(image.height(), qint64(image.width()) * image.height(), [&](int from, int to) {
            for (int y = from; y < to; ++y) {
                const quint16 *in = reinterpret_cast<const quint16 *>(deep.constScanLine(y));
                uchar *out = outBase + y * outStride;
                if (transfer == Pq || transfer == Hlg) {
                    hdrsoft::showRow(in, out, deep.width(), transfer, map);
                    continue;
                }
                for (int x = 0; x < deep.width(); ++x, in += 4, out += 4) {
                    float rgb[3] = {in[0] / 65535.0f, in[1] / 65535.0f, in[2] / 65535.0f};
                    hdr::toSdr(rgb, transfer, map);
                    out[0] = uchar(std::lround(rgb[0] * 255));
                    out[1] = uchar(std::lround(rgb[1] * 255));
                    out[2] = uchar(std::lround(rgb[2] * 255));
                    out[3] = 255;
                }
            }
        });
        image = sdr;
    }
    if (signal && !deepOut)
        image = image.convertToFormat(QImage::Format_RGBA64);
    if (rotation)
        image = image.transformed(QTransform().rotate(rotation));
    return image;
}

QImage VideoDecoder::convert(const AVFrame *frame, qint64 us, QSize maxSize)
{
    QSize target = m_display;
    if (maxSize.isValid() && (target.width() > maxSize.width() || target.height() > maxSize.height()))
        target = target.scaled(maxSize, Qt::KeepAspectRatio);
    target = target.expandedTo(QSize(2, 2));
    if (us == m_imageUs && target == m_imageSize && !m_image.isNull())
        return m_image;
    if (frame->width <= 0 || frame->height <= 0 || frame->format < 0)
        return m_image;

    // HDR thumbnails and monitor stills get the same tone mapping as the
    // renderers, rather than looking washed out.
    if (frame->color_trc == AVCOL_TRC_SMPTE2084 || frame->color_trc == AVCOL_TRC_ARIB_STD_B67) {
        if (const VideoFramePtr normalized = normalize()) {
            const QImage image = normalized->toImage(target).convertToFormat(QImage::Format_ARGB32);
            if (!image.isNull()) {
                m_image = image;
                m_imageUs = us;
                m_imageSize = target;
            }
        }
        return m_image;
    }
    const QSize scaled = (m_rotation == 90 || m_rotation == 270) ? target.transposed() : target;
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    constexpr AVPixelFormat outFormat = AV_PIX_FMT_BGRA;
#else
    constexpr AVPixelFormat outFormat = AV_PIX_FMT_ARGB;
#endif
    m_sws = sws_getCachedContext(m_sws, frame->width, frame->height, AVPixelFormat(frame->format), scaled.width(),
                                 scaled.height(), outFormat, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_sws)
        return m_image;
    // The file's own matrix and range (swscale assumes BT.601, limited):
    // HD Rec. 709 and full-range sources look as they do elsewhere.
    if (const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(frame->format));
        d && !(d->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL))) {
        const AVPixelFormat f = AVPixelFormat(frame->format);
        const bool full = frame->color_range == AVCOL_RANGE_JPEG || f == AV_PIX_FMT_YUVJ420P || f == AV_PIX_FMT_YUVJ422P
                          || f == AV_PIX_FMT_YUVJ444P || f == AV_PIX_FMT_YUVJ440P || f == AV_PIX_FMT_YUVJ411P;
        int space = SWS_CS_ITU709;
        switch (frame->colorspace) {
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M:
            space = SWS_CS_ITU601;
            break;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            space = SWS_CS_BT2020;
            break;
        case AVCOL_SPC_BT709:
            break;
        default:
            space = frame->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
        }
        const int *coefficients = sws_getCoefficients(space);
        sws_setColorspaceDetails(m_sws, coefficients, full ? 1 : 0, coefficients, 1, 0, 1 << 16, 1 << 16);
    }
    QImage image(scaled, QImage::Format_ARGB32);
    if (image.isNull())
        return m_image;
    uint8_t *planes[4] = {image.bits(), nullptr, nullptr, nullptr};
    int strides[4] = {int(image.bytesPerLine()), 0, 0, 0};
    if (sws_scale(m_sws, frame->data, frame->linesize, 0, frame->height, planes, strides) <= 0)
        return m_image;
    if (m_rotation)
        image = image.transformed(QTransform().rotate(m_rotation));

    m_image = image;
    m_imageUs = us;
    m_imageSize = target;
    return m_image;
}

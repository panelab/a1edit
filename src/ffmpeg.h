#pragma once

// One place for the libav headers and the small helpers every decoder needs.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <QJsonObject>
#include <QStringList>
#include <QByteArrayView>
#include <algorithm>
class QProcess;
#include <QSet>
#include <QString>

namespace ff {

QString errorString(int code);

// Self-describing containers carry stream parameters in their headers, so cap
// avformat_find_stream_info() rather than reading up to 5 MB / 5 s per open.
inline void tuneFastProbe(AVFormatContext *format)
{
    if (!format || !format->iformat || !format->iformat->name)
        return;
    const QByteArrayView name(format->iformat->name);
    if (name.startsWith("mov,") || name.startsWith("matroska") || name == "avi"
        || name == "wav" || name == "flac" || name == "ogg" || name == "mp3" || name == "aiff") {
        format->probesize = std::min<int64_t>(format->probesize > 0 ? format->probesize : 5'000'000, 512 * 1024);
        format->max_analyze_duration = AV_TIME_BASE / 10;
        if (name.startsWith("mov,") || name.startsWith("matroska") || name == "avi")
            format->fps_probe_size = 2;
    } else if (name == "mpegts" || name == "mxf" || name == "flv" || name == "asf" || name == "gif") {
        format->probesize = std::min<int64_t>(format->probesize > 0 ? format->probesize : 5'000'000, 1024 * 1024);
        format->max_analyze_duration = AV_TIME_BASE / 2;
    }
}

// Populates stream parameters for `wanted` (AVMEDIA_TYPE_VIDEO or
// AVMEDIA_TYPE_AUDIO), skipping avformat_find_stream_info() on self-describing
// containers whose headers already provide everything needed, and discarding
// unused streams before probing when probing is required.
// `needContainerStartTime`: true when the caller derives startPts from
// format->start_time (VideoDecoder, AudioDecoder); false when only the target
// stream's own timestamps/sample order matter (conform::make,
// WaveformStore::compute). When `probed` is non-null, sets *probed to whether
// avformat_find_stream_info() was called.
int ensureStreamInfo(AVFormatContext *format, AVMediaType wanted,
                     bool needContainerStartTime = true, bool *probed = nullptr);
quint64 streamInfoProbeCount();
quint64 streamInfoSkipCount();

// libav prints every recoverable glitch in a broken file; only real errors
// are worth the terminal.
void quietLogs();

// Clockwise rotation in degrees (0, 90, 180, 270) from the stream's display
// matrix, which phones use for portrait video.
int displayRotation(const AVStream *stream);
// A still photo's EXIF orientation as a clockwise rotation (0, 90, 180,
// 270): cameras and phones store portrait shots sideways and say so there.
// Mirrored orientations keep their rotation part.
int exifRotation(const QString &path);

// Hardware decoding shares one device context per type across every decoder,
// because creating a CUDA context costs far more than opening a file.
// Returns a new reference or null when the type is unavailable.
AVBufferRef *sharedHardwareDevice(AVHWDeviceType type);
// How a hardware decode on `type` went: the first good frame closes the
// crash guard's "decode" step; several failures in a row drop the shared
// device so a driver reset doesn't poison every later decoder.
void hardwareDecodeResult(AVHWDeviceType type, bool ok);
// At exit: a session that never decoded a hardware frame didn't crash.
void endHardwareGuard();
// Whether `type` can decode this codec and pixel format at all (no GPU
// takes 4:2:2 or 10-bit H.264; only Intel and Apple take 4:2:2 HEVC), so
// such files open in software at once instead of failing over.
bool hardwareCanDecode(AVHWDeviceType type, AVCodecID codec, AVPixelFormat format);

// The hardware types worth trying on this machine, best first. VAAPI is left
// out on NVIDIA, where the VA driver can hang instead of failing.
QList<AVHWDeviceType> preferredHardware();

// Preferences > Media > Enable hardware accelerated ProRes encoding: when
// on and the ffmpeg program offers VideoToolbox's ProRes encoder (Apple
// silicon), ProRes is encoded there instead of in software (prores_ks).
void setProresHardware(bool on);
// Whether the ffmpeg command-line program has `encoder` (checked once).
bool cliHasEncoder(const QString &encoder);
// Answers cliHasEncoder() and the ProRes hardware check (call on a worker).
void warmCapabilities();
// Background transcodes (proxies, ingest) leave room for playback: the
// child runs at a lower priority, and `backgroundThreads()` is what goes
// after -threads (half the cores).
void lowerPriority(QProcess *process);
QStringList backgroundThreads();
// The encoders `ffmpeg -encoders` lists, read once (and kept on disk until
// the ffmpeg program changes). Any thread; the first call may wait for it.
QSet<QString> cliEncoders();
// "path|date|size" of the ffmpeg program, the key its probe results are
// kept under; empty when there is none.
QString cliStamp();
// The DRM render node VA-API opens here ("/dev/dri/renderD129"), for the
// ffmpeg program's -vaapi_device; empty where there is none (or none that
// isn't NVIDIA's).
QByteArray vaapiDevice();
// "-hwaccel <type>" (and its device) for an ffmpeg job that decodes on the
// GPU and filters in memory; empty when hardware decoding is off. ffmpeg
// itself goes back to software for a stream the GPU won't take.
QStringList hwaccelArguments();
// Small JSON caches in the cache folder, valid while `key` matches.
QJsonObject readProbeCache(const QString &name, const QString &key);
void writeProbeCache(const QString &name, const QString &key, QJsonObject values);
// True when ProRes will be encoded in hardware.
bool proresHardwareActive();
// The ProRes encoder arguments for `profile` (proxy, lt, standard, hq,
// 4444, 4444xq), hardware when allowed and available. `pixelFormat` is
// the software encoder's input format; the hardware one swaps it for its own.
// allowHardware false: always prores_ks (VideoToolbox's ProRes can't be
// muxed into MXF by FFmpeg 9).
QStringList proresArguments(const QString &profile, const QString &pixelFormat, bool allowHardware = true);

}

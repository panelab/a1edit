#include "mediainfo.h"

#include "imageseq.h"
#include "rawsdk.h"

#include <algorithm>
#include <atomic>

#include "ffmpeg.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QReadWriteLock>
#include <QScopeGuard>

#include <cmath>
#include <numeric>

// Read for every clip of every frame by the renderers, written by probes
// and Interpret Footage: readers no longer queue behind each other.
static QReadWriteLock sizesMutex;
// Bumped by anything that changes what a probe reports for a file without
// touching it (Interpret Footage, the indeterminate rate, forgetProbes).
static std::atomic<quint64> probeGeneration{1};
static void forgetProbe(const QString &path);
static QHash<QString, QSize> sizes;
static QHash<QString, QString> knownFields; // path -> field order as probed (after Interpret Footage)
static QHash<QString, double> knownRates;   // path -> the file's own frame rate

QSize MediaInfo::knownDisplaySize(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return sizes.value(path);
}

QString MediaInfo::knownFieldOrder(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return knownFields.value(path);
}

static QHash<QString, QPair<int, int>> interpreted; // path -> assumed rate
// Preferences > Media > Indeterminate Media Timebase: the rate for stills,
// image sequences and streams that don't say.
static std::atomic<int> indeterminateNum{30000}, indeterminateDen{1001};

void MediaInfo::setIndeterminateRate(int num, int den)
{
    if (num > 0 && den > 0 && (num != indeterminateNum || den != indeterminateDen)) {
        indeterminateNum = num;
        indeterminateDen = den;
        ++probeGeneration;
    }
}
static QHash<QString, double> ratios;               // path -> assumed / native

void MediaInfo::setInterpretedRate(const QString &path, int num, int den)
{
    QWriteLocker lock(&sizesMutex);
    forgetProbe(path); // only this file probes differently
    if (num <= 0 || den <= 0) {
        interpreted.remove(path);
        ratios.remove(path);
    } else {
        interpreted.insert(path, {num, den});
    }
}

double MediaInfo::knownFps(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return knownRates.value(path, 0.0);
}

double MediaInfo::interpretation(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return ratios.value(path, 1.0);
}

static QHash<QString, double> aspects;     // path -> assumed pixel aspect
static QHash<QString, QString> fieldOrders; // path -> assumed field order

void MediaInfo::setInterpretedAspect(const QString &path, double pixelAspect)
{
    QWriteLocker lock(&sizesMutex);
    forgetProbe(path); // only this file probes differently
    if (pixelAspect > 0)
        aspects.insert(path, pixelAspect);
    else
        aspects.remove(path);
}

void MediaInfo::setInterpretedFieldOrder(const QString &path, const QString &order)
{
    QWriteLocker lock(&sizesMutex);
    forgetProbe(path); // only this file probes differently
    if (order == "none" || order == "upper" || order == "lower")
        fieldOrders.insert(path, order);
    else
        fieldOrders.remove(path);
}

static QHash<QString, QString> alphaModes; // path -> Interpret Footage alpha

void MediaInfo::setInterpretedAlpha(const QString &path, const QString &mode)
{
    QWriteLocker lock(&sizesMutex);
    forgetProbe(path); // only this file probes differently
    if (mode == "ignore" || mode == "invert" || mode == "premultiplied")
        alphaModes.insert(path, mode);
    else
        alphaModes.remove(path);
}

QString MediaInfo::interpretedAlpha(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return alphaModes.value(path);
}

static QString tr(const char *text) { return QCoreApplication::translate("MediaInfo", text); }

QString MediaInfo::summary() const
{
    QStringList parts;
    if (hasVideo)
        parts << (isStill ? QString("%1 × %2").arg(width).arg(height)
                          : QString("%1 × %2 · %3 fps").arg(width).arg(height).arg(fps(), 0, 'f', fps() == int(fps()) ? 0 : 2));
    if (hasVideo && !hdr.isEmpty())
        parts << QString("HDR %1 · %2-bit").arg(hdr).arg(bitDepth);
    if (hasAudio)
        parts << QString("%1 Hz").arg(sampleRate) + (channels == 1 ? " mono" : channels == 2 ? " stereo" : QString(" %1 ch").arg(channels));
    return parts.join(" · ");
}

// The end of every probe: the native rate kept, the size remembered, and
// Interpret Footage's rate applied.
static MediaInfo finishProbe(MediaInfo info)
{
    const QString &path = info.path;
    info.valid = true;
    info.nativeFpsNum = info.fpsNum;
    info.nativeFpsDen = info.fpsDen;
    QWriteLocker lock(&sizesMutex);
    if (info.hasVideo)
        sizes.insert(path, QSize(info.width, info.height));
    knownFields.insert(path, info.fieldOrder);
    if (info.hasVideo && !info.isStill && info.fpsDen > 0)
        knownRates.insert(path, double(info.fpsNum) / info.fpsDen);
    if (const auto rate = interpreted.value(path, {0, 1}); rate.first > 0 && info.hasVideo && !info.isStill) {
        const double ratio = (double(rate.first) / rate.second) / (double(info.fpsNum) / std::max(1, info.fpsDen));
        ratios.insert(path, ratio);
        info.fpsNum = rate.first;
        info.fpsDen = rate.second;
        info.durationUs = qint64(info.durationUs / ratio);
    } else {
        ratios.remove(path);
    }
    return info;
}

QString MediaInfo::timecodeFromSamples(qint64 samples, int sampleRate, double fps)
{
    if (samples < 0 || sampleRate <= 0)
        return {};
    const int nominal = qMax(1, int(std::lround(fps)));
    // Frames at the real rate (a 29.97 clock counts 29.97 frames a second,
    // not 30), so the stamp lines up with a camera's timecode at that rate;
    // 29.97 and 59.94 count drop frame, which keeps step with the wall clock.
    qint64 frames = qint64(std::llround(double(samples) * (fps > 0 ? fps : nominal) / sampleRate));
    const bool drop = std::abs(fps - std::round(fps)) > 0.01 && (nominal == 30 || nominal == 60);
    if (drop) {
        const int d = nominal / 15;
        const qint64 perMinute = qint64(nominal) * 60 - d, perTen = perMinute * 10 + d;
        const qint64 tens = frames / perTen, rest = frames % perTen;
        frames += qint64(9) * d * tens + (rest > d ? d * ((rest - d) / perMinute) : 0);
    }
    const qint64 seconds = frames / nominal;
    return QString("%1:%2:%3").arg(seconds / 3600 % 24, 2, 10, QChar('0')).arg(seconds / 60 % 60, 2, 10, QChar('0'))
               .arg(seconds % 60, 2, 10, QChar('0'))
           + QChar(drop ? ';' : ':') + QString("%1").arg(frames % nominal, 2, 10, QChar('0'));
}

void MediaInfo::forgetProbes()
{
    ++probeGeneration;
}

// Probes are kept per file while its size and modification time and the
// probe generation hold: import, proxies, ingest, thumbnails and the audio
// tools each probed the same file again (a container open and stream scan,
// slow on a network disk). A file that changes is probed afresh; failures
// aren't kept, so a file that turns up later is found.
namespace {
struct KnownProbe {
    qint64 size = -1;
    qint64 modified = 0;
    quint64 generation = 0;
    MediaInfo info;
};
QReadWriteLock knownProbesLock;
QHash<QString, KnownProbe> knownProbes;
}

static void forgetProbe(const QString &path)
{
    QWriteLocker lock(&knownProbesLock);
    knownProbes.remove(path);
}

MediaInfo MediaInfo::probe(const QString &path)
{
    // A pattern has a %d token: anything else skips the regex and a stat.
    if (path.contains(u'%') && imageseq::isPattern(path))
        return probeFile(path);
    const QFileInfo file(path);
    const qint64 size = file.size();
    const qint64 modified = file.lastModified().toMSecsSinceEpoch();
    const quint64 generation = probeGeneration.load();
    {
        QReadLocker lock(&knownProbesLock);
        if (const auto it = knownProbes.constFind(path); it != knownProbes.constEnd() && it->size == size
            && it->modified == modified && it->generation == generation && size >= 0)
            return it->info;
    }
    MediaInfo info = probeFile(path);
    if (info.valid) {
        QWriteLocker lock(&knownProbesLock);
        if (knownProbes.size() > 20000)
            knownProbes.clear();
        knownProbes.insert(path, {size, modified, generation, info});
    }
    return info;
}

MediaInfo MediaInfo::probeFile(const QString &path)
{
    MediaInfo info;
    info.path = path;
    info.name = QFileInfo(path).fileName();

    // An image sequence: the first still says the size and format; the
    // numbers it spans say how long it runs at the indeterminate rate.
    if (path.contains(u'%') && imageseq::isPattern(path)) {
        const std::shared_ptr<const imageseq::Run> run = imageseq::scan(path);
        if (run->files.isEmpty()) {
            info.error = tr("%1 is missing.").arg(path);
            return info;
        }
        MediaInfo first = probe(run->files.first());
        if (!first.valid || !first.hasVideo) {
            info.error = first.error.isEmpty() ? tr("%1 has no picture.").arg(info.name) : first.error;
            return info;
        }
        first.path = path;
        first.name = QFileInfo(run->files.first()).fileName();
        first.isStill = false;
        first.hasAudio = false;
        first.fpsNum = indeterminateNum;
        first.fpsDen = indeterminateDen;
        first.durationUs = qint64(std::llround(run->frames() * 1e6 * first.fpsDen / first.fpsNum));
        imageseq::rememberRate(path, first.fpsNum, first.fpsDen);
        {
            // Interpret Footage's pixel aspect and field order, as for any file.
            QReadLocker lock(&sizesMutex);
            first.pixelAspect = aspects.value(path, first.nativePixelAspect);
            first.fieldOrder = fieldOrders.value(path, first.nativeFieldOrder);
        }
        // A portrait still (EXIF rotation 90/270) already has its width and
        // height swapped by the probe: the stored width is now the height.
        if (const int rotation = ff::exifRotation(run->files.first()); rotation == 90 || rotation == 270)
            first.height = qMax(2, int(first.codedWidth * first.pixelAspect + 0.5));
        else
            first.width = qMax(2, int(first.codedWidth * first.pixelAspect + 0.5));
        return finishProbe(first);
    }

    if (!QFileInfo(path).isFile()) {
        info.error = tr("%1 is missing.").arg(path);
        return info;
    }

    // Camera RAW goes through its vendor's SDK.
    if (const rawsdk::Vendor vendor = rawsdk::vendorFor(path); vendor != rawsdk::None) {
        QString error;
        const std::unique_ptr<rawsdk::Clip> clip = rawsdk::open(path, &error);
        if (!clip) {
            info.error = tr("%1: %2").arg(info.name, error);
            return info;
        }
        const rawsdk::ClipInfo raw = clip->info();
        info.hasVideo = true;
        info.width = info.codedWidth = raw.width;
        info.height = raw.height;
        const double fps = raw.fps > 0 ? raw.fps : 24;
        // Exact rates for the usual NTSC ones (23.976, 29.97, 59.94).
        if (std::abs(fps * 1.001 - std::round(fps * 1.001)) < 0.002 && std::abs(fps - std::round(fps)) > 0.01) {
            info.fpsNum = int(std::round(fps * 1.001)) * 1000;
            info.fpsDen = 1001;
        } else {
            info.fpsNum = int(std::round(fps * 1000));
            info.fpsDen = 1000;
            const int g = std::gcd(info.fpsNum, info.fpsDen);
            info.fpsNum /= g;
            info.fpsDen /= g;
        }
        info.isStill = raw.frames == 1;
        info.durationUs = info.isStill ? -1 : qint64(std::llround(raw.frames * 1e6 / fps));
        info.videoCodec = vendor == rawsdk::Braw ? "braw" : "r3d";
        return finishProbe(info);
    }

    AVFormatContext *format = nullptr;
    int result = avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr);
    if (result < 0) {
        info.error = tr("Can't open %1: %2").arg(info.name, ff::errorString(result));
        return info;
    }
    auto close = qScopeGuard([&] { avformat_close_input(&format); });

    // Self-describing containers (MP4/MOV, MKV/WebM, AVI, WAV, FLAC, OGG, MP3)
    // carry every stream's parameters in their headers: use a short probe first,
    // falling back to a full probe only if a stream still lacks essential info.
    const int64_t defaultProbeSize = format->probesize;
    const int64_t defaultAnalyze = format->max_analyze_duration;
    ff::tuneFastProbe(format);
    const bool fastProbed = format->probesize != defaultProbeSize || format->max_analyze_duration != defaultAnalyze;
    if ((result = avformat_find_stream_info(format, nullptr)) < 0) {
        info.error = tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
        return info;
    }
    if (fastProbed) {
        int v = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (v >= 0 && (format->streams[v]->disposition & AV_DISPOSITION_ATTACHED_PIC))
            v = -1;
        const int a = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        const bool needVideo = v >= 0 && (format->streams[v]->codecpar->width <= 0 || format->streams[v]->codecpar->height <= 0
                                          || format->streams[v]->codecpar->format == AV_PIX_FMT_NONE);
        const bool needAudio = a >= 0 && (format->streams[a]->codecpar->sample_rate <= 0
                                          || format->streams[a]->codecpar->ch_layout.nb_channels <= 0);
        if ((v < 0 && a < 0) || needVideo || needAudio) {
            avformat_close_input(&format);
            if ((result = avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr)) < 0
                || (result = avformat_find_stream_info(format, nullptr)) < 0) {
                info.error = tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
                return info;
            }
        }
    }

    int video = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    // Album art in a song is a picture stream, not video.
    if (video >= 0 && (format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        video = -1;
    const int audio = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (video < 0 && audio < 0) {
        info.error = tr("%1 has no video or audio.").arg(info.name);
        return info;
    }

    if (format->duration != AV_NOPTS_VALUE && format->duration > 0)
        info.durationUs = format->duration;
    // Embedded start timecode: on the video stream, a tmcd track or the file.
    for (unsigned i = 0; i < format->nb_streams && info.startTimecode.isEmpty(); ++i)
        if (const AVDictionaryEntry *tc = av_dict_get(format->streams[i]->metadata, "timecode", nullptr, 0))
            info.startTimecode = QString::fromUtf8(tc->value);
    if (info.startTimecode.isEmpty())
        if (const AVDictionaryEntry *tc = av_dict_get(format->metadata, "timecode", nullptr, 0))
            info.startTimecode = QString::fromUtf8(tc->value);
    // Broadcast WAV: the bext chunk's time reference, in samples since midnight.
    if (info.startTimecode.isEmpty() && audio >= 0)
        if (const AVDictionaryEntry *ref = av_dict_get(format->metadata, "time_reference", nullptr, 0)) {
            const qint64 samples = QByteArray(ref->value).toLongLong();
            if (samples > 0)
                info.startTimecode = timecodeFromSamples(samples, format->streams[audio]->codecpar->sample_rate,
                                                         double(indeterminateNum) / qMax(1, int(indeterminateDen)));
        }

    if (video >= 0) {
        const AVStream *stream = format->streams[video];
        const AVCodecParameters *par = stream->codecpar;
        if (par->width <= 0 || par->height <= 0) {
            info.error = tr("%1 has a video stream without a size.").arg(info.name);
            return info;
        }
        info.hasVideo = true;
        info.videoCodec = QString::fromUtf8(avcodec_get_name(par->codec_id));

        const AVRational sar = av_guess_sample_aspect_ratio(format, const_cast<AVStream *>(stream), nullptr);
        if (sar.num > 0 && sar.den > 0)
            info.nativePixelAspect = double(sar.num) / sar.den;
        info.pixelAspect = info.nativePixelAspect;
        info.codedWidth = par->width;
        switch (par->field_order) {
        case AV_FIELD_TT:
        case AV_FIELD_TB:
            info.nativeFieldOrder = "upper";
            break;
        case AV_FIELD_BB:
        case AV_FIELD_BT:
            info.nativeFieldOrder = "lower";
            break;
        default:
            info.nativeFieldOrder = "none";
        }
        info.fieldOrder = info.nativeFieldOrder;
        {
            // Interpret Footage overrides what the file says.
            QReadLocker lock(&sizesMutex);
            info.pixelAspect = aspects.value(path, info.nativePixelAspect);
            info.fieldOrder = fieldOrders.value(path, info.nativeFieldOrder);
        }
        info.width = qMax(2, int(par->width * info.pixelAspect + 0.5));
        info.height = par->height;
        if (const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(AVPixelFormat(par->format))) {
            info.bitDepth = descriptor->comp[0].depth;
            info.hasAlpha = (descriptor->flags & AV_PIX_FMT_FLAG_ALPHA) != 0;
        }
        info.hdr = par->color_trc == AVCOL_TRC_SMPTE2084 ? QStringLiteral("PQ")
                 : par->color_trc == AVCOL_TRC_ARIB_STD_B67 ? QStringLiteral("HLG") : QString();
        const QString demuxer = QString::fromUtf8(format->iformat->name);
        info.isStill = demuxer.startsWith("image2") || demuxer.endsWith("_pipe") || demuxer == "ico" || stream->nb_frames == 1;
        if (!info.isStill) {
            // The container's own sample index (MP4, MOV, MKV with cues):
            // no packets are read.
            AVStream *indexed = format->streams[video];
            const int entries = avformat_index_get_entries_count(indexed);
            int64_t last = AV_NOPTS_VALUE, widest = 0;
            for (int i = 0; i < entries; ++i) {
                const AVIndexEntry *entry = avformat_index_get_entry(indexed, i);
                if (!entry || !(entry->flags & AVINDEX_KEYFRAME) || entry->timestamp == AV_NOPTS_VALUE)
                    continue;
                if (last != AV_NOPTS_VALUE)
                    widest = std::max<int64_t>(widest, entry->timestamp - last);
                last = entry->timestamp;
            }
            // From the last keyframe to the end counts too (one keyframe at
            // the start of a long recording is the worst case).
            if (last != AV_NOPTS_VALUE && indexed->duration != AV_NOPTS_VALUE && indexed->duration > 0)
                widest = std::max<int64_t>(widest, indexed->start_time != AV_NOPTS_VALUE ? indexed->start_time + indexed->duration - last
                                                                                         : indexed->duration - last);
            if (entries > 1 && widest > 0)
                info.keyframeGapSec = widest * av_q2d(indexed->time_base);
        }
        // Photos say their orientation in EXIF rather than a display matrix.
        int rotation = ff::displayRotation(stream);
        if (rotation == 0 && info.isStill)
            rotation = ff::exifRotation(path);
        if (rotation == 90 || rotation == 270)
            std::swap(info.width, info.height);

        const AVRational rate = av_guess_frame_rate(format, const_cast<AVStream *>(stream), nullptr);
        // High-frame-rate clips (480/960 fps slow motion with no playback
        // rate atom) keep their real rate; only nonsense rates (a broken
        // time base) fall back to the default.
        if (!info.isStill && rate.num > 0 && rate.den > 0 && av_q2d(rate) <= 1000) {
            info.fpsNum = rate.num;
            info.fpsDen = rate.den;
        } else {
            info.fpsNum = indeterminateNum;
            info.fpsDen = indeterminateDen;
        }
        if (info.durationUs <= 0 && stream->duration != AV_NOPTS_VALUE)
            info.durationUs = av_rescale_q(stream->duration, stream->time_base, AV_TIME_BASE_Q);
        // A last frame written a little short (FFmpeg 7.1 and later's MP4s:
        // four 30 fps frames as 0.133008 s) floored to one frame fewer,
        // and the clip lost its last picture. Under a frame short of the
        // stream's own count is that count; with none, a hair short of a
        // whole frame is the whole frame.
        if (!info.isStill && info.durationUs > 0 && rate.num > 0 && rate.den > 0 && av_q2d(rate) <= 1000) {
            const double frame = 1e6 * rate.den / rate.num, frames = info.durationUs / frame;
            const double whole = stream->nb_frames > 0 ? double(stream->nb_frames) : std::ceil(frames);
            if (whole > frames && whole - frames < (stream->nb_frames > 0 ? 1.0 : 0.05))
                info.durationUs = qint64(std::ceil(whole * frame));
        }
    }

    if (audio >= 0) {
        const AVStream *stream = format->streams[audio];
        info.hasAudio = true;
        info.sampleRate = stream->codecpar->sample_rate;
        info.channels = stream->codecpar->ch_layout.nb_channels;
        info.audioCodec = QString::fromUtf8(avcodec_get_name(stream->codecpar->codec_id));
        if (info.durationUs <= 0 && stream->duration != AV_NOPTS_VALUE)
            info.durationUs = av_rescale_q(stream->duration, stream->time_base, AV_TIME_BASE_Q);
    }

    if (info.isStill) {
        info.durationUs = -1;
        info.hasAudio = false;
    } else if (info.durationUs <= 0) {
        info.error = tr("%1 has no readable duration.").arg(info.name);
        return info;
    }

    return finishProbe(info);
}

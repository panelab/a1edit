#include "mediainfo.h"

#include "colorlut.h"
#include "compositor.h"
#include "imageload.h"
#include "imageseq.h"
#include "parallel.h"
#include "rawsdk.h"

#include <algorithm>
#include <atomic>

#include "ffmpeg.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonDocument>
#include <QMutex>
#include <QReadWriteLock>
#include <QSaveFile>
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
static QHash<QString, bool> knownOpaques;   // path -> probed video guaranteed opaque (no alpha)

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

bool MediaInfo::knownOpaque(const QString &path)
{
    QReadLocker lock(&sizesMutex);
    return knownOpaques.value(path, false);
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
    knownOpaques.remove(path);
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

// The end of every probe (and every cache hit): starts from native values,
// applies Interpret Footage's aspect, field order and frame rate overrides,
// and updates the global lookup tables used by decoders and renderers.
static MediaInfo finishProbe(MediaInfo info)
{
    const QString &path = info.path;
    info.valid = true;
    if (info.nativeDurationUs == 0)
        info.nativeDurationUs = info.durationUs;
    if (info.nativeFpsNum <= 0) {
        info.nativeFpsNum = info.fpsNum;
        info.nativeFpsDen = info.fpsDen;
    }
    if (info.nativePixelAspect <= 0)
        info.nativePixelAspect = info.pixelAspect > 0 ? info.pixelAspect : 1.0;
    if (info.nativeFieldOrder.isEmpty())
        info.nativeFieldOrder = info.fieldOrder.isEmpty() ? QStringLiteral("none") : info.fieldOrder;

    QWriteLocker lock(&sizesMutex);
    // Apply Interpret Footage pixel aspect & field order on top of native info.
    info.pixelAspect = aspects.value(path, info.nativePixelAspect);
    info.fieldOrder = fieldOrders.value(path, info.nativeFieldOrder);
    if (info.hasVideo && info.codedWidth > 0) {
        if (info.rotation == 90 || info.rotation == 270)
            info.height = qMax(2, int(info.codedWidth * info.pixelAspect + 0.5));
        else
            info.width = qMax(2, int(info.codedWidth * info.pixelAspect + 0.5));
    }
    if (info.hasVideo)
        sizes.insert(path, QSize(info.width, info.height));
    knownFields.insert(path, info.fieldOrder);
    bool opaque = false;
    if (info.hasVideo && !info.hasAlpha && alphaModes.value(path) != QLatin1String("invert")) {
        const QString suffix = QFileInfo(path).suffix().toLower();
        const QString codec = info.videoCodec.toLower();
        const bool alphaCapable =
            suffix == QLatin1String("png") || suffix == QLatin1String("gif") || suffix == QLatin1String("webp")
            || suffix == QLatin1String("tif") || suffix == QLatin1String("tiff") || suffix == QLatin1String("exr")
            || suffix == QLatin1String("tga") || suffix == QLatin1String("svg") || suffix == QLatin1String("psd")
            || suffix == QLatin1String("ico") || suffix == QLatin1String("apng") || suffix == QLatin1String("avif")
            || suffix == QLatin1String("heif") || suffix == QLatin1String("heic")
            || codec == QLatin1String("png") || codec == QLatin1String("qtrle") || codec == QLatin1String("gif")
            || codec == QLatin1String("webp") || codec == QLatin1String("tiff") || codec == QLatin1String("exr")
            || (path.contains(u'%') && imageseq::isPattern(path));
        opaque = !alphaCapable;
    }
    knownOpaques.insert(path, opaque);
    if (info.hasVideo && !info.isStill && info.nativeFpsDen > 0)
        knownRates.insert(path, double(info.nativeFpsNum) / info.nativeFpsDen);
    if (const auto rate = interpreted.value(path, {0, 1}); rate.first > 0 && info.hasVideo && !info.isStill) {
        const double ratio = (double(rate.first) / rate.second) / (double(info.nativeFpsNum) / std::max(1, info.nativeFpsDen));
        ratios.insert(path, ratio);
        info.fpsNum = rate.first;
        info.fpsDen = rate.second;
        info.durationUs = qint64(info.nativeDurationUs / ratio);
    } else {
        info.fpsNum = info.nativeFpsNum;
        info.fpsDen = info.nativeFpsDen;
        info.durationUs = info.nativeDurationUs;
        ratios.remove(path);
    }
    return info;
}

QJsonObject MediaInfo::toJson() const
{
    const double natAspect = nativePixelAspect > 0 ? nativePixelAspect : (pixelAspect > 0 ? pixelAspect : 1.0);
    int natWidth = width;
    int natHeight = height;
    if (hasVideo && codedWidth > 0) {
        if (rotation == 90 || rotation == 270)
            natHeight = qMax(2, int(codedWidth * natAspect + 0.5));
        else
            natWidth = qMax(2, int(codedWidth * natAspect + 0.5));
    }
    QJsonObject o{
        {"durationUs", double(nativeDurationUs != 0 ? nativeDurationUs : durationUs)},
        {"hasVideo", hasVideo},
        {"isStill", isStill},
        {"width", natWidth},
        {"height", natHeight},
        {"codedWidth", codedWidth},
        {"fpsNum", nativeFpsNum > 0 ? nativeFpsNum : fpsNum},
        {"fpsDen", nativeFpsNum > 0 ? nativeFpsDen : fpsDen},
        {"hasAudio", hasAudio},
        {"sampleRate", sampleRate},
        {"channels", channels},
        {"pixelAspect", natAspect},
        {"fieldOrder", nativeFieldOrder.isEmpty() ? fieldOrder : nativeFieldOrder},
        {"bitDepth", bitDepth},
        {"hasAlpha", hasAlpha},
        {"rotation", rotation},
    };
    if (!videoCodec.isEmpty())
        o.insert("videoCodec", videoCodec);
    if (!audioCodec.isEmpty())
        o.insert("audioCodec", audioCodec);
    if (keyframeGapSec > 0)
        o.insert("keyframeGapSec", keyframeGapSec);
    if (!startTimecode.isEmpty())
        o.insert("startTimecode", startTimecode);
    if (!hdr.isEmpty())
        o.insert("hdr", hdr);
    if (fileSize >= 0) {
        o.insert("size", double(fileSize));
        o.insert("mtime", double(fileModifiedMs));
    }
    return o;
}

MediaInfo MediaInfo::fromJson(const QJsonObject &json, const QString &path)
{
    MediaInfo info;
    if (json.isEmpty())
        return info;
    info.path = path;
    info.name = path.isEmpty() ? QString() : QFileInfo(path).fileName();
    info.hasVideo = json.value("hasVideo").toBool();
    info.hasAudio = json.value("hasAudio").toBool();
    if (!info.hasVideo && !info.hasAudio)
        return info;
    info.isStill = json.value("isStill").toBool();
    info.durationUs = qint64(json.value("durationUs").toDouble(info.isStill ? -1 : 0));
    info.nativeDurationUs = info.durationUs;
    if (!info.isStill && info.durationUs <= 0)
        return info;
    info.width = json.value("width").toInt();
    info.height = json.value("height").toInt();
    if (info.hasVideo && (info.width <= 0 || info.height <= 0))
        return info;
    info.codedWidth = json.value("codedWidth").toInt(info.width);
    info.fpsNum = qMax(1, json.value("fpsNum").toInt(30));
    info.fpsDen = qMax(1, json.value("fpsDen").toInt(1));
    info.nativeFpsNum = info.fpsNum;
    info.nativeFpsDen = info.fpsDen;
    info.videoCodec = json.value("videoCodec").toString();
    info.keyframeGapSec = qMax(0.0, json.value("keyframeGapSec").toDouble());
    info.startTimecode = json.value("startTimecode").toString();
    info.sampleRate = json.value("sampleRate").toInt();
    info.channels = json.value("channels").toInt();
    info.audioCodec = json.value("audioCodec").toString();
    info.nativePixelAspect = json.value("pixelAspect").toDouble(1.0);
    if (info.nativePixelAspect <= 0)
        info.nativePixelAspect = 1.0;
    info.pixelAspect = info.nativePixelAspect;
    info.nativeFieldOrder = json.value("fieldOrder").toString(QStringLiteral("none"));
    info.fieldOrder = info.nativeFieldOrder;
    info.bitDepth = qMax(8, json.value("bitDepth").toInt(8));
    info.hasAlpha = json.value("hasAlpha").toBool();
    info.hdr = json.value("hdr").toString();
    info.rotation = json.value("rotation").toInt();
    if (json.contains("size"))
        info.fileSize = qint64(json.value("size").toDouble(-1));
    if (json.contains("mtime"))
        info.fileModifiedMs = qint64(json.value("mtime").toDouble(0));
    info.valid = true;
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
    QWriteLocker lock(&sizesMutex);
    knownOpaques.clear();
}

// Probes are kept per file while its size and modification time and the
// probe generation hold, AND persisted in the media cache folder so reopening
// any project after restarting A1Edit resolves unchanged files with a single
// stat() instead of re-opening them with FFmpeg. Failures aren't kept, so a
// file that turns up later is found.
namespace {
constexpr int kProbeCacheVersion = 2;
constexpr int kMaxDiskProbeEntries = 10000;

struct KnownProbe {
    qint64 size = -1;
    qint64 modified = 0;
    quint64 generation = 0;
    MediaInfo nativeInfo; // stored before Interpret Footage overrides
};
QReadWriteLock knownProbesLock;
QHash<QString, KnownProbe> knownProbes;
QString loadedDiskCacheDir;
std::atomic<bool> diskCacheDirty{false};
std::atomic<bool> diskCacheSaveQueued{false};

QString diskProbeCachePath()
{
    if (qEnvironmentVariableIntValue("A1EDIT_NO_PROBE_CACHE") != 0)
        return {};
    const QString dir = Compositor::cacheDirectoryPath();
    return dir.isEmpty() ? QString() : dir + QStringLiteral("/media-probes.json");
}

void ensureDiskProbeCacheLoaded()
{
    const QString path = diskProbeCachePath();
    if (path.isEmpty())
        return;
    {
        QReadLocker lock(&knownProbesLock);
        if (loadedDiskCacheDir == path)
            return;
    }
    QFile file(path);
    QHash<QString, KnownProbe> loaded;
    if (file.open(QIODevice::ReadOnly) && file.size() <= 32 * 1024 * 1024) {
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        if (root.value("version").toInt() == kProbeCacheVersion) {
            const quint64 gen = probeGeneration.load();
            const QJsonObject entries = root.value("entries").toObject();
            loaded.reserve(entries.size());
            for (auto it = entries.begin(); it != entries.end(); ++it) {
                const QJsonObject obj = it.value().toObject();
                const qint64 sz = qint64(obj.value("size").toDouble(-1));
                const qint64 mt = qint64(obj.value("mtime").toDouble(0));
                if (sz < 0)
                    continue;
                MediaInfo info = MediaInfo::fromJson(obj.value("info").toObject(), it.key());
                if (!info.valid)
                    continue;
                info.fileSize = sz;
                info.fileModifiedMs = mt;
                loaded.insert(it.key(), {sz, mt, gen, std::move(info)});
            }
        }
    }
    QWriteLocker lock(&knownProbesLock);
    if (loadedDiskCacheDir == path)
        return;
    loadedDiskCacheDir = path;
    for (auto it = loaded.begin(); it != loaded.end(); ++it)
        if (!knownProbes.contains(it.key()))
            knownProbes.insert(it.key(), std::move(it.value()));
}

void scheduleDiskProbeCacheSave()
{
    if (diskProbeCachePath().isEmpty() || shuttingDown())
        return;
    diskCacheDirty.store(true, std::memory_order_release);
    bool expected = false;
    if (!diskCacheSaveQueued.compare_exchange_strong(expected, true))
        return;
    backgroundPool()->start([] {
        becomeBackgroundThread();
        // Brief coalesce so batch probes write once instead of per file.
        for (int i = 0; i < 10 && !shuttingDown(); ++i)
            QThread::msleep(30);
        diskCacheSaveQueued.store(false, std::memory_order_release);
        MediaInfo::saveProbeCache();
    });
}

struct ProbeInterrupt {
    const std::atomic<bool> *cancel = nullptr;
    QElapsedTimer clock;
    qint64 timeoutMs = 10'000;
    std::atomic<bool> abortedByCancel{false};
    std::atomic<bool> abortedByTimeout{false};
};

int probeInterruptCb(void *opaque)
{
    auto *guard = static_cast<ProbeInterrupt *>(opaque);
    if (!guard)
        return 0;
    if ((guard->cancel && guard->cancel->load(std::memory_order_relaxed)) || shuttingDown()) {
        guard->abortedByCancel.store(true, std::memory_order_relaxed);
        return 1;
    }
    if (guard->timeoutMs > 0 && guard->clock.elapsed() >= guard->timeoutMs) {
        guard->abortedByTimeout.store(true, std::memory_order_relaxed);
        return 1;
    }
    return 0;
}

qint64 probeTimeoutMs()
{
    const int env = qEnvironmentVariableIntValue("A1EDIT_PROBE_TIMEOUT_MS");
    return env > 0 ? qint64(env) : 10'000;
}

// Fast-path still image header probe using QImageReader (avoids FFmpeg open
// and full image decode for standard 8-bit single-frame PNG/JPEG/BMP/WebP).
bool probeStillFast(const QString &path, MediaInfo *out)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QLatin1String("png") && suffix != QLatin1String("jpg") && suffix != QLatin1String("jpeg")
        && suffix != QLatin1String("bmp") && suffix != QLatin1String("webp"))
        return false;
    if (suffix == QLatin1String("webp") && imageload::isAnimatedWebp(path))
        return false;
    QImageReader reader(path);
    if (!reader.canRead())
        return false;
    if (reader.supportsAnimation() && reader.imageCount() != 1)
        return false;
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0)
        return false;
    const QImage::Format fmt = reader.imageFormat();
    bool hasAlpha = false;
    switch (fmt) {
    case QImage::Format_RGB32:
    case QImage::Format_RGB888:
    case QImage::Format_BGR888:
    case QImage::Format_RGBX8888:
    case QImage::Format_Grayscale8:
        hasAlpha = false;
        break;
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
        hasAlpha = true;
        break;
    default:
        // 16-bit, float, indexed (may carry tRNS alpha), or unknown: let FFmpeg decide.
        return false;
    }
    int rotation = 0;
    switch (int(reader.transformation())) {
    case QImageIOHandler::TransformationRotate180:
        rotation = 180;
        break;
    case QImageIOHandler::TransformationRotate90:
    case QImageIOHandler::TransformationMirrorAndRotate90:
        rotation = 90;
        break;
    case QImageIOHandler::TransformationRotate270:
    case QImageIOHandler::TransformationFlipAndRotate90:
        rotation = 270;
        break;
    default:
        break;
    }
    out->hasVideo = true;
    out->isStill = true;
    out->hasAudio = false;
    out->durationUs = -1;
    out->codedWidth = size.width();
    out->width = size.width();
    out->height = size.height();
    out->rotation = rotation;
    if (rotation == 90 || rotation == 270)
        std::swap(out->width, out->height);
    out->fpsNum = indeterminateNum.load();
    out->fpsDen = indeterminateDen.load();
    out->nativeFpsNum = out->fpsNum;
    out->nativeFpsDen = out->fpsDen;
    out->bitDepth = 8;
    out->hasAlpha = hasAlpha;
    out->videoCodec = (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")) ? QStringLiteral("mjpeg") : suffix;
    return true;
}

bool isSelfDescribingContainer(const AVFormatContext *format)
{
    if (!format || !format->iformat || !format->iformat->name)
        return false;
    const QByteArrayView name(format->iformat->name);
    return name.startsWith("mov,") || name.startsWith("matroska") || name == "avi"
           || name == "wav" || name == "flac" || name == "ogg" || name == "mp3" || name == "aiff";
}

// Checks whether avformat_open_input() already populated every stream field
// MediaInfo needs (common for MP4/MOV/WAV/FLAC), avoiding avformat_find_stream_info().
bool headersComplete(AVFormatContext *format)
{
    if (!isSelfDescribingContainer(format) || format->nb_streams == 0)
        return false;
    int v = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (v >= 0 && (format->streams[v]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        v = -1;
    const int a = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (v < 0 && a < 0)
        return false;
    const bool hasContainerDur = format->duration != AV_NOPTS_VALUE && format->duration > 0;
    if (v >= 0) {
        const AVStream *s = format->streams[v];
        const AVCodecParameters *par = s->codecpar;
        if (!par || par->codec_id == AV_CODEC_ID_NONE || par->width <= 0 || par->height <= 0
            || par->format == AV_PIX_FMT_NONE)
            return false;
        const bool hasDur = hasContainerDur || (s->duration != AV_NOPTS_VALUE && s->duration > 0);
        const AVRational rate = av_guess_frame_rate(format, const_cast<AVStream *>(s), nullptr);
        if (!hasDur || rate.num <= 0 || rate.den <= 0)
            return false;
    }
    if (a >= 0) {
        const AVStream *s = format->streams[a];
        const AVCodecParameters *par = s->codecpar;
        if (!par || par->codec_id == AV_CODEC_ID_NONE || par->sample_rate <= 0
            || par->ch_layout.nb_channels <= 0)
            return false;
        const bool hasDur = hasContainerDur || (s->duration != AV_NOPTS_VALUE && s->duration > 0);
        if (!hasDur)
            return false;
    }
    return true;
}
}

static void forgetProbe(const QString &path)
{
    QWriteLocker lock(&knownProbesLock);
    knownProbes.remove(path);
}

void MediaInfo::seedProbe(const QString &path, const QJsonObject &meta)
{
    if (path.isEmpty() || meta.isEmpty() || (path.contains(u'%') && imageseq::isPattern(path)))
        return;
    const qint64 expectedSize = qint64(meta.value("size").toDouble(-1));
    const qint64 expectedMtime = qint64(meta.value("mtime").toDouble(0));
    if (expectedSize < 0)
        return;
    MediaInfo info = MediaInfo::fromJson(meta, path);
    if (!info.valid)
        return;
    info.fileSize = expectedSize;
    info.fileModifiedMs = expectedMtime;
    const quint64 gen = probeGeneration.load();
    QWriteLocker lock(&knownProbesLock);
    if (const auto it = knownProbes.constFind(path); it != knownProbes.constEnd()
        && it->size == expectedSize && it->modified == expectedMtime && it->generation == gen)
        return;
    if (knownProbes.size() > 20000)
        knownProbes.clear();
    knownProbes.insert(path, {expectedSize, expectedMtime, gen, std::move(info)});
}

void MediaInfo::saveProbeCache()
{
    colorpipe::saveLogTransferCache();
    const QString path = diskProbeCachePath();
    if (path.isEmpty() || !diskCacheDirty.exchange(false, std::memory_order_acq_rel))
        return;
    QJsonObject entries;
    {
        QReadLocker lock(&knownProbesLock);
        int written = 0;
        for (auto it = knownProbes.cbegin(); it != knownProbes.cend() && written < kMaxDiskProbeEntries; ++it) {
            if (!it->nativeInfo.valid || it->size < 0)
                continue;
            entries.insert(it.key(), QJsonObject{
                {"size", double(it->size)},
                {"mtime", double(it->modified)},
                {"info", it->nativeInfo.toJson()},
            });
            ++written;
        }
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{"version", kProbeCacheVersion}, {"entries", entries}})
                   .toJson(QJsonDocument::Compact));
    file.commit();
}

MediaInfo MediaInfo::probe(const QString &path, const std::atomic<bool> *cancel)
{
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        MediaInfo cancelled;
        cancelled.path = path;
        cancelled.name = QFileInfo(path).fileName();
        cancelled.error = tr("Cancelled.");
        return cancelled;
    }
    // A pattern has a %d token: anything else skips the regex and a stat.
    if (path.contains(u'%') && imageseq::isPattern(path))
        return probeFile(path, cancel);
    ensureDiskProbeCacheLoaded();
    const QFileInfo file(path);
    if (!file.isFile()) {
        MediaInfo missing;
        missing.path = path;
        missing.name = file.fileName();
        missing.error = tr("%1 is missing.").arg(path);
        return missing;
    }
    const qint64 size = file.size();
    const qint64 modified = file.lastModified().toMSecsSinceEpoch();
    const quint64 generation = probeGeneration.load();
    {
        QReadLocker lock(&knownProbesLock);
        if (const auto it = knownProbes.constFind(path); it != knownProbes.constEnd() && it->size == size
            && it->modified == modified && it->generation == generation && size >= 0) {
            MediaInfo hit = it->nativeInfo;
            lock.unlock();
            return finishProbe(std::move(hit));
        }
    }
    MediaInfo native = probeFile(path, cancel);
    if (native.valid) {
        native.fileSize = size;
        native.fileModifiedMs = modified;
        {
            QWriteLocker lock(&knownProbesLock);
            if (knownProbes.size() > 20000)
                knownProbes.clear();
            knownProbes.insert(path, {size, modified, generation, native});
        }
        scheduleDiskProbeCacheSave();
        return finishProbe(std::move(native));
    }
    return native;
}

MediaInfo MediaInfo::probeFile(const QString &path, const std::atomic<bool> *cancel)
{
    MediaInfo info;
    info.path = path;
    info.name = QFileInfo(path).fileName();

    if (cancel && cancel->load(std::memory_order_relaxed)) {
        info.error = tr("Cancelled.");
        return info;
    }

    // An image sequence: the first still says the size and format; the
    // numbers it spans say how long it runs at the indeterminate rate.
    if (path.contains(u'%') && imageseq::isPattern(path)) {
        const std::shared_ptr<const imageseq::Run> run = imageseq::scan(path);
        if (run->files.isEmpty()) {
            info.error = tr("%1 is missing.").arg(path);
            return info;
        }
        MediaInfo first = probe(run->files.first(), cancel);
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
        first.nativeFpsNum = first.fpsNum;
        first.nativeFpsDen = first.fpsDen;
        first.durationUs = qint64(std::llround(run->frames() * 1e6 * first.fpsDen / first.fpsNum));
        first.nativeDurationUs = first.durationUs;
        imageseq::rememberRate(path, first.fpsNum, first.fpsDen);
        return finishProbe(first);
    }

    if (!QFileInfo(path).isFile()) {
        info.error = tr("%1 is missing.").arg(path);
        return info;
    }

    // Native probe for formats where SVG / macOS ImageIO / animated WebP
    // should run before FFmpeg (avoids dropped HEIC/AVIF auxv alpha and
    // FFmpeg webp ANIM failures).
    if (imageload::preferNative(path) && imageload::probeNative(path, &info)) {
        info.fpsNum = indeterminateNum.load();
        info.fpsDen = indeterminateDen.load();
        info.nativeFpsNum = info.fpsNum;
        info.nativeFpsDen = info.fpsDen;
        info.valid = true;
        return info;
    }

    // Fast path for standard 8-bit still images (header read only, no FFmpeg decode).
    if (probeStillFast(path, &info)) {
        info.valid = true;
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
        info.nativeFpsNum = info.fpsNum;
        info.nativeFpsDen = info.fpsDen;
        info.isStill = raw.frames == 1;
        info.durationUs = info.isStill ? -1 : qint64(std::llround(raw.frames * 1e6 / fps));
        info.videoCodec = vendor == rawsdk::Braw ? "braw" : "r3d";
        info.valid = true;
        return info;
    }

    ProbeInterrupt guard;
    guard.cancel = cancel;
    guard.timeoutMs = probeTimeoutMs();
    guard.clock.start();

    auto openWithGuard = [&](AVFormatContext **outFormat) -> int {
        *outFormat = avformat_alloc_context();
        if (!*outFormat)
            return AVERROR(ENOMEM);
        (*outFormat)->interrupt_callback.callback = probeInterruptCb;
        (*outFormat)->interrupt_callback.opaque = &guard;
        return avformat_open_input(outFormat, path.toUtf8().constData(), nullptr, nullptr);
    };

    auto tryNativeFallback = [&]() -> bool {
        if (guard.abortedByCancel.load() || guard.abortedByTimeout.load())
            return false;
        MediaInfo nativeInfo;
        nativeInfo.path = info.path;
        nativeInfo.name = info.name;
        if (!imageload::probeNative(path, &nativeInfo))
            return false;
        nativeInfo.fpsNum = indeterminateNum.load();
        nativeInfo.fpsDen = indeterminateDen.load();
        nativeInfo.nativeFpsNum = nativeInfo.fpsNum;
        nativeInfo.nativeFpsDen = nativeInfo.fpsDen;
        nativeInfo.valid = true;
        info = std::move(nativeInfo);
        return true;
    };

    AVFormatContext *format = nullptr;
    int result = openWithGuard(&format);
    if (result < 0) {
        if (tryNativeFallback())
            return info;
        info.error = guard.abortedByCancel.load() ? tr("Cancelled.")
                   : guard.abortedByTimeout.load() ? tr("Timed out reading %1.").arg(info.name)
                   : tr("Can't open %1: %2").arg(info.name, ff::errorString(result));
        return info;
    }
    auto close = qScopeGuard([&] { avformat_close_input(&format); });

    // If avformat_open_input() already gave us complete stream headers (e.g.
    // MP4/MOV/WAV/FLAC), skip avformat_find_stream_info() completely.
    if (!headersComplete(format)) {
        // Discard subtitle/data/attachment streams so FFmpeg doesn't decode them.
        int bestV = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (bestV >= 0 && (format->streams[bestV]->disposition & AV_DISPOSITION_ATTACHED_PIC))
            bestV = -1;
        const int bestA = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (bestV >= 0 || bestA >= 0) {
            for (unsigned i = 0; i < format->nb_streams; ++i)
                if (int(i) != bestV && int(i) != bestA)
                    format->streams[i]->discard = AVDISCARD_ALL;
        }
        const int64_t defaultProbeSize = format->probesize;
        const int64_t defaultAnalyze = format->max_analyze_duration;
        ff::tuneFastProbe(format);
        const bool fastProbed = format->probesize != defaultProbeSize || format->max_analyze_duration != defaultAnalyze;
        if ((result = avformat_find_stream_info(format, nullptr)) < 0) {
            if (tryNativeFallback())
                return info;
            info.error = guard.abortedByCancel.load() ? tr("Cancelled.")
                       : guard.abortedByTimeout.load() ? tr("Timed out reading %1.").arg(info.name)
                       : tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
            return info;
        }
        if (fastProbed && !guard.abortedByCancel.load() && !guard.abortedByTimeout.load()) {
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
                if ((result = openWithGuard(&format)) < 0) {
                    info.error = guard.abortedByCancel.load() ? tr("Cancelled.")
                               : guard.abortedByTimeout.load() ? tr("Timed out reading %1.").arg(info.name)
                               : tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
                    return info;
                }
                // Cap retry so huge/corrupt streams still remain bounded.
                format->probesize = std::min<int64_t>(format->probesize > 0 ? format->probesize : 5'000'000, 2 * 1024 * 1024);
                format->max_analyze_duration = AV_TIME_BASE;
                if ((result = avformat_find_stream_info(format, nullptr)) < 0) {
                    info.error = guard.abortedByCancel.load() ? tr("Cancelled.")
                               : guard.abortedByTimeout.load() ? tr("Timed out reading %1.").arg(info.name)
                               : tr("Can't read %1: %2").arg(info.name, ff::errorString(result));
                    return info;
                }
            }
        }
    }

    int video = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    // Album art in a song is a picture stream, not video.
    if (video >= 0 && (format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        video = -1;
    const int audio = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (video < 0 && audio < 0) {
        if (tryNativeFallback())
            return info;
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
        info.width = qMax(2, int(par->width * info.nativePixelAspect + 0.5));
        info.height = par->height;
        if (const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(AVPixelFormat(par->format))) {
            info.bitDepth = descriptor->comp[0].depth;
            info.hasAlpha = (descriptor->flags & (AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL)) != 0;
        } else {
            info.hasAlpha = true;
        }
        if (!info.hasAlpha) {
            if (const AVDictionaryEntry *alphaTag = av_dict_get(stream->metadata, "alpha_mode", nullptr, 0);
                alphaTag && alphaTag->value && QByteArrayView(alphaTag->value) == "1")
                info.hasAlpha = true;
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
        info.rotation = rotation;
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
        info.nativeFpsNum = info.fpsNum;
        info.nativeFpsDen = info.fpsDen;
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
        if (tryNativeFallback())
            return info;
        info.error = tr("%1 has no readable duration.").arg(info.name);
        return info;
    }

    info.valid = true;
    return info;
}

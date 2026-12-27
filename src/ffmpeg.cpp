#include "ffmpeg.h"
#include <chrono>
#include <thread>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <unistd.h>
#endif
#include <QThread>
#include <memory>
#include <QSysInfo>
#include <QElapsedTimer>
#include "gpuinfo.h"
#include "gpuguard.h"
#include <QStandardPaths>
#include <QSet>
#include <QSaveFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDir>
#include <QDateTime>
#include "settings.h"
#include "apppaths.h"

#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>
#include <QHash>
#include <QMutex>
#include <QProcess>
#include <atomic>
#include <cmath>

namespace ff {

QString errorString(int code)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof buffer);
    return QString::fromUtf8(buffer);
}

void quietLogs()
{
    av_log_set_level(qEnvironmentVariableIsSet("A1EDIT_FFMPEG_DEBUG") ? AV_LOG_INFO : AV_LOG_FATAL);
}

namespace {
std::atomic<quint64> g_streamInfoProbes{0};
std::atomic<quint64> g_streamInfoSkips{0};

bool isAvStream(const AVStream *st)
{
    if (!st || !st->codecpar)
        return false;
    const AVMediaType type = st->codecpar->codec_type;
    if (type == AVMEDIA_TYPE_AUDIO)
        return true;
    if (type == AVMEDIA_TYPE_VIDEO)
        return (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0;
    return false;
}

// Uncompressed PCM codec IDs uniquely determine their decoded sample format,
// whereas demuxers (wav, aiff, mov, matroska) leave codecpar->format as
// AV_SAMPLE_FMT_NONE until avformat_find_stream_info() opens the decoder.
AVSampleFormat pcmSampleFormat(AVCodecID id)
{
    // Decoder capability lists can be empty or advertise several output
    // formats. Only infer formats fixed by the packed PCM codec itself.
    switch (id) {
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S16BE:
        return AV_SAMPLE_FMT_S16;
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S24BE:
    case AV_CODEC_ID_PCM_S32LE:
    case AV_CODEC_ID_PCM_S32BE:
        return AV_SAMPLE_FMT_S32;
    case AV_CODEC_ID_PCM_F32LE:
    case AV_CODEC_ID_PCM_F32BE:
        return AV_SAMPLE_FMT_FLT;
    case AV_CODEC_ID_PCM_F64LE:
    case AV_CODEC_ID_PCM_F64BE:
        return AV_SAMPLE_FMT_DBL;
    default:
        return AV_SAMPLE_FMT_NONE;
    }
}
}

quint64 streamInfoProbeCount()
{
    return g_streamInfoProbes.load(std::memory_order_relaxed);
}

quint64 streamInfoSkipCount()
{
    return g_streamInfoSkips.load(std::memory_order_relaxed);
}

int ensureStreamInfo(AVFormatContext *format, AVMediaType wanted, bool needContainerStartTime, bool *probed)
{
    if (probed)
        *probed = false;
    if (!format)
        return AVERROR(EINVAL);

    const QByteArrayView demuxer = (format->iformat && format->iformat->name)
        ? QByteArrayView(format->iformat->name) : QByteArrayView();

    // Self-describing containers whose headers can supply stream parameters
    // without packet probing. MP3 is intentionally excluded because it lacks
    // reliable header sample_rate / encoder delay.
    const bool selfDescribing = demuxer.startsWith("mov,")
                             || demuxer.startsWith("matroska")
                             || demuxer == "avi"
                             || demuxer == "wav"
                             || demuxer == "flac"
                             || demuxer == "ogg"
                             || demuxer == "aiff";

    int avCount = 0;
    bool allAvHaveStartTime = true;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const AVStream *st = format->streams[i];
        if (!isAvStream(st))
            continue;
        ++avCount;
        if (st->start_time == AV_NOPTS_VALUE || st->time_base.num <= 0 || st->time_base.den <= 0)
            allAvHaveStartTime = false;
    }
    if (avCount == 0)
        allAvHaveStartTime = false;

    int best = av_find_best_stream(format, wanted, -1, -1, nullptr, 0);
    if (best >= 0 && wanted == AVMEDIA_TYPE_VIDEO
        && (format->streams[best]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        best = -1;

    AVSampleFormat inferredAudioFmt = AV_SAMPLE_FMT_NONE;
    bool canSkip = selfDescribing && best >= 0;
    if (canSkip && needContainerStartTime) {
        if (format->start_time == AV_NOPTS_VALUE && avCount != 1 && !allAvHaveStartTime)
            canSkip = false;
    }
    if (canSkip) {
        const AVStream *st = format->streams[best];
        const AVCodecParameters *par = st->codecpar;
        const bool alwaysZeroStart = demuxer == "wav" || demuxer == "aiff" || demuxer == "flac";
        if (!par || par->codec_id == AV_CODEC_ID_NONE || st->time_base.num <= 0 || st->time_base.den <= 0) {
            canSkip = false;
        } else if (!alwaysZeroStart && format->start_time == AV_NOPTS_VALUE && st->start_time == AV_NOPTS_VALUE) {
            // Muxed containers like MKV can carry non-zero first-packet PTS
            // while leaving stream->start_time unset until probing reads packets.
            canSkip = false;
        } else if (wanted == AVMEDIA_TYPE_AUDIO) {
            if (par->sample_rate <= 0 || par->ch_layout.nb_channels <= 0) {
                canSkip = false;
            } else if (par->format == AV_SAMPLE_FMT_NONE) {
                inferredAudioFmt = pcmSampleFormat(par->codec_id);
                if (inferredAudioFmt == AV_SAMPLE_FMT_NONE)
                    canSkip = false;
            }
        } else if (wanted == AVMEDIA_TYPE_VIDEO) {
            const bool isStillDemuxer = demuxer.startsWith("image2")
                                     || demuxer.endsWith("_pipe")
                                     || demuxer == "ico";
            // ProRes and DNxHD/DNxHR demuxers leave codecpar->format unset,
            // yet hardwareCanDecode() does not depend on pixel format for them
            // (unlike H.264/HEVC/VP9/AV1, which must probe for 10-bit/4:2:2).
            const bool formatOk = par->format != AV_PIX_FMT_NONE
                               || par->codec_id == AV_CODEC_ID_PRORES
                               || par->codec_id == AV_CODEC_ID_DNXHD;
            if (isStillDemuxer || par->width <= 0 || par->height <= 0 || !formatOk
                || st->avg_frame_rate.num <= 0 || st->avg_frame_rate.den <= 0)
                canSkip = false;
        } else {
            canSkip = false;
        }
    }

    if (canSkip) {
        if (wanted == AVMEDIA_TYPE_AUDIO && inferredAudioFmt != AV_SAMPLE_FMT_NONE)
            format->streams[best]->codecpar->format = int(inferredAudioFmt);
        if (format->start_time == AV_NOPTS_VALUE && allAvHaveStartTime) {
            int64_t minStart = AV_NOPTS_VALUE;
            for (unsigned i = 0; i < format->nb_streams; ++i) {
                const AVStream *st = format->streams[i];
                if (!isAvStream(st) || st->start_time == AV_NOPTS_VALUE
                    || st->time_base.num <= 0 || st->time_base.den <= 0)
                    continue;
                const int64_t us = av_rescale_q(st->start_time, st->time_base, AV_TIME_BASE_Q);
                if (minStart == AV_NOPTS_VALUE || us < minStart)
                    minStart = us;
            }
            if (minStart != AV_NOPTS_VALUE)
                format->start_time = minStart;
        }
        g_streamInfoSkips.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }

    // Discard non-A/V streams (subtitles, data, attachments, album art, and
    // unknown streams once A/V streams are identified) before probing.
    // Discard the other A/V stream type only when container start_time sync
    // is already known or not required by the caller.
    const bool canDiscardOtherAv = !needContainerStartTime
                                || format->start_time != AV_NOPTS_VALUE
                                || allAvHaveStartTime;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        AVStream *st = format->streams[i];
        if (!st || !st->codecpar)
            continue;
        if (!isAvStream(st)) {
            if (st->codecpar->codec_type != AVMEDIA_TYPE_UNKNOWN || avCount > 0)
                st->discard = AVDISCARD_ALL;
            continue;
        }
        if (canDiscardOtherAv && st->codecpar->codec_type != wanted)
            st->discard = AVDISCARD_ALL;
    }

    tuneFastProbe(format);
    g_streamInfoProbes.fetch_add(1, std::memory_order_relaxed);
    if (probed)
        *probed = true;
    return avformat_find_stream_info(format, nullptr);
}

int displayRotation(const AVStream *stream)
{
    const AVCodecParameters *par = stream->codecpar;
    const AVPacketSideData *data = av_packet_side_data_get(par->coded_side_data, par->nb_coded_side_data,
                                                           AV_PKT_DATA_DISPLAYMATRIX);
    if (!data || data->size < 9 * int(sizeof(int32_t)))
        return 0;
    const double angle = -av_display_rotation_get(reinterpret_cast<const int32_t *>(data->data));
    if (std::isnan(angle))
        return 0;
    int degrees = int(std::lround(angle / 90.0)) * 90 % 360;
    if (degrees < 0)
        degrees += 360;
    return degrees;
}

int exifRotation(const QString &path)
{
    QImageReader reader(path);
    switch (int(reader.transformation())) {
    case QImageIOHandler::TransformationRotate180:
        return 180;
    case QImageIOHandler::TransformationRotate90:
    case QImageIOHandler::TransformationMirrorAndRotate90:
        return 90;
    case QImageIOHandler::TransformationRotate270:
    case QImageIOHandler::TransformationFlipAndRotate90:
        return 270;
    default:
        return 0;
    }
}

namespace {
struct HardwareDevices {
    QMutex mutex;
    QHash<int, AVBufferRef *> devices;
    QHash<int, qint64> failedAt;  // when a type failed to open (ms since start)
    QHash<int, int> retries;      // how often a failed type was tried again
    QHash<int, int> errors;       // decode errors in a row on a type's device
    QElapsedTimer clock;
    bool guardAsked = false, guardBlocked = false, guardOpen = false;
    QString guardWhy;
};

HardwareDevices &hardwareDevices()
{
    static HardwareDevices state;
    return state;
}

// The render node VA-API should open: the first node took whichever GPU
// came first, the weak one on Intel + AMD machines and NVIDIA's (which has
// no VA-API of its own) on Optimus laptops. The interface's adapter when it
// isn't NVIDIA, else the first other node; empty for the library's default.
QByteArray vaapiNode()
{
#if defined(Q_OS_LINUX)
    const quint32 drawing = gpuinfo::drawingKnown() ? gpuinfo::drawing().vendorId : 0;
    QByteArray first, matching;
    const QDir drm("/sys/class/drm");
    for (const QString &node : drm.entryList({"renderD*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        QFile vendorFile(drm.filePath(node + "/device/vendor"));
        const quint32 vendor = vendorFile.open(QIODevice::ReadOnly) ? vendorFile.readAll().trimmed().toUInt(nullptr, 16) : 0;
        if (vendor == gpuinfo::kNvidia)
            continue;
        const QByteArray path = "/dev/dri/" + node.toLatin1();
        if (first.isEmpty())
            first = path;
        if (matching.isEmpty() && drawing && vendor == drawing)
            matching = path;
    }
    return matching.isEmpty() ? first : matching;
#else
    return {};
#endif
}

// av_hwdevice_ctx_create on a thread of its own, waited for a few seconds:
// a VA-API or CUDA init that never returns (old i965, nouveau, a dGPU that
// won't wake) froze every thread that opened a video, behind one mutex.
AVBufferRef *createHardwareDevice(AVHWDeviceType type)
{
    static QHash<int, std::shared_ptr<gpuguard::Worker>> workers;
    std::shared_ptr<gpuguard::Worker> &worker = workers[type];
    if (!worker)
        worker = std::make_shared<gpuguard::Worker>(QStringLiteral("hw device"));
    if (worker->abandoned())
        return nullptr;
    auto made = std::make_shared<std::atomic<AVBufferRef *>>(nullptr);
    const QByteArray node = type == AV_HWDEVICE_TYPE_VAAPI ? vaapiNode() : QByteArray();
    // A1EDIT_GPU_FAIL, for tests on machines whose drivers behave:
    // "hw-create" refuses the device, "hw-hang" never comes back from
    // making it (the deadline's case).
    const QList<QByteArray> fail = qgetenv("A1EDIT_GPU_FAIL").split(',');
    if (fail.contains("hw-create"))
        return nullptr;
    const bool hang = fail.contains("hw-hang");
    const bool answered = worker->call([made, type, node, hang] {
        if (hang) {
            std::this_thread::sleep_for(std::chrono::seconds(20));
            return;
        }
        AVBufferRef *device = nullptr;
        if (av_hwdevice_ctx_create(&device, type, node.isEmpty() ? nullptr : node.constData(), nullptr, 0) >= 0)
            made->store(device);
    }, 5000);
    if (!answered) {
        qWarning("Hardware decoding (%s) didn't start within 5 s; decoding on the CPU", av_hwdevice_get_type_name(type));
        return nullptr;
    }
    return made->load();
}
}

AVBufferRef *sharedHardwareDevice(AVHWDeviceType type)
{
    HardwareDevices &state = hardwareDevices();
    QMutexLocker lock(&state.mutex);
    if (!state.clock.isValid())
        state.clock.start();
    // A driver that takes the process down decoding one file did so at
    // every start of that project: the crash guard's "decode" step is open
    // from the first device until the first frame comes back, and two
    // deaths in it turn hardware decoding off.
    if (!state.guardAsked) {
        state.guardAsked = true;
        state.guardBlocked = !gpuguard::begin(QStringLiteral("decode"), &state.guardWhy);
        state.guardOpen = !state.guardBlocked;
        if (state.guardBlocked) {
            qWarning("Hardware decoding is off after an earlier failure: %s", qPrintable(state.guardWhy));
            Settings::setSystemFact("decode", QStringLiteral("Software (hardware decoding turned off: %1)").arg(state.guardWhy));
        }
    }
    if (state.guardBlocked)
        return nullptr;
    if (state.failedAt.contains(type)) {
        // Tried once more after half a minute (a GPU that was asleep, a
        // driver mid-update), then left alone.
        if (state.retries.value(type) >= 1 || state.clock.elapsed() - state.failedAt.value(type) < 30'000)
            return nullptr;
        ++state.retries[type];
        state.failedAt.remove(type);
    }
    AVBufferRef *device = state.devices.value(type);
    if (!device) {
        device = createHardwareDevice(type);
        if (!device) {
            state.failedAt.insert(type, state.clock.elapsed());
            return nullptr;
        }
        state.devices.insert(type, device);
    }
    return av_buffer_ref(device);
}

void hardwareDecodeResult(AVHWDeviceType type, bool ok)
{
    HardwareDevices &state = hardwareDevices();
    QMutexLocker lock(&state.mutex);
    if (ok) {
        state.errors.remove(type);
        if (state.guardOpen) {
            state.guardOpen = false;
            gpuguard::end(QStringLiteral("decode"));
            Settings::setSystemFact("decode", QString::fromLatin1(av_hwdevice_get_type_name(type)).toUpper());
        }
        return;
    }
    // After a driver reset every decoder kept getting the dead device:
    // several failures in a row drop it, and the next decoder makes a new one.
    if (++state.errors[type] >= 3) {
        state.errors.remove(type);
        if (AVBufferRef *device = state.devices.take(type)) {
            qWarning("Hardware decoding (%s) failed several times in a row; its device is made again", av_hwdevice_get_type_name(type));
            av_buffer_unref(&device);
        }
    }
}

void endHardwareGuard()
{
    HardwareDevices &state = hardwareDevices();
    QMutexLocker lock(&state.mutex);
    if (state.guardOpen) {
        state.guardOpen = false;
        gpuguard::end(QStringLiteral("decode"));
    }
}

bool hardwareCanDecode(AVHWDeviceType type, AVCodecID codec, AVPixelFormat format)
{
    if (codec == AV_CODEC_ID_PRORES) {
        // VideoToolbox decodes ProRes in hardware only on Apple Silicon; on
        // an Intel Mac it does so in software a frame at a time plus a copy,
        // slower than FFmpeg's threaded decoder.
        return type == AV_HWDEVICE_TYPE_VIDEOTOOLBOX && QSysInfo::currentCpuArchitecture() == QLatin1String("arm64");
    }
    const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(format);
    if (!descriptor)
        return true; // unknown until the first packet: let the decoder say
    const int bits = descriptor->comp[0].depth;
    const bool is420 = descriptor->log2_chroma_w == 1 && descriptor->log2_chroma_h == 1;
    const bool is422 = descriptor->log2_chroma_w == 1 && descriptor->log2_chroma_h == 0;
    const bool intelCapable = type == AV_HWDEVICE_TYPE_VAAPI || type == AV_HWDEVICE_TYPE_QSV || type == AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
    switch (codec) {
    case AV_CODEC_ID_H264:
        // No GPU decodes High10 or 4:2:2 H.264 (NVIDIA only from RTX 50).
        return bits == 8 && is420;
    case AV_CODEC_ID_HEVC:
        if (is420)
            return bits <= 12;
        if (is422)
            return intelCapable && bits <= 12; // Intel Gen11+ and Apple; not NVDEC or AMD
        return type == AV_HWDEVICE_TYPE_CUDA || intelCapable; // 4:4:4
    case AV_CODEC_ID_VP9:
    case AV_CODEC_ID_AV1:
        return is420 && bits <= 10;
    case AV_CODEC_ID_MPEG2VIDEO:
    case AV_CODEC_ID_MPEG4:
    case AV_CODEC_ID_VC1:
    case AV_CODEC_ID_VP8:
    case AV_CODEC_ID_MJPEG:
        return bits == 8 && (is420 || codec == AV_CODEC_ID_MJPEG);
    default:
        return true;
    }
}

QList<AVHWDeviceType> preferredHardware()
{
    const QString forced = qEnvironmentVariable("A1EDIT_HWACCEL");
    if (forced == "off")
        return {};
    if (!forced.isEmpty()) {
        const AVHWDeviceType type = av_hwdevice_find_type_by_name(forced.toUtf8().constData());
        return type == AV_HWDEVICE_TYPE_NONE ? QList<AVHWDeviceType>{} : QList<AVHWDeviceType>{type};
    }
#if defined(Q_OS_MACOS)
    return {AV_HWDEVICE_TYPE_VIDEOTOOLBOX};
#elif defined(Q_OS_WIN)
    return {AV_HWDEVICE_TYPE_D3D11VA, AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_DXVA2};
#else
    if (QFileInfo::exists("/proc/driver/nvidia/version")) {
        // CUDA, then VA-API on the other GPU where there is one (an Optimus
        // laptop's Intel chip): a CUDA failure after a driver update had no
        // hardware to fall back to.
        static const bool otherGpu = !vaapiNode().isEmpty();
        return otherGpu ? QList<AVHWDeviceType>{AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_VAAPI} : QList<AVHWDeviceType>{AV_HWDEVICE_TYPE_CUDA};
    }
    return {AV_HWDEVICE_TYPE_VAAPI};
#endif
}

}

namespace ff {

namespace {
std::atomic<bool> g_proresHardware{true};
}

void setProresHardware(bool on) { g_proresHardware = on; }

QString cliStamp()
{
    const QFileInfo program(Settings::findProgram({"ffmpeg"}));
    if (!program.exists())
        return {};
    return program.absoluteFilePath() + QLatin1Char('|') + QString::number(program.lastModified().toSecsSinceEpoch())
         + QLatin1Char('|') + QString::number(program.size());
}

QJsonObject readProbeCache(const QString &name, const QString &key)
{
    if (key.isEmpty())
        return {};
    QFile file(apppaths::writable(QStandardPaths::CacheLocation) + "/" + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
    return kept.value("key").toString() == key ? kept : QJsonObject();
}

void writeProbeCache(const QString &name, const QString &key, QJsonObject values)
{
    if (key.isEmpty())
        return;
    const QString path = apppaths::writable(QStandardPaths::CacheLocation) + "/" + name;
    QDir().mkpath(QFileInfo(path).absolutePath());
    values["key"] = key;
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(values).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

QSet<QString> cliEncoders()
{
    // One list for everyone (it used to be read twice at startup, with two
    // timeouts), kept on disk beside the program's date and size so later
    // starts don't run ffmpeg for it at all.
    static QMutex mutex;
    static QSet<QString> list;
    static bool known = false;
    static int tries = 0;
    QMutexLocker lock(&mutex);
    if (known)
        return list;
    const QString stamp = cliStamp();
    if (const QJsonObject kept = readProbeCache(QStringLiteral("ffmpeg-encoders.json"), stamp); !kept.isEmpty()) {
        for (const QJsonValue value : kept.value("encoders").toArray())
            list.insert(value.toString());
        if (!list.isEmpty()) {
            known = true;
            return list;
        }
    }
    QProcess process;
    process.start("ffmpeg", {"-hide_banner", "-encoders"});
    const bool finished = process.waitForFinished(15'000);
    if (finished && process.exitStatus() == QProcess::NormalExit) {
        for (const QByteArray &line : process.readAllStandardOutput().split('\n')) {
            const QList<QByteArray> parts = line.simplified().split(' ');
            if (parts.size() >= 2 && parts[0].size() == 6)
                list.insert(QString::fromUtf8(parts[1]));
        }
        known = true;
        if (!list.isEmpty()) {
            QJsonArray names;
            for (const QString &name : std::as_const(list))
                names.append(name);
            writeProbeCache(QStringLiteral("ffmpeg-encoders.json"), stamp, {{"encoders", names}});
        }
    } else {
        // A read that timed out isn't "no encoders": antivirus scanning a
        // fresh ffmpeg.exe takes longer than that. Asked again next time,
        // a few times at most; a missing ffmpeg is settled at once.
        if (!finished) {
            process.kill();
            process.waitForFinished(1000);
        }
        if (process.error() == QProcess::FailedToStart || ++tries >= 3)
            known = true;
    }
    return list;
}

bool cliHasEncoder(const QString &encoder)
{
    return cliEncoders().contains(encoder);
}

// Listed isn't enough for VideoToolbox's ProRes encoder: Macs without a
// ProRes engine (Intel Macs before the T2, virtual machines) list it but
// can't open it. Encode one frame once to find out.
static bool proresHardwareWorks()
{
    static const bool works = [] {
        if (!cliHasEncoder("prores_videotoolbox"))
            return false;
        QProcess process;
        process.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=black:s=256x144:d=0.1",
                                 "-frames:v", "1", "-c:v", "prores_videotoolbox", "-profile:v", "proxy", "-pix_fmt", "p210le",
                                 "-f", "null", "-"});
        return process.waitForFinished(10'000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }();
    return works;
}

bool proresHardwareActive() { return g_proresHardware && proresHardwareWorks(); }

void lowerPriority(QProcess *process)
{
#if defined(Q_OS_WIN)
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= BELOW_NORMAL_PRIORITY_CLASS;
    });
#elif defined(Q_OS_UNIX)
    // Refused (-1) only past RLIMIT_NICE; the job then runs at normal priority.
    process->setChildProcessModifier([] { if (::nice(10) == -1) {} });
#else
    Q_UNUSED(process);
#endif
}

QStringList backgroundThreads()
{
    return {QStringLiteral("-threads"), QString::number(qMax(1, QThread::idealThreadCount() / 2))};
}

void warmCapabilities()
{
    // The encoder list and the ProRes test encode (seconds, the first time)
    // asked here on a worker at start-up, so the GUI-thread callers (Ingest,
    // render presets, transcodes) find them answered.
    cliHasEncoder(QStringLiteral("libx264"));
    proresHardwareWorks();
}

QStringList proresArguments(const QString &profile, const QString &pixelFormat, bool allowHardware)
{
    static const QHash<QString, QString> numbers{{"proxy", "0"}, {"lt", "1"}, {"standard", "2"}, {"hq", "3"}, {"4444", "4"}, {"4444xq", "5"}};
    if (allowHardware && proresHardwareActive()) {
        static const QHash<QString, QString> names{{"proxy", "proxy"}, {"lt", "lt"}, {"standard", "standard"}, {"hq", "hq"}, {"4444", "4444"}, {"4444xq", "xq"}};
        const bool full = profile.startsWith("4444");
        return {"-c:v", "prores_videotoolbox", "-profile:v", names.value(profile, "hq"), "-pix_fmt", full ? "ayuv64le" : "p210le"};
    }
    return {"-c:v", "prores_ks", "-profile:v", numbers.value(profile, "3"), "-vendor", "apl0", "-pix_fmt", pixelFormat};
}

}

namespace ff {
QByteArray vaapiDevice()
{
    return vaapiNode();
}
}

namespace ff {
QStringList hwaccelArguments()
{
    const QList<AVHWDeviceType> types = preferredHardware();
    if (types.isEmpty())
        return {};
    const char *name = av_hwdevice_get_type_name(types.first());
    if (!name)
        return {};
    QStringList a{"-hwaccel", QString::fromLatin1(name)};
    if (types.first() == AV_HWDEVICE_TYPE_VAAPI && !vaapiNode().isEmpty())
        a += QStringList{"-hwaccel_device", QString::fromLatin1(vaapiNode())};
    return a;
}
}

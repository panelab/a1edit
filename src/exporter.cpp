#include "hdrsoft.h"
#include "exporter.h"
#include "exportdelivery.h"
#include "gpuinfo.h"
#include "parallel.h"
#include "colorlut.h"
#include "apppaths.h"
#include "previewcache.h"
#include "mediainfo.h"
#include <limits>
#include <QImageReader>
#include "captionexport.h"
#include "captionanim.h"
#include "p2export.h"
#include "mediajobs.h"
#include "ffmpeg.h"

#include "compositor.h"
#include "imageload.h"
#include "bgremove.h"
#include "audiodecoder.h"
#include "audiodsp.h"
#include "gpurenderer.h"
#include "gpuguard.h"
#include "wideloop.h"

#include <chrono>
#include <deque>
#include <future>
#include <memory>
#include <numeric>
#include <optional>
#include <variant>
#include <QOffscreenSurface>
// Qt may support Vulkan even when the SDK headers aren't installed.
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && __has_include(<vulkan/vulkan.h>)
#define A1EDIT_EXPORT_VULKAN 1
#include <QVulkanInstance>
#include <QVulkanFunctions>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dxgi1_6.h>
#endif
#include <QDeadlineTimer>
#include <QVarLengthArray>
#include <QWaitCondition>
#include "settings.h"
class QOffscreenSurface;

#include <QDir>
#include <QSet>
#include <algorithm>
#include <cstring>
#include <QFile>
#include <QFileInfo>
#include <QFloat16>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QHash>
#include <QMutex>
#include <atomic>
#include <QProcess>
#include <QRegularExpression>
#include <QDirIterator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QScopeGuard>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QXmlStreamWriter>
#include <cmath>

namespace {

// Puts `from` at `to` (same folder): the file already there moves aside
// first and comes back if the rename fails, and `from` stays where it was
// then. (Removing `to` first lost the previous export whenever the rename
// failed, an antivirus or indexer holding it, say.)
bool replaceWith(const QString &from, const QString &to)
{
    const QString aside = to + QStringLiteral(".previous~");
    const bool had = QFileInfo::exists(to);
    QFile::remove(aside);
    if (had && !QFile::rename(to, aside))
        return false;
    if (QFile::rename(from, to)) {
        QFile::remove(aside);
        return true;
    }
    if (had)
        QFile::rename(aside, to);
    return false;
}

// Copies `from` over `to` without losing `to` on failure: the copy lands
// under a temporary name in the destination folder, then swaps in.
bool copyOver(const QString &from, const QString &to)
{
    const QString partial = to + QStringLiteral(".part");
    QFile::remove(partial);
    if (QFile::copy(from, partial) && replaceWith(partial, to))
        return true;
    QFile::remove(partial);
    return false;
}


const QSet<QString> &encoderCache()
{
    // ff::cliEncoders() is the one list (and its disk cache); kept here
    // once it is known so callers can hold a reference.
    static const QSet<QString> encoders = ff::cliEncoders();
    return encoders;
}

// ffmpeg lists GPU encoders it was built with, not ones this GPU runs (an
// RTX 20 card has no AV1 encoder), so each is tried once on a tiny clip.
//
// Only the encoders of a vendor this machine has, two at a time, under one
// deadline, and remembered on disk until ffmpeg or a driver changes. All
// thirteen used to start at once at every launch: nine ffmpeg.exe loading
// their DLLs on a 4 GB laptop's hard disk while the window loaded, three
// NVENC sessions at once (consumer cards allow few, so working encoders
// were marked broken), and a hung Quick Sync dispatcher on an AMD box cost
// 8 s per encoder.
// What a trial encode passes: the arguments an export at the default
// quality passes, not the encoder's defaults. An ffmpeg old enough to lack
// NVENC's p1-p7 presets passed a bare trial and then failed every export.
// "<encoder>#10bit" tries P010 and Main10 on their own: Maxwell NVENC,
// Polaris and Vega AMF and Skylake Quick Sync encode H.265 and refuse that.
QStringList trialArguments(const QString &candidate)
{
    const QString encoder = candidate.section('#', 0, 0), codec = encoder.section('_', 0, 0);
    const bool tenBit = candidate.endsWith("#10bit");
    const bool vaapi = encoder.endsWith("_vaapi");
    QStringList a{"-hide_banner", "-loglevel", "error"};
    if (vaapi)
        a += QStringList{"-vaapi_device", QString::fromLatin1(ff::vaapiDevice())};
    a += QStringList{"-f", "lavfi", "-i", "color=c=black:s=256x144:d=0.1"};
    const QString pix = tenBit ? "p010le" : "nv12";
    if (vaapi)
        a += QStringList{"-vf", "format=" + pix + ",hwupload"};
    else
        a += QStringList{"-pix_fmt", pix};
    a += QStringList{"-c:v", encoder};
    const QString hevcProfile = tenBit ? "main10" : "main";
    if (encoder.endsWith("_nvenc")) {
        a += QStringList{"-preset", "p5", "-rc", "vbr", "-cq", "23", "-b:v", "0"};
        if (codec == "h264")
            a += QStringList{"-profile:v", "high"};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", hevcProfile, "-tag:v", "hvc1"};
    } else if (encoder.endsWith("_amf")) {
        const QString qp = codec == "av1" ? "96" : "22";
        a += QStringList{"-usage", "transcoding", "-quality", "quality", "-rc", "cqp", "-qp_i", qp, "-qp_p", qp};
        if (codec == "h264")
            a += QStringList{"-profile:v", "high"};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", hevcProfile, "-tag:v", "hvc1"};
    } else if (encoder.endsWith("_qsv")) {
        a += QStringList{"-preset", "slow", "-global_quality", "22"};
        if (codec == "h264")
            a += QStringList{"-profile:v", "high"};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", hevcProfile, "-tag:v", "hvc1"};
    } else if (encoder.endsWith("_videotoolbox")) {
        if (candidate.endsWith("#quality"))
            a += QStringList{"-q:v", "60"};
        a += QStringList{"-allow_sw", "0"}; // the hardware, not Apple's software fallback
        if (codec == "hevc")
            a += QStringList{"-profile:v", hevcProfile, "-tag:v", "hvc1"};
    } else if (vaapi) {
        a += QStringList{"-rc_mode", "CQP", "-qp", "22"};
        if (codec == "h264")
            a += QStringList{"-profile:v", "high"};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", hevcProfile, "-tag:v", "hvc1"};
    } else if (encoder.endsWith("_mf")) {
        // Media Foundation's software encoder answers too: the GPU's only.
        a += QStringList{"-hw_encoding", "1", "-rate_control", "quality", "-quality", "70"};
    }
    return a + QStringList{"-f", "null", "-"};
}

const QSet<QString> &workingHardwareEncoders()
{
    static const QSet<QString> working = [] {
        QSet<QString> found;
        // NVIDIA NVENC, AMD AMF, Intel Quick Sync and Apple VideoToolbox:
        // whichever this machine's GPU and driver run. VideoToolbox's
        // constant quality (-q:v) is Apple Silicon only, so it is tried on
        // its own ("<encoder>#quality").
        QStringList candidates;
        const QList<quint32> vendors = gpuinfo::vendorIds();
        const auto has = [&](quint32 vendor) { return vendors.isEmpty() || vendors.contains(vendor); };
        if (has(gpuinfo::kNvidia))
            candidates += QStringList{"h264_nvenc", "hevc_nvenc", "av1_nvenc", "hevc_nvenc#10bit", "av1_nvenc#10bit"};
        if (has(gpuinfo::kAmd))
            candidates += QStringList{"h264_amf", "hevc_amf", "av1_amf", "hevc_amf#10bit", "av1_amf#10bit"};
        if (has(gpuinfo::kIntel))
            candidates += QStringList{"h264_qsv", "hevc_qsv", "av1_qsv", "hevc_qsv#10bit", "av1_qsv#10bit"};
#if defined(Q_OS_MACOS)
        candidates += QStringList{"h264_videotoolbox", "hevc_videotoolbox", "h264_videotoolbox#quality", "hevc_videotoolbox#quality",
                                  "hevc_videotoolbox#10bit"};
#elif defined(Q_OS_LINUX)
        // VA-API: AMD on Mesa (no AMF there) and Intel older than Quick
        // Sync's runtime covers.
        if (!ff::vaapiDevice().isEmpty())
            candidates += QStringList{"h264_vaapi", "hevc_vaapi", "av1_vaapi", "hevc_vaapi#10bit", "av1_vaapi#10bit"};
#elif defined(Q_OS_WIN)
        // Media Foundation reaches the GPU's encoder where the AMF or Quick
        // Sync runtime is missing.
        candidates += QStringList{"h264_mf", "hevc_mf"};
#endif
        candidates.removeIf([](const QString &candidate) { return !encoderCache().contains(candidate.section('#', 0, 0)); });
        if (candidates.isEmpty())
            return found;
        const QString key = ff::cliStamp() + QLatin1Char('|') + gpuinfo::signature() + QLatin1Char('|') + candidates.join(',');
        if (const QJsonObject kept = ff::readProbeCache(QStringLiteral("gpu-encoders.json"), key); !kept.isEmpty()) {
            for (const QJsonValue value : kept.value("working").toArray())
                found.insert(value.toString());
            return found;
        }
        QElapsedTimer clock;
        clock.start();
        constexpr qint64 deadlineMs = 30'000, eachMs = 8'000;
        constexpr int atOnce = 2;
        bool allAnswered = true;
        std::vector<std::unique_ptr<QProcess>> runs;
        int next = 0;
        const auto startNext = [&] {
            const QString candidate = candidates[next++];
            const QString encoder = candidate.section('#', 0, 0);
            auto process = std::make_unique<QProcess>();
            process->setObjectName(candidate);
            Q_UNUSED(encoder)
            process->setProperty("startedAt", clock.elapsed());
            process->start("ffmpeg", trialArguments(candidate));
            runs.push_back(std::move(process));
        };
        while (next < candidates.size() || !runs.empty()) {
            while (int(runs.size()) < atOnce && next < candidates.size() && clock.elapsed() < deadlineMs)
                startNext();
            if (runs.empty())
                break; // out of time with candidates left untried
            for (auto it = runs.begin(); it != runs.end();) {
                QProcess *process = it->get();
                const bool done = process->waitForFinished(50);
                const bool late = clock.elapsed() - process->property("startedAt").toLongLong() > eachMs || clock.elapsed() > deadlineMs + eachMs;
                if (!done && !late && process->state() != QProcess::NotRunning) {
                    ++it;
                    continue;
                }
                if (process->state() == QProcess::NotRunning && process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0) {
                    found.insert(process->objectName());
                } else if (process->state() != QProcess::NotRunning) {
                    allAnswered = false; // hung, not refused: don't remember it as broken
                    process->kill();
                    process->waitForFinished(1'000);
                }
                it = runs.erase(it);
            }
        }
        allAnswered &= next >= candidates.size();
        // Remembered only when every encoder answered: one that timed out
        // (a session limit, a busy disk) gets another try next start.
        if (allAnswered) {
            QJsonArray names;
            for (const QString &name : std::as_const(found))
                names.append(name);
            ff::writeProbeCache(QStringLiteral("gpu-encoders.json"), key, {{"working", names}, {"probed", true}});
        }
        return found;
    }();
    return working;
}

// Whether this GPU's encoder for `id` takes 10-bit frames (its "#10bit"
// trial passed).
bool gpuTenBit(const QString &id)
{
    return workingHardwareEncoders().contains(id + "#10bit");
}

// Whether a GPU encoder takes this frame size and depth. H.264 stops at
// 4096 wide on NVENC, Quick Sync and VideoToolbox, H.265 at 4096 on
// Maxwell and on Polaris and Vega AMF, and NVENC has minimum sizes too:
// rather than a table per card, one frame of that size is tried, once per
// size. HD and smaller is what the startup trial stands for. A trial that
// times out counts as a yes: the export's own fallback catches a no.
bool gpuEncoderTakes(const QString &encoder, QSize size, bool tenBit)
{
    if (size.width() <= 1920 && size.height() <= 1088 && size.width() >= 256 && size.height() >= 144)
        return true;
    static QMutex mutex;
    static QHash<QString, bool> known;
    const QString key = QString("%1|%2x%3|%4").arg(encoder).arg(size.width()).arg(size.height()).arg(tenBit);
    {
        QMutexLocker lock(&mutex);
        if (const auto it = known.constFind(key); it != known.constEnd())
            return *it;
    }
    QStringList args = trialArguments(encoder + (tenBit ? "#10bit" : ""));
    const QString probeInput = "color=c=black:s=256x144:d=0.1";
    const qsizetype at = args.indexOf(probeInput);
    if (at < 0)
        return true;
    args[at] = QString("color=c=black:s=%1x%2:d=0.1").arg(size.width()).arg(size.height());
    args.insert(args.size() - 3, "-frames:v");
    args.insert(args.size() - 3, "1");
    QProcess process;
    process.start("ffmpeg", args);
    bool takes = true;
    if (process.waitForFinished(10'000)) {
        takes = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    } else {
        process.kill();
        process.waitForFinished(1'000);
    }
    QMutexLocker lock(&mutex);
    known.insert(key, takes);
    return takes;
}

QList<Exporter::Preset> buildAllPresets();

// The preset table, made once per interface language (the labels are
// translated) rather than ~40 Presets per call: availablePresets, presetById
// and the dialog's bindings asked for it on every settings edit.
struct PresetTables {
    QString language;
    QList<Exporter::Preset> all, available;
    QHash<QString, int> byId;
    bool availableMade = false;
};

QMutex &presetTablesMutex()
{
    static QMutex mutex;
    return mutex;
}

PresetTables &presetTables()
{
    static PresetTables tables;
    const QString language = Exporter::tr("Video") + u'|' + Exporter::tr("Audio Only");
    if (tables.language != language || tables.all.isEmpty()) {
        tables = PresetTables{};
        tables.language = language;
        tables.all = buildAllPresets();
        for (int i = 0; i < tables.all.size(); ++i)
            if (!tables.byId.contains(tables.all[i].id))
                tables.byId.insert(tables.all[i].id, i);
    }
    return tables;
}


QList<Exporter::Preset> buildAllPresets()
{
    const QString video = Exporter::tr("Video"), pro = Exporter::tr("Mastering and Broadcast"),
                  disc = Exporter::tr("Disc and Legacy"), stills = Exporter::tr("Image Sequences"),
                  sound = Exporter::tr("Audio Only");
    return {
        {"h264_nvenc", Exporter::tr("H.264 · NVIDIA GPU (MP4)"), "mp4", "h264_nvenc", true, "video", video},
        {"hevc_nvenc", Exporter::tr("H.265 · NVIDIA GPU (MP4)"), "mp4", "hevc_nvenc", true, "video", video},
        {"av1_nvenc", Exporter::tr("AV1 · NVIDIA GPU (MP4)"), "mp4", "av1_nvenc", true, "video", video},
        {"h264_amf", Exporter::tr("H.264 · AMD GPU (MP4)"), "mp4", "h264_amf", true, "video", video},
        {"hevc_amf", Exporter::tr("H.265 · AMD GPU (MP4)"), "mp4", "hevc_amf", true, "video", video},
        {"av1_amf", Exporter::tr("AV1 · AMD GPU (MP4)"), "mp4", "av1_amf", true, "video", video},
        {"h264_videotoolbox", Exporter::tr("H.264 · Apple Hardware (MP4)"), "mp4", "h264_videotoolbox", true, "video", video},
        {"hevc_videotoolbox", Exporter::tr("H.265 · Apple Hardware (MP4)"), "mp4", "hevc_videotoolbox", true, "video", video},
        {"h264_qsv", Exporter::tr("H.264 · Intel GPU (MP4)"), "mp4", "h264_qsv", true, "video", video},
        {"hevc_qsv", Exporter::tr("H.265 · Intel GPU (MP4)"), "mp4", "hevc_qsv", true, "video", video},
        {"av1_qsv", Exporter::tr("AV1 · Intel GPU (MP4)"), "mp4", "av1_qsv", true, "video", video},
        {"h264_vaapi", Exporter::tr("H.264 · GPU, VA-API (MP4)"), "mp4", "h264_vaapi", true, "video", video},
        {"hevc_vaapi", Exporter::tr("H.265 · GPU, VA-API (MP4)"), "mp4", "hevc_vaapi", true, "video", video},
        {"av1_vaapi", Exporter::tr("AV1 · GPU, VA-API (MP4)"), "mp4", "av1_vaapi", true, "video", video},
        {"h264_mf", Exporter::tr("H.264 · GPU, Media Foundation (MP4)"), "mp4", "h264_mf", true, "video", video},
        {"hevc_mf", Exporter::tr("H.265 · GPU, Media Foundation (MP4)"), "mp4", "hevc_mf", true, "video", video},
        {"h264", Exporter::tr("H.264 (MP4)"), "mp4", "libx264", false, "video", video},
        {"hevc", Exporter::tr("H.265 (MP4)"), "mp4", "libx265", false, "video", video},
        {"av1", Exporter::tr("AV1 (MP4)"), "mp4", "libsvtav1", false, "video", video},
        {"vp9", Exporter::tr("VP9 (WebM)"), "webm", "libvpx-vp9", false, "video", video},
        {"gif", Exporter::tr("Animated GIF"), "gif", "gif", false, "video", video},
        {"prores", Exporter::tr("Apple ProRes 422 HQ (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"prores_lt", Exporter::tr("Apple ProRes 422 LT (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"prores_4444", Exporter::tr("Apple ProRes 4444 (MOV)"), "mov", "prores_ks", false, "video", pro},
        {"dnxhr", Exporter::tr("DNxHR HQ (MOV)"), "mov", "dnxhd", false, "video", pro},
        {"cineform", Exporter::tr("GoPro CineForm (MOV)"), "mov", "cfhd", false, "video", pro},
        {"qt_animation", Exporter::tr("QuickTime Animation (MOV)"), "mov", "qtrle", false, "video", pro},
        {"qt_png", Exporter::tr("QuickTime PNG (MOV)"), "mov", "png", false, "video", pro},
        {"mxf_xdcam", Exporter::tr("MXF OP1a · XDCAM HD 422"), "mxf", "mpeg2video", false, "video", pro},
        {"mxf_dnxhr", Exporter::tr("DNxHR/DNxHD MXF OP1a"), "mxf", "dnxhd", false, "video", pro},
        {"mxf_prores", Exporter::tr("Apple ProRes MXF OP1a"), "mxf", "prores_ks", false, "video", pro},
        {"mxf_jpeg2000", Exporter::tr("JPEG 2000 MXF OP1a"), "mxf", "libopenjpeg", false, "video", pro},
        {"p2", Exporter::tr("P2 Movie · AVC-Intra 100"), "mxf", "libx264", false, "video", pro},
        {"mxf_avcintra", Exporter::tr("MXF OP1a · AVC-Intra 100"), "mxf", "libx264", false, "video", pro},
        // Copies the source's essence into a new MXF when the range is one
        // untouched clip; otherwise encodes in the source's own codec.
        {"mxf_rewrap", Exporter::tr("MXF OP1a · Match Source (Rewrap)"), "mxf", "dnxhd", false, "video", pro},
        {"h264_bluray", Exporter::tr("H.264 Blu-ray (M2TS)"), "m2ts", "libx264", false, "video", disc},
        {"mpeg2_bluray", Exporter::tr("MPEG2 Blu-ray (M2TS)"), "m2ts", "mpeg2video", false, "video", disc},
        {"mpeg2_dvd", Exporter::tr("MPEG2-DVD"), "mpg", "mpeg2video", false, "video", disc},
        {"mpeg2", Exporter::tr("MPEG2 (MPG)"), "mpg", "mpeg2video", false, "video", disc},
        {"mpeg4", Exporter::tr("MPEG4 (MP4)"), "mp4", "mpeg4", false, "video", disc},
        {"wmv", Exporter::tr("Windows Media (WMV)"), "wmv", "wmv2", false, "video", disc},
        {"png", Exporter::tr("PNG Sequence"), "png", "png", false, "image", stills},
        {"jpeg", Exporter::tr("JPEG Sequence"), "jpg", "mjpeg", false, "image", stills},
        {"tiff", Exporter::tr("TIFF Sequence"), "tif", "tiff", false, "image", stills},
        {"targa", Exporter::tr("Targa Sequence"), "tga", "targa", false, "image", stills},
        {"bmp", Exporter::tr("BMP Sequence"), "bmp", "bmp", false, "image", stills},
        {"dpx", Exporter::tr("DPX Sequence"), "dpx", "dpx", false, "image", stills},
        {"exr", Exporter::tr("OpenEXR Sequence"), "exr", "exr", false, "image", stills},
        {"wav", Exporter::tr("Waveform Audio (WAV, 24-bit)"), "wav", "pcm_s24le", false, "audio", sound},
        {"aiff", Exporter::tr("AIFF (24-bit)"), "aif", "pcm_s24be", false, "audio", sound},
        {"mp3", Exporter::tr("MP3"), "mp3", "libmp3lame", false, "audio", sound},
        {"aac", Exporter::tr("AAC Audio (M4A)"), "m4a", "aac", false, "audio", sound},
    };
}

// Families that share codec settings.
bool isProres(const QString &id) { return id == "prores" || id == "prores_lt" || id == "prores_4444" || id == "mxf_prores"; }
bool isDnx(const QString &id) { return id == "dnxhr" || id == "mxf_dnxhr"; }
bool isMpeg2(const QString &id) { return id == "mpeg2" || id == "mpeg2_dvd" || id == "mpeg2_bluray" || id == "mxf_xdcam"; }
bool isX264(const QString &id) { return id == "h264" || id == "h264_bluray"; }
// AVC-Intra 100: 10-bit 4:2:2, every frame a key frame.
bool isAvcIntra(const QString &id) { return id == "p2" || id == "mxf_avcintra"; }
bool isNvenc(const QString &id) { return id.endsWith("_nvenc"); }
bool isAmf(const QString &id) { return id.endsWith("_amf"); }
bool isQsv(const QString &id) { return id.endsWith("_qsv"); }
bool isVideoToolbox(const QString &id) { return id == "h264_videotoolbox" || id == "hevc_videotoolbox"; }
// A GPU encoder (NVIDIA, AMD, Intel or Apple), and the codec it makes:
// "h264", "hevc" or "av1"; empty for the others.
// VA-API on Linux, Media Foundation on Windows.
bool isVaapi(const QString &id) { return id == "h264_vaapi" || id == "hevc_vaapi" || id == "av1_vaapi"; }
bool isMf(const QString &id) { return id == "h264_mf" || id == "hevc_mf"; }
bool isGpuEncoder(const QString &id) { return isNvenc(id) || isAmf(id) || isQsv(id) || isVideoToolbox(id) || isVaapi(id) || isMf(id); }
QString gpuCodec(const QString &id) { return isGpuEncoder(id) ? id.section('_', 0, 0) : QString(); }
// Long-GOP codecs: key frame distance and bitrate control apply.
bool isLongGop(const QString &id)
{
    return isX264(id) || isGpuEncoder(id) || id == "hevc" || id == "av1" || id == "vp9" || isMpeg2(id) || id == "mpeg4" || id == "wmv";
}
bool takesInterlace(const QString &id)
{
    // Not h264_nvenc: it took woven frames and coded them progressive, and
    // cards from the RTX 20 series on have no interlaced encoding at all.
    return isX264(id) || isMpeg2(id) || isProres(id) || isDnx(id) || isAvcIntra(id);
}
bool takesHdr(const QString &id)
{
    return id == "hevc" || gpuCodec(id) == "hevc" || id == "av1" || gpuCodec(id) == "av1" || id == "vp9" || isProres(id) || isDnx(id)
           || id == "mxf_jpeg2000" || id == "cineform";
}

QString defaultProfile(const QString &id)
{
    if (isX264(id) || gpuCodec(id) == "h264")
        return "high";
    if (id == "hevc" || gpuCodec(id) == "hevc")
        return "main";
    if (id == "av1" || gpuCodec(id) == "av1")
        return "main8";
    if (id == "vp9")
        return "0";
    if (id == "prores_lt")
        return "lt";
    if (id == "prores_4444")
        return "4444";
    if (isProres(id))
        return "hq";
    if (isDnx(id))
        return "hq";
    if (id == "mxf_xdcam")
        return "422";
    if (isMpeg2(id))
        return "main";
    return {};
}

QString profileOf(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    return s.profile.isEmpty() ? defaultProfile(preset.id) : s.profile;
}

bool hdrSpace(const Exporter::Settings &s) { return s.colorSpace == "rec2100pq" || s.colorSpace == "rec2100hlg"; }
bool wideSpace(const Exporter::Settings &s) { return s.colorSpace != "rec709" && !s.colorSpace.isEmpty(); }

bool yuvFormat(const QString &pix) { return pix.startsWith("yuv") || pix.startsWith("p010") || pix.startsWith("p210") || pix.startsWith("ayuv") || pix.startsWith("nv12"); }

// Rate control as the user asked, falling back to quality when no bitrate is set.
QString modeOf(const Exporter::Settings &s)
{
    if (s.bitrateMode == "quality" || (s.bitrateMode.isEmpty() && s.videoKbps <= 0))
        return "quality";
    if (s.videoKbps <= 0)
        return "quality";
    return s.bitrateMode.isEmpty() ? "vbr1" : s.bitrateMode;
}

QString filterPath(QString path)
{
    // Inside a quoted filter option only a quote needs care.
    path.replace("\\", "/");
    path.replace("'", "'\\''");
    return "'" + path + "'";
}

// Export > Effects Tone Mapping and SDR Conform, as the compositor's
// override for HDR media; none when both are off.
std::optional<hdr::ToneMap> exportToneMap(const Exporter::Settings &s, const SequenceSettings &sequence)
{
    const bool method = !s.toneMapping.isEmpty();
    if (!s.effects || (!method && !s.sdrConform))
        return std::nullopt;
    hdr::ToneMap map;
    const QString name = method ? s.toneMapping
                         : hdr::workingTransfer(sequence.workingColorSpace) ? sequence.outputCurve()
                         : sequence.autoToneMap ? sequence.toneMapMethod : QString("clip");
    map.method = hdr::toneMapMethod(name);
    if (s.sdrConform) {
        map.gain = float(std::pow(2.0, std::clamp(s.sdrBrightness, -100.0, 100.0) / 50.0));
        map.contrast = float(std::clamp(s.sdrContrast, -100.0, 100.0) / 200.0);
        map.knee = float(std::clamp(s.sdrKnee, 30.0, 98.0) / 100.0);
    }
    return map;
}

// Field table for Settings <-> QVariantMap, so the two stay in step.
using Member = std::variant<int Exporter::Settings::*, double Exporter::Settings::*, bool Exporter::Settings::*,
                            QString Exporter::Settings::*>;
struct Field {
    const char *key;
    Member member;
};
const std::vector<Field> &fields()
{
    using S = Exporter::Settings;
    static const std::vector<Field> list{
        {"width", &S::width}, {"height", &S::height}, {"fpsNum", &S::fpsNum}, {"fpsDen", &S::fpsDen},
        {"quality", &S::quality}, {"bitrateMode", &S::bitrateMode}, {"videoKbps", &S::videoKbps}, {"maxKbps", &S::maxKbps},
        {"profile", &S::profile}, {"level", &S::level}, {"keyframeDistance", &S::keyframeDistance},
        {"fieldOrder", &S::fieldOrder}, {"pixelAspect", &S::pixelAspect}, {"maxDepth", &S::maxDepth},
        {"maxQuality", &S::maxQuality}, {"colorSpace", &S::colorSpace}, {"hdrWhite", &S::hdrWhite}, {"hdr10", &S::hdr10},
        {"masteringDisplay", &S::masteringDisplay}, {"masteringPeak", &S::masteringPeak}, {"maxCll", &S::maxCll},
        {"maxFall", &S::maxFall}, {"alpha", &S::alpha}, {"alphaOnly", &S::alphaOnly}, {"scaling", &S::scaling},
        {"cropLeft", &S::cropLeft}, {"cropTop", &S::cropTop}, {"cropRight", &S::cropRight}, {"cropBottom", &S::cropBottom},
        {"vr", &S::vr}, {"vrLayout", &S::vrLayout}, {"vrHorizontalFov", &S::vrHorizontalFov}, {"vrVerticalFov", &S::vrVerticalFov},
        {"audioCodec", &S::audioCodec}, {"audioKbps", &S::audioKbps}, {"sampleRate", &S::sampleRate}, {"channels", &S::channels},
        {"audioPrecedence", &S::audioPrecedence}, {"muxer", &S::muxer}, {"compatibility", &S::compatibility},
        {"captions", &S::captions}, {"captionFormat", &S::captionFormat}, {"captionFps", &S::captionFps},
        {"sidecarCaptions", &S::sidecarCaptions}, {"effects", &S::effects}, {"lut", &S::lut},
        {"imageOverlay", &S::imageOverlay}, {"imagePosition", &S::imagePosition}, {"imageSize", &S::imageSize},
        {"imageAbsolute", &S::imageAbsolute}, {"imagePixels", &S::imagePixels}, {"nameFormat", &S::nameFormat},
        {"namePrefix", &S::namePrefix}, {"nameSuffix", &S::nameSuffix}, {"nameOffsetX", &S::nameOffsetX},
        {"nameOffsetY", &S::nameOffsetY}, {"timecodeFormat", &S::timecodeFormat}, {"timecodeOffsetX", &S::timecodeOffsetX},
        {"timecodeOffsetY", &S::timecodeOffsetY},
        {"imageOpacity", &S::imageOpacity}, {"imageOffsetX", &S::imageOffsetX}, {"imageOffsetY", &S::imageOffsetY},
        {"nameOverlay", &S::nameOverlay}, {"namePosition", &S::namePosition}, {"nameSize", &S::nameSize},
        {"nameOpacity", &S::nameOpacity}, {"timecodeOverlay", &S::timecodeOverlay}, {"timecodePosition", &S::timecodePosition},
        {"timecodeSize", &S::timecodeSize}, {"timecodeOpacity", &S::timecodeOpacity}, {"timecodeSource", &S::timecodeSource},
        {"tuneSeconds", &S::tuneSeconds}, {"videoLimiter", &S::videoLimiter}, {"limiterLevel", &S::limiterLevel},
        {"toneMapping", &S::toneMapping}, {"sdrConform", &S::sdrConform}, {"sdrBrightness", &S::sdrBrightness},
        {"sdrContrast", &S::sdrContrast}, {"sdrKnee", &S::sdrKnee},
        {"audioDescription", &S::audioDescription}, {"contentCredentials", &S::contentCredentials},
        {"credentialsAuthor", &S::credentialsAuthor}, {"credentialsCert", &S::credentialsCert}, {"credentialsKey", &S::credentialsKey},
        {"loudness", &S::loudness}, {"loudnessTarget", &S::loudnessTarget}, {"loudnessTolerance", &S::loudnessTolerance},
        {"truePeak", &S::truePeak}, {"metadata", &S::metadata}, {"title", &S::title}, {"author", &S::author},
        {"copyright", &S::copyright}, {"description", &S::description}, {"markers", &S::markers},
        {"startTimecode", &S::startTimecode}, {"usePreviews", &S::usePreviews}, {"useProxies", &S::useProxies},
        {"importIntoProject", &S::importIntoProject}, {"ftp", &S::ftp}, {"ftpServer", &S::ftpServer},
        {"ftpPort", &S::ftpPort}, {"ftpDirectory", &S::ftpDirectory}, {"ftpUser", &S::ftpUser},
        {"ftpPassword", &S::ftpPassword}, {"ftpRetries", &S::ftpRetries}, {"ftpDeleteLocal", &S::ftpDeleteLocal}};
    return list;
}

}

namespace {
// Set once the encoder list (ffmpeg -encoders, and the GPU encoder trials)
// is known; until then the interface lists no presets rather than wait.
std::atomic<bool> g_presetsKnown{false};
}

Exporter::Exporter(QObject *parent)
    : QObject(parent)
{
    // Finding out which encoders this ffmpeg and GPU can use takes a moment:
    // on a worker while the window loads; `presets` follows when it's known.
    QPointer<Exporter> self(this);
    processPool()->start([self] {
        availablePresets();
        g_presetsKnown = true;
        QMetaObject::invokeMethod(qApp, [self] {
            if (self)
                emit self->presetsChanged();
        }, Qt::QueuedConnection);
    });
}

Exporter::~Exporter()
{
    m_cancel = true;
    // A preview still rendering sees it's stale and stops; the pool waits.
    m_previewLatest->store(-1);
    if (m_previewPool) {
        m_previewPool->clear();
        m_previewPool->clear();
        m_previewPool->waitForDone(300);
        delete m_previewPool;
    }
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
}

QList<Exporter::Preset> Exporter::availablePresets()
{
    // The encoders are known once (function-local statics); outside the
    // table's lock, since finding them out may take seconds.
    const QSet<QString> &encoders = encoderCache();
    const QSet<QString> &hardware = workingHardwareEncoders();
    QMutexLocker lock(&presetTablesMutex());
    PresetTables &tables = presetTables();
    if (!tables.availableMade) {
        for (const Preset &preset : std::as_const(tables.all))
            if (encoders.contains(preset.encoder) && (!preset.hardware || hardware.contains(preset.encoder)))
                tables.available.append(preset);
        tables.availableMade = true;
    }
    return tables.available;
}

Exporter::Preset Exporter::presetById(const QString &id)
{
    QMutexLocker lock(&presetTablesMutex());
    const PresetTables &tables = presetTables();
    const int at = tables.byId.value(id, -1);
    return at >= 0 ? tables.all[at] : Preset{};
}

Exporter::Settings Exporter::Settings::fromMap(const QVariantMap &map)
{
    Settings s;
    for (const Field &f : fields()) {
        if (!map.contains(f.key))
            continue;
        const QVariant v = map.value(f.key);
        std::visit([&](auto member) {
            using T = std::remove_reference_t<decltype(s.*member)>;
            if constexpr (std::is_same_v<T, int>)
                s.*member = v.toInt();
            else if constexpr (std::is_same_v<T, double>)
                s.*member = v.toDouble();
            else if constexpr (std::is_same_v<T, bool>)
                s.*member = v.toBool();
            else
                s.*member = v.toString();
        }, f.member);
    }
    s.width = qMax(0, s.width) / 2 * 2; // 4:2:0 needs even sizes
    s.height = qMax(0, s.height) / 2 * 2;
    s.fpsDen = qMax(1, s.fpsDen);
    s.videoKbps = qMax(0, s.videoKbps);
    s.maxKbps = qMax(0, s.maxKbps);
    s.audioKbps = qBound(32, s.audioKbps, 640);
    s.sampleRate = QList<int>{32000, 44100, 48000, 96000}.contains(s.sampleRate) ? s.sampleRate : 48000;
    s.channels = s.channels == 1 ? 1 : std::clamp(s.channels, 2, 32); // 6 is 5.1; more, a Multichannel sequence's
    s.keyframeDistance = qBound(0, s.keyframeDistance, 1000);
    s.hdrWhite = qBound(80, s.hdrWhite, 1000);
    s.limiterLevel = qBound(90.0, s.limiterLevel, 109.0);
    s.cropLeft = qMax(0, s.cropLeft);
    s.cropTop = qMax(0, s.cropTop);
    s.cropRight = qMax(0, s.cropRight);
    s.cropBottom = qMax(0, s.cropBottom);
    if (s.sidecarCaptions && s.captions == "keep") {
        s.captions = "sidecar";
        s.captionFormat = "srt";
    }
    if (!captionexport::formats().contains(s.captionFormat))
        s.captionFormat = "srt";
    s.ftpPort = qBound(1, s.ftpPort, 65535);
    s.ftpRetries = qBound(0, s.ftpRetries, 10);
    s.ignoreEffectProblems = map.value("ignoreEffectProblems").toBool();
    return s;
}

QVariantMap Exporter::Settings::toMap() const
{
    QVariantMap map;
    for (const Field &f : fields())
        std::visit([&](auto member) { map.insert(f.key, QVariant::fromValue(this->*member)); }, f.member);
    return map;
}

QString Exporter::pixelFormat(const Preset &preset, const Settings &s, bool encoderInput)
{
    const QString id = preset.id, profile = profileOf(preset, s);
    const bool deep = wideSpace(s) || s.maxDepth;
    if (isAvcIntra(id))
        return "yuv422p10le"; // AVC-Intra 100 is 10-bit 4:2:2
    if (isX264(id))
        return profile == "high10" ? "yuv420p10le" : profile == "high422" ? "yuv422p" : "yuv420p";
    if (id == "h264_nvenc")
        return "yuv420p";
    if (isMf(id))
        return "nv12"; // 8-bit only through Media Foundation
    // AMD, Intel, Apple and VA-API take NV12, and P010 for 10-bit.
    if (isAmf(id) || isQsv(id) || isVideoToolbox(id) || isVaapi(id)) {
        const bool tenBit = gpuCodec(id) == "hevc" ? profile == "main10" || hdrSpace(s)
                          : gpuCodec(id) == "av1" ? profile == "main10" || deep : false;
        return tenBit ? "p010le" : "nv12";
    }
    if (id == "hevc")
        return profile == "main422-10" ? "yuv422p10le" : profile == "main10" || hdrSpace(s) ? "yuv420p10le" : "yuv420p";
    if (id == "hevc_nvenc")
        return profile == "main10" || hdrSpace(s) ? "p010le" : "yuv420p";
    if (id == "av1")
        return profile == "main10" || deep ? "yuv420p10le" : "yuv420p";
    if (id == "av1_nvenc")
        return profile == "main10" || deep ? "p010le" : "yuv420p";
    if (id == "vp9")
        return s.alpha ? "yuva420p" : profile == "2" || hdrSpace(s) ? "yuv420p10le" : "yuv420p";
    if (encoderInput && isProres(id) && id != "mxf_prores" && ff::proresHardwareActive())
        return profile.startsWith("4444") ? "ayuv64le" : "p210le"; // VideoToolbox's input formats
    if (isProres(id))
        return profile.startsWith("4444") ? (s.alpha && !s.alphaOnly ? "yuva444p10le" : "yuv444p10le") : "yuv422p10le";
    if (isDnx(id))
        return profile == "444" ? "yuv444p10le" : profile == "hqx" ? "yuv422p10le" : "yuv422p";
    if (id == "mxf_jpeg2000")
        return "yuv422p10le";
    if (id == "cineform")
        return s.alpha && !s.alphaOnly ? "gbrap12le" : "yuv422p10le";
    if (id == "qt_animation")
        return s.alpha && !s.alphaOnly ? "argb" : "rgb24";
    if (id == "qt_png")
        return s.alpha && !s.alphaOnly ? "rgba" : "rgb24";
    if (isMpeg2(id))
        return profile == "422" ? "yuv422p" : "yuv420p";
    if (id == "mpeg4" || id == "wmv")
        return "yuv420p";
    if (id == "png")
        return s.alpha && !s.alphaOnly ? (s.maxDepth ? "rgba64be" : "rgba") : s.maxDepth ? "rgb48be" : "rgb24";
    if (id == "jpeg")
        return "yuvj444p";
    if (id == "tiff")
        return s.alpha && !s.alphaOnly ? (s.maxDepth ? "rgba64le" : "rgba") : s.maxDepth ? "rgb48le" : "rgb24";
    if (id == "targa")
        return s.alpha && !s.alphaOnly ? "bgra" : "bgr24";
    if (id == "bmp")
        return "bgr24";
    if (id == "dpx")
        return s.maxDepth ? "rgb48le" : "rgb24";
    if (id == "exr")
        return s.alpha && !s.alphaOnly ? "gbrapf32le" : "gbrpf32le";
    return {};
}

QString Exporter::videoFilters(const Preset &preset, const Settings &s, QSize output, QSize rendered, bool yuvInput)
{
    QStringList chain;
    if (rendered.isValid() && rendered != output)
        chain << QString("scale=%1:%2:flags=lanczos").arg(output.width()).arg(output.height());
    if (s.effects && !s.lut.isEmpty() && !s.alphaOnly)
        chain << "lut3d=file=" + filterPath(s.lut) + ":interp=tetrahedral";
    if (s.alphaOnly)
        chain << "alphaextract";
    if (s.fieldOrder != "progressive" && takesInterlace(preset.id))
        chain << QString("tinterlace=mode=%1").arg(s.fieldOrder == "upper" ? "interleave_top" : "interleave_bottom")
              << QString("setfield=%1").arg(s.fieldOrder == "upper" ? "tff" : "bff");
    const QString pix = pixelFormat(preset, s);
    if (yuvFormat(pix) && preset.id != "jpeg") {
        if (yuvInput) {
            // Converted already (rgbaToNv12, hdrToYuv420p10).
        } else if (s.hdrFrames && hdrSpace(s) && takesHdr(preset.id)) {
            // Already the HDR signal in Rec. 2020: only RGB to YUV.
            const QString transfer = s.colorSpace == "rec2100pq" ? "smpte2084" : "arib-std-b67";
            chain << "format=gbrpf32le"
                  << QString("zscale=rangein=full:primariesin=2020:transferin=%1:matrixin=gbr:primaries=2020:transfer=%1"
                             ":matrix=2020_ncl:range=limited").arg(transfer);
        } else if (wideSpace(s) && takesHdr(preset.id)) {
            const QString transfer = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "2020_10";
            chain << "format=gbrpf32le"
                  << QString("zscale=rangein=full:primariesin=709:transferin=709:matrixin=gbr:primaries=2020:transfer=%1"
                             ":matrix=2020_ncl:range=limited:npl=%2").arg(transfer).arg(s.hdrWhite);
        } else {
            chain << "scale=out_color_matrix=bt709:out_range=tv";
        }
        if (s.effects && s.videoLimiter) {
            // Broadcast safe: luma from black to the clip level, chroma in its legal range.
            const int white = qMin(65535, int(std::lround((16 + 219 * s.limiterLevel / 100) * 256)));
            chain << "format=yuv444p16le" << QString("limiter=min=%1:max=%2:planes=1").arg(16 * 256).arg(white)
                  << QString("limiter=min=%1:max=%2:planes=6").arg(16 * 256).arg(240 * 256);
        }
    } else if (s.effects && s.videoLimiter) {
        // RGB formats: keep every channel inside 16..235 scaled by the level.
        const int white = qMin(255, int(std::lround(16 + 219 * s.limiterLevel / 100)));
        chain << "format=gbrp" << QString("limiter=min=16:max=%1").arg(white);
    }
    if (preset.id == "exr" && !s.alphaOnly) {
        // EXR is scene-linear by definition: undo the display encoding
        // (sRGB curve) at 16 bits before the float conversion, or every
        // compositor reads the frames washed out.
        const QString curve = "if(lte(val\\,0.04045*maxval)\\,val/12.92\\,pow((val/maxval+0.055)/1.055\\,2.4)*maxval)";
        chain << (s.alpha ? "format=rgba64le" : "format=rgb48le") << QString("lutrgb=r=%1:g=%1:b=%1").arg(curve);
    }
    if (!pix.isEmpty() && preset.id != "gif")
        chain << "format=" + pix;
    const bool toVaapi = isVaapi(preset.id);
    // Tag the frames too: FFmpeg 7.1 and later take an encoder's color tags
    // from the frames it gets, over the -color_* output options.
    if (yuvFormat(pix) && preset.id != "jpeg") {
        if (wideSpace(s) && takesHdr(preset.id)) {
            const QString trc = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "bt2020-10";
            chain << "setparams=range=tv:color_primaries=bt2020:color_trc=" + trc + ":colorspace=bt2020nc";
        } else {
            chain << "setparams=range=tv:color_primaries=bt709:color_trc=bt709:colorspace=bt709";
        }
    }
    // VA-API encodes surfaces, not frames in memory: uploaded last, tagged.
    if (toVaapi)
        chain << "hwupload";
    if (preset.id == "gif")
        return (chain.isEmpty() ? QString() : chain.join(',') + ",")
               + "split[a][b];[a]palettegen=stats_mode=diff" + (s.alpha ? ":reserve_transparent=1" : ":reserve_transparent=0")
               + "[p];[b][p]paletteuse=dither=bayer:bayer_scale=4" + (s.alpha ? ":alpha_threshold=128" : "");
    return chain.join(',');
}

void Exporter::rgbaToNv12(const uchar *rgba, QSize size, uchar *nv12)
{
    const int w = size.width(), h = size.height();
    const qsizetype stride = qsizetype(w) * 4;
    uchar *chroma = nv12 + qsizetype(w) * h;
    // Exact 16-bit integer fixed-point BT.709 studio swing (matches nv12.frag to +/-1 LSB,
    // zero floating-point ops, auto-vectorizes cleanly across rows).
    parallelFor(h / 2, qint64(w) * h, [&](int from, int to) {
        for (int r = from; r < to; ++r) {
            for (int y = 2 * r; y < 2 * r + 2; ++y) {
                const uchar *in = rgba + qsizetype(y) * stride;
                uchar *out = nv12 + qsizetype(y) * w;
                for (int x = 0; x < w; ++x, in += 4)
                    out[x] = uchar((11966 * in[0] + 40254 * in[1] + 4064 * in[2] + (16 << 16) + 32768) >> 16);
            }
            const uchar *top = rgba + qsizetype(2 * r) * stride, *bottom = top + stride;
            uchar *out = chroma + qsizetype(r) * w;
            for (int x = 0; x < w; x += 2) {
                const int o = x * 4;
                const int r4 = top[o] + top[o + 4] + bottom[o] + bottom[o + 4];
                const int g4 = top[o + 1] + top[o + 5] + bottom[o + 1] + bottom[o + 5];
                const int b4 = top[o + 2] + top[o + 6] + bottom[o + 2] + bottom[o + 6];
                const int u = 128 + ((-1649 * r4 - 5549 * g4 + 7198 * b4 + 32768) >> 16);
                const int v = 128 + ((7198 * r4 - 6538 * g4 - 660 * b4 + 32768) >> 16);
                out[x] = uchar(std::clamp(u, 0, 255));
                out[x + 1] = uchar(std::clamp(v, 0, 255));
            }
        }
    });
}

namespace {
// Fixed point: 2^21 over full-range 16 bits, to 10-bit narrow range, Rec. 2020
// non-constant luminance (Kr 0.2627, Kb 0.0593). Under a tenth of a step off.
constexpr double kTo10 = 2097152.0 / 65535;
constexpr int kLumaR = int(0.2627 * 876 * kTo10 + 0.5), kLumaB = int(0.0593 * 876 * kTo10 + 0.5),
              kLumaG = int(876 * kTo10 + 0.5) - kLumaR - kLumaB;
constexpr int kHalf = int(448 * kTo10 + 0.5); // blue in Cb, red in Cr
constexpr int kCbR = int(0.2627 / 0.9407 * 448 * kTo10 + 0.5), kCbG = kHalf - kCbR;
constexpr int kCrB = int(0.0593 / 0.7373 * 448 * kTo10 + 0.5), kCrG = kHalf - kCrB;

A1_WIDE_LOOP void lumaRow(const quint16 *__restrict in, quint16 *__restrict out, int w)
{
    for (int x = 0; x < w; ++x)
        out[x] = quint16((kLumaR * int(in[x * 4]) + kLumaG * int(in[x * 4 + 1]) + kLumaB * int(in[x * 4 + 2]) + (64 << 21) + (1 << 20)) >> 21);
}

// Chroma of two rows, on every other column: the sample and its two
// neighbours, 1 2 1 (sited left, as HDR10 and HLG streams are read).
A1_WIDE_LOOP void chromaRow(const quint16 *__restrict top, const quint16 *__restrict bottom, quint16 *__restrict cb, quint16 *__restrict cr,
                            int from, int to)
{
    for (int i = from; i < to; ++i) {
        const int o = i * 8;
        const int r = (top[o - 4] + 2 * top[o] + top[o + 4] + bottom[o - 4] + 2 * bottom[o] + bottom[o + 4] + 4) >> 3;
        const int g = (top[o - 3] + 2 * top[o + 1] + top[o + 5] + bottom[o - 3] + 2 * bottom[o + 1] + bottom[o + 5] + 4) >> 3;
        const int b = (top[o - 2] + 2 * top[o + 2] + top[o + 6] + bottom[o - 2] + 2 * bottom[o + 2] + bottom[o + 6] + 4) >> 3;
        cb[i] = quint16(512 + ((kHalf * b - kCbR * r - kCbG * g + (1 << 20)) >> 21));
        cr[i] = quint16(512 + ((kHalf * r - kCrB * b - kCrG * g + (1 << 20)) >> 21));
    }
}
}

void Exporter::hdrToYuv420p10(const quint16 *rgba, QSize size, quint16 *yuv)
{
    const int w = size.width(), h = size.height();
    const qsizetype stride = qsizetype(w) * 4;
    quint16 *const blue = yuv + qsizetype(w) * h, *const red = blue + qsizetype(w / 2) * (h / 2);
    parallelFor(h / 2, qint64(w) * h, [&](int first, int last) {
        for (int r = first; r < last; ++r) {
            const quint16 *top = rgba + stride * (2 * r), *bottom = top + stride;
            lumaRow(top, yuv + qsizetype(w) * (2 * r), w);
            lumaRow(bottom, yuv + qsizetype(w) * (2 * r + 1), w);
            quint16 *cb = blue + qsizetype(w / 2) * r, *cr = red + qsizetype(w / 2) * r;
            // The first column has no left neighbour: itself again.
            quint16 edge[2][12];
            for (int k = 0; k < 12; ++k) {
                edge[0][k] = top[k < 4 ? k : k - 4];
                edge[1][k] = bottom[k < 4 ? k : k - 4];
            }
            chromaRow(edge[0] + 4, edge[1] + 4, cb, cr, 0, 1);
            chromaRow(top, bottom, cb, cr, 1, w / 2);
        }
    });
}

bool Exporter::hdrYuvFits(const Preset &preset, const Settings &s, QSize output, QSize rendered)
{
    if (!s.hdrFrames || !hdrSpace(s) || !takesHdr(preset.id) || isVaapi(preset.id))
        return false;
    const QString pix = pixelFormat(preset, s);
    if (pix != "yuv420p10le" && pix != "p010le")
        return false;
    if (s.alpha || s.alphaOnly || s.fieldOrder != "progressive" || rendered != output || rendered.width() % 2 || rendered.height() % 2)
        return false;
    if (s.cropLeft + s.cropTop + s.cropRight + s.cropBottom > 0)
        return false;
    if (s.effects && (!s.lut.isEmpty() || s.videoLimiter || !s.imageOverlay.isEmpty() || !s.nameOverlay.isEmpty() || s.timecodeOverlay))
        return false;
    return QSysInfo::ByteOrder == QSysInfo::LittleEndian;
}

bool Exporter::nv12Fits(const Preset &preset, const Settings &s, QSize output, QSize rendered)
{
    const bool forced = qEnvironmentVariableIntValue("A1EDIT_GPU_NV12") > 0;
    if (!forced && !isGpuEncoder(preset.id))
        return false;
    if (isVaapi(preset.id) || preset.id == "jpeg" || preset.id == "gif")
        return false;
    const QString pix = pixelFormat(preset, s);
    if (pix != "nv12" && pix != "yuv420p")
        return false;
    if (s.alpha || s.alphaOnly || s.maxDepth || s.hdrFrames || wideSpace(s))
        return false;
    if (s.fieldOrder != "progressive" || rendered != output || rendered.width() % 2 || rendered.height() % 2)
        return false;
    if (s.cropLeft + s.cropTop + s.cropRight + s.cropBottom > 0)
        return false;
    if (s.effects && (!s.lut.isEmpty() || s.videoLimiter || !s.imageOverlay.isEmpty() || !s.nameOverlay.isEmpty() || s.timecodeOverlay))
        return false;
    return true;
}

namespace {

QStringList videoArguments(const Exporter::Preset &preset, const Exporter::Settings &s, int pass, const QString &passLog)
{
    const QString id = preset.id, profile = profileOf(preset, s), mode = modeOf(s);
    // Quality steps from Draft to Best, per encoder's own scale.
    const int q = s.quality == "draft" ? 0 : s.quality == "good" ? 1 : s.quality == "best" ? 3 : 2;
    const QString kbps = QString::number(s.videoKbps) + "k";
    const int ceiling = s.maxKbps > s.videoKbps ? s.maxKbps : s.videoKbps * 3 / 2;
    const QString maxrate = QString::number(mode == "cbr" ? s.videoKbps : ceiling) + "k";
    const QString buffer = QString::number(mode == "cbr" ? s.videoKbps : ceiling * 2) + "k";
    QStringList a, x264, x265, svt;
    auto rateControl = [&](const QStringList &byQuality, bool takesMinrate = true) {
        if (mode == "quality") {
            a += byQuality;
            return;
        }
        a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (mode == "cbr" && takesMinrate)
            a += QStringList{"-minrate", kbps};
    };
    auto twoPass = [&] {
        if (pass > 0 && mode == "vbr2")
            a += QStringList{"-pass", QString::number(pass), "-passlogfile", passLog};
    };

    if (isNvenc(id)) {
        const int cq[] = {30, 25, id == "h264_nvenc" ? 19 : 23, 16};
        a += QStringList{"-c:v", preset.encoder, "-preset", q >= 2 ? "p5" : "p3", "-rc", mode == "cbr" ? "cbr" : "vbr"};
        if (mode == "quality")
            a += QStringList{"-cq", QString::number(cq[q]), "-b:v", "0"};
        else
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (mode == "vbr2")
            a += QStringList{"-multipass", "fullres"};
        if (id == "h264_nvenc")
            a += QStringList{"-profile:v", profile};
        else if (id == "hevc_nvenc")
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
        if (!s.level.isEmpty() && id != "av1_nvenc")
            a += QStringList{"-level", s.level};
    } else if (isAmf(id)) {
        // AMD AMF. Constant QP for quality (AV1's scale runs to 255).
        const QString codec = gpuCodec(id);
        const int qp264[] = {30, 26, 22, 18}, qpAv1[] = {150, 120, 96, 72};
        const QString qp = QString::number(codec == "av1" ? qpAv1[q] : qp264[q]);
        a += QStringList{"-c:v", preset.encoder, "-usage", "transcoding", "-quality", q >= 2 ? "quality" : q == 0 ? "speed" : "balanced"};
        if (mode == "quality")
            a += QStringList{"-rc", "cqp", "-qp_i", qp, "-qp_p", qp};
        else
            a += QStringList{"-rc", mode == "cbr" ? "cbr" : "vbr_peak", "-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (codec == "h264")
            a += QStringList{"-profile:v", profile == "baseline" ? "constrained_baseline" : profile};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
    } else if (isQsv(id)) {
        // Intel Quick Sync. ICQ (global_quality) for quality.
        const QString codec = gpuCodec(id);
        const int icq[] = {30, 26, 22, 18};
        a += QStringList{"-c:v", preset.encoder, "-preset", q >= 2 ? "slow" : q == 0 ? "veryfast" : "medium"};
        if (mode == "quality")
            a += QStringList{"-global_quality", QString::number(icq[q])};
        else
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (codec == "h264")
            a += QStringList{"-profile:v", profile};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
    } else if (isVaapi(id)) {
        // VA-API. Constant QP for quality (AV1's scale runs to 255).
        const QString codec = gpuCodec(id);
        const int qp264[] = {30, 26, 22, 18}, qpAv1[] = {150, 120, 96, 72};
        a += QStringList{"-c:v", preset.encoder};
        if (mode == "quality")
            a += QStringList{"-rc_mode", "CQP", "-qp", QString::number(codec == "av1" ? qpAv1[q] : qp264[q])};
        else
            a += QStringList{"-rc_mode", mode == "cbr" ? "CBR" : "VBR", "-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (codec == "h264")
            a += QStringList{"-profile:v", profile == "baseline" ? "constrained_baseline" : profile};
        else if (codec == "hevc")
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
    } else if (isMf(id)) {
        // Media Foundation, the GPU's encoder only. Quality runs 0 to 100.
        const int quality[] = {50, 62, 74, 86};
        a += QStringList{"-c:v", preset.encoder, "-hw_encoding", "1"};
        if (mode == "quality")
            a += QStringList{"-rate_control", "quality", "-quality", QString::number(quality[q])};
        else
            a += QStringList{"-rate_control", mode == "cbr" ? "cbr" : "pc_vbr", "-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        if (gpuCodec(id) == "hevc")
            a += QStringList{"-tag:v", "hvc1"};
    } else if (isVideoToolbox(id)) {
        // Apple VideoToolbox. Constant quality on Apple Silicon; an Intel
        // Mac's encoder has none, so quality there is a bitrate by size.
        const QString codec = gpuCodec(id);
        a += QStringList{"-c:v", preset.encoder, "-allow_sw", "0", "-realtime", "0"};
        if (mode == "quality" && workingHardwareEncoders().contains(id + "#quality")) {
            const int vq[] = {45, 55, 65, 75};
            a += QStringList{"-q:v", QString::number(vq[q])};
        } else if (mode == "quality") {
            // Megabits for 1080p30 at each step, scaled by pixels and frame rate.
            const double mbps[] = {6, 10, 16, 24};
            const double pixels = s.width > 0 && s.height > 0 ? double(s.width) * s.height : 1920.0 * 1080;
            const double fps = s.fpsNum > 0 && s.fpsDen > 0 ? double(s.fpsNum) / s.fpsDen : 30;
            const double scale = (pixels / (1920.0 * 1080)) * std::clamp(fps / 30, 0.5, 2.0) * (codec == "hevc" ? 0.7 : 1.0);
            a += QStringList{"-b:v", QString::number(qRound(mbps[q] * 1000 * scale)) + "k"};
        } else {
            a += QStringList{"-b:v", kbps, "-maxrate", maxrate, "-bufsize", buffer};
        }
        if (codec == "h264")
            a += QStringList{"-profile:v", profile};
        else
            a += QStringList{"-profile:v", profile == "main10" || hdrSpace(s) ? "main10" : "main", "-tag:v", "hvc1"};
    } else if (isX264(id)) {
        const int crf[] = {28, 23, 18, 15};
        a += QStringList{"-c:v", "libx264", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateControl({"-crf", QString::number(crf[q])}, false);
        if (mode == "cbr")
            x264 << "nal-hrd=cbr" << "force-cfr=1";
        twoPass();
        a += QStringList{"-profile:v", profile};
        if (id == "h264_bluray") {
            // Blu-ray: level 4.1, short GOPs, HRD signaling, AUDs.
            x264 << "bluray-compat=1" << "aud=1" << "nal-hrd=vbr" << "b-pyramid=strict" << "slices=4";
            a += QStringList{"-level", "4.1"};
            if (mode == "quality")
                a += QStringList{"-maxrate", "40000k", "-bufsize", "30000k"};
        } else if (!s.level.isEmpty()) {
            a += QStringList{"-level", s.level};
        }
        if (s.fieldOrder != "progressive")
            x264 << "interlaced=1" << (s.fieldOrder == "upper" ? "tff=1" : "bff=1");
    } else if (id == "hevc") {
        const int crf[] = {30, 26, 22, 18};
        a += QStringList{"-c:v", "libx265", "-preset", q == 3 ? "slow" : q == 0 ? "veryfast" : "medium"};
        rateControl({"-crf", QString::number(crf[q])}, false);
        if (mode == "cbr")
            x265 << QString("vbv-maxrate=%1").arg(s.videoKbps) << QString("vbv-bufsize=%1").arg(s.videoKbps) << "strict-cbr=1";
        if (pass > 0 && mode == "vbr2")
            x265 << QString("pass=%1").arg(pass) << "stats=" + QString(passLog + ".x265").replace(":", "\\:"); // x265-params splits on ":" (C:/ on Windows)
        a += QStringList{"-profile:v", profile == "main10" || (hdrSpace(s) && profile == "main") ? "main10" : profile, "-tag:v", "hvc1"};
        if (!s.level.isEmpty())
            x265 << "level-idc=" + s.level;
        if (s.hdr10 && hdrSpace(s)) {
            // x265 wants primaries in 0.00002 steps and luminance in 0.0001 nits.
            const QString display = s.masteringDisplay == "rec2020"
                ? "G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)"
                : "G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)";
            x265 << "hdr10=1" << "repeat-headers=1"
                 << QString("master-display=%1L(%2,1)").arg(display).arg(qint64(s.masteringPeak) * 10000)
                 << QString("max-cll=%1,%2").arg(s.maxCll).arg(s.maxFall);
        }
        x265 << "log-level=error";
    } else if (id == "av1") {
        const int crf[] = {42, 36, 30, 24};
        a += QStringList{"-c:v", "libsvtav1", "-preset", q == 3 ? "5" : q == 0 ? "10" : "7"};
        if (mode == "quality") {
            a += QStringList{"-crf", QString::number(crf[q])};
        } else {
            a += QStringList{"-b:v", kbps};
            // CBR is SVT-AV1's own rate control 2 (it lands within a percent),
            // which newer SVT-AV1 allows only in its low-delay prediction
            // structure (random access refuses to open); without it the
            // bitrate is VBR. VBR's one pass settles over keyframe intervals:
            // a 2 s one (rather than 161 frames) keeps it nearer the target
            // on short exports.
            if (mode == "cbr")
                svt << "rc=2" << "pred-struct=1";
            else if (s.keyframeDistance <= 0)
                svt << "keyint=2s";
        }
        if (s.hdr10 && hdrSpace(s)) {
            const QString display = s.masteringDisplay == "rec2020"
                ? "G(0.170,0.797)B(0.131,0.046)R(0.708,0.292)WP(0.3127,0.3290)"
                : "G(0.265,0.690)B(0.150,0.060)R(0.680,0.320)WP(0.3127,0.3290)";
            svt << QString("mastering-display=%1L(%2,0.0001)").arg(display).arg(s.masteringPeak)
                << QString("content-light=%1,%2").arg(s.maxCll).arg(s.maxFall);
        }
    } else if (id == "vp9") {
        const int crf[] = {40, 35, 31, 24};
        a += QStringList{"-c:v", "libvpx-vp9", "-row-mt", "1", "-deadline", q == 3 ? "good" : "realtime", "-cpu-used", q == 3 ? "2" : "5"};
        if (mode == "quality")
            a += QStringList{"-crf", QString::number(crf[q]), "-b:v", "0"};
        else
            rateControl({});
        twoPass();
        a += QStringList{"-profile:v", s.alpha ? "0" : profile == "2" || hdrSpace(s) ? "2" : "0"};
        if (s.alpha)
            a += QStringList{"-auto-alt-ref", "0"};
    } else if (isProres(id)) {
        // FFmpeg 9 can't mux VideoToolbox ProRes into MXF: software there.
        const QStringList prores = ff::proresArguments(profile, Exporter::pixelFormat(preset, s), id != "mxf_prores");
        a += prores.mid(0, prores.indexOf("-pix_fmt")); // the pixel format is set with the others
        if (prores.contains("prores_ks") && profile.startsWith("4444") && s.alpha)
            a += QStringList{"-alpha_bits", "16"};
    } else if (isDnx(id)) {
        a += QStringList{"-c:v", "dnxhd", "-profile:v", "dnxhr_" + profile};
    } else if (isAvcIntra(id)) {
        // AVC-Intra 100: libx264 fixes the bitrate and GOP for the class.
        a += QStringList{"-c:v", "libx264", "-avcintra-class", "100"};
        if (s.fieldOrder != "progressive")
            a += QStringList{"-flags", "+ilme+ildct", "-x264-params", s.fieldOrder == "upper" ? "tff=1" : "bff=1"};
    } else if (id == "mxf_xdcam") {
        // XDCAM HD 422: 50 Mbps constant, 4:2:2 long GOP.
        a += QStringList{"-c:v", "mpeg2video", "-b:v", "50000k", "-minrate", "50000k", "-maxrate", "50000k",
                         "-bufsize", "17825792", "-rc_init_occupancy", "17825792", "-intra_vlc", "1",
                         "-non_linear_quant", "1", "-qmin", "1", "-qmax", "12", "-dc", "10", "-bf", "2", "-profile:v", "0", "-level:v", "2"};
        if (s.keyframeDistance <= 0)
            a += QStringList{"-g", "12"};
    } else if (isMpeg2(id)) {
        const int qscale[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mpeg2video"};
        if (id == "mpeg2_dvd") {
            const int rate = mode == "quality" ? 6000 : qMin(s.videoKbps, 9000);
            a += QStringList{"-b:v", QString::number(rate) + "k", "-maxrate", "9000k", "-minrate", "0", "-bufsize", "1835k",
                             "-packetsize", "2048", "-muxrate", "10080000"};
            if (s.keyframeDistance <= 0)
                a += QStringList{"-g", "15"};
        } else if (id == "mpeg2_bluray") {
            const int rate = mode == "quality" ? 25000 : qMin(s.videoKbps, 38000);
            a += QStringList{"-b:v", QString::number(rate) + "k", "-maxrate", "40000k", "-bufsize", "9781k"};
            if (s.keyframeDistance <= 0)
                a += QStringList{"-g", "15"};
        } else {
            rateControl({"-q:v", QString::number(qscale[q])});
        }
        twoPass();
        if (profile == "422")
            a += QStringList{"-profile:v", "0"};
        if (s.level == "main")
            a += QStringList{"-level:v", "8"};
        else if (s.level == "high")
            a += QStringList{"-level:v", "4"};
        if (s.fieldOrder != "progressive")
            a += QStringList{"-flags", "+ilme+ildct", "-field_order", s.fieldOrder == "upper" ? "tt" : "bb"};
    } else if (id == "mpeg4") {
        const int qscale[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mpeg4", "-tag:v", "mp4v"};
        rateControl({"-q:v", QString::number(qscale[q])});
        twoPass();
    } else if (id == "wmv") {
        a += QStringList{"-c:v", "wmv2", "-b:v", mode == "quality" ? QString::number(QList<int>{2000, 5000, 10000, 16000}[q]) + "k" : kbps};
    } else if (id == "cineform") {
        a += QStringList{"-c:v", "cfhd", "-quality", q == 3 ? "film3+" : q == 2 ? "film1" : q == 1 ? "high" : "medium"};
    } else if (id == "qt_animation") {
        a += QStringList{"-c:v", "qtrle"};
    } else if (id == "qt_png" || id == "png") {
        a += QStringList{"-c:v", "png"};
    } else if (id == "mxf_jpeg2000") {
        a += QStringList{"-c:v", "libopenjpeg", "-compression_level", QString::number(QList<int>{40, 20, 10, 0}[q])};
    } else if (id == "jpeg") {
        const int quality[] = {8, 5, 3, 2};
        a += QStringList{"-c:v", "mjpeg", "-q:v", QString::number(quality[q])};
    } else if (id == "tiff") {
        a += QStringList{"-c:v", "tiff", "-compression_algo", "lzw"};
    } else if (id == "targa" || id == "bmp" || id == "dpx" || id == "exr") {
        a += QStringList{"-c:v", preset.encoder};
        if (id == "exr")
            a += QStringList{"-compression", "zip1"};
    } else if (id == "gif") {
        a += QStringList{"-loop", "0"};
    }

    if (isLongGop(id) && s.keyframeDistance > 0)
        a += QStringList{"-g", QString::number(s.keyframeDistance)};
    if (!x264.isEmpty())
        a += QStringList{"-x264-params", x264.join(':')};
    if (!x265.isEmpty())
        a += QStringList{"-x265-params", x265.join(':')};
    if (!svt.isEmpty())
        a += QStringList{"-svtav1-params", svt.join(':')};

    // Tag what the pixels are.
    const QString pix = Exporter::pixelFormat(preset, s);
    if (yuvFormat(pix) && id != "jpeg") {
        if (wideSpace(s) && takesHdr(id)) {
            const QString trc = s.colorSpace == "rec2100pq" ? "smpte2084" : s.colorSpace == "rec2100hlg" ? "arib-std-b67" : "bt2020-10";
            a += QStringList{"-colorspace", "bt2020nc", "-color_primaries", "bt2020", "-color_trc", trc};
        } else {
            a += QStringList{"-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709"};
        }
        a += QStringList{"-color_range", "tv"};
    }
    return a;
}

QString audioCodecOf(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    const QString ext = preset.extension;
    if (preset.id == "wav")
        return "pcm_s24le";
    if (preset.id == "aiff")
        return "pcm_s24be";
    if (preset.id == "mp3")
        return "libmp3lame";
    if (preset.id == "aac")
        return "aac";
    const QStringList allowed = Exporter::capabilitiesOf(preset.id).value("audioCodecs").toStringList();
    if (!s.audioCodec.isEmpty() && allowed.contains(s.audioCodec))
        return s.audioCodec;
    return allowed.isEmpty() ? QString() : allowed.first();
}

QStringList audioArguments(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    if (preset.kind == "image" || preset.id == "gif")
        return {"-an"};
    const QString codec = audioCodecOf(preset, s);
    QStringList a{"-c:a", codec};
    int rate = s.sampleRate, kbps = s.audioKbps;
    const bool compressed = codec == "aac" || codec == "ac3" || codec == "mp2" || codec == "libmp3lame" || codec == "libopus"
                            || codec == "wmav2" || codec == "eac3";
    if (codec == "libopus")
        rate = 48000; // Opus runs at 48 kHz only
    if (codec == "ac3" || codec == "eac3" || codec == "mp2")
        rate = qMin(rate, 48000);
    if (preset.id == "mpeg2_dvd" || preset.id == "mpeg2_bluray" || preset.id == "h264_bluray" || preset.extension == "mxf")
        rate = 48000; // what the disc and broadcast formats allow
    if (compressed) {
        if (codec == "libopus")
            kbps = qMin(kbps, 256 * s.channels);
        if (codec == "ac3")
            kbps = qMin(kbps, 640);
        if (codec == "mp2")
            kbps = qMin(kbps, 384);
        // Precedence: a low bitrate at a high rate sounds worse than the
        // same bitrate at a lower rate, so Bitrate precedence trades the rate
        // down; Sample Rate precedence keeps the rate and raises the bitrate.
        const int perChannel = kbps / s.channels;
        if (codec == "aac" || codec == "libmp3lame") {
            if (s.audioPrecedence == "sampleRate")
                kbps = qMax(kbps, (rate > 44100 ? 64 : 48) * s.channels);
            else if (perChannel < 48)
                rate = qMin(rate, perChannel < 32 ? 32000 : 44100);
        }
        a += QStringList{"-b:a", QString::number(kbps) + "k"};
    }
    // What each codec can carry: MP3 and MPEG-1 audio two channels, AC-3
    // 5.1, AAC 7.1; PCM any.
    const int channels = qMin(s.channels, Exporter::audioChannelLimit(codec));
    a += QStringList{"-ar", QString::number(rate), "-ac", QString::number(channels)};
    return a;
}

}

int Exporter::audioChannelLimit(const QString &codec)
{
    return codec == "libmp3lame" || codec == "mp2" ? 2 : codec == "ac3" || codec == "eac3" ? 6 : codec == "aac" ? 8 : 32;
}

QStringList Exporter::encodeArguments(const Preset &preset, const Settings &s, int pass, const QString &passLog)
{
    QStringList a;
    if (preset.kind != "audio")
        a += videoArguments(preset, s, pass, passLog);
    if (pass == 1 && modeOf(s) == "vbr2")
        return a + QStringList{"-an"};
    a += audioArguments(preset, s);
    if ((preset.extension == "mp4" || preset.extension == "m4a" || preset.extension == "mov") && !s.vr && s.muxer != "none")
        a += QStringList{"-movflags", "+faststart"};
    return a;
}

QVariantMap Exporter::capabilitiesOf(const QString &presetId)
{
    const Preset preset = presetById(presetId);
    const QString id = preset.id;
    auto options = [](const QList<QPair<QString, QString>> &pairs) {
        QVariantList list;
        for (const auto &[value, label] : pairs)
            list.append(QVariantMap{{"value", value}, {"label", label}});
        return list;
    };
    QVariantList profiles, levels;
    if (isX264(id))
        profiles = options({{"baseline", tr("Baseline")}, {"main", tr("Main")}, {"high", tr("High")}, {"high10", tr("High 10")},
                            {"high422", tr("High 4:2:2")}});
    else if (gpuCodec(id) == "h264")
        profiles = options({{"baseline", tr("Baseline")}, {"main", tr("Main")}, {"high", tr("High")}});
    else if (id == "hevc")
        profiles = options({{"main", tr("Main")}, {"main10", tr("Main10")}, {"main422-10", tr("Main 4:2:2 10")}});
    else if (isMf(id))
        profiles = options({{"main", tr("Main")}});
    else if (gpuCodec(id) == "hevc")
        // Main10 only where this GPU's encoder made a 10-bit frame.
        profiles = gpuTenBit(id) ? options({{"main", tr("Main")}, {"main10", tr("Main10")}}) : options({{"main", tr("Main")}});
    else if (gpuCodec(id) == "av1" && !gpuTenBit(id))
        profiles = options({{"main8", tr("Main (8-bit)")}});
    else if (id == "av1" || gpuCodec(id) == "av1")
        profiles = options({{"main8", tr("Main (8-bit)")}, {"main10", tr("Main (10-bit)")}});
    else if (id == "vp9")
        profiles = options({{"0", tr("Profile 0 (8-bit)")}, {"2", tr("Profile 2 (10-bit)")}});
    else if (isProres(id))
        profiles = options({{"proxy", tr("422 Proxy")}, {"lt", tr("422 LT")}, {"standard", tr("422")}, {"hq", tr("422 HQ")},
                            {"4444", tr("4444")}, {"4444xq", tr("4444 XQ")}});
    else if (isDnx(id))
        profiles = options({{"lb", tr("DNxHR LB")}, {"sq", tr("DNxHR SQ")}, {"hq", tr("DNxHR HQ")}, {"hqx", tr("DNxHR HQX 10-bit")},
                            {"444", tr("DNxHR 444 10-bit")}});
    else if (isMpeg2(id) && id != "mxf_xdcam")
        profiles = options({{"main", tr("Main")}, {"422", tr("4:2:2")}});
    if ((isX264(id) && id != "h264_bluray") || id == "h264_nvenc")
        levels = options({{"", tr("Auto")}, {"3.0", "3.0"}, {"3.1", "3.1"}, {"4.0", "4.0"}, {"4.1", "4.1"}, {"4.2", "4.2"},
                          {"5.0", "5.0"}, {"5.1", "5.1"}, {"5.2", "5.2"}, {"6.0", "6.0"}, {"6.1", "6.1"}, {"6.2", "6.2"}});
    else if (id == "hevc" || id == "hevc_nvenc")
        levels = options({{"", tr("Auto")}, {"3.1", "3.1"}, {"4.0", "4.0"}, {"4.1", "4.1"}, {"5.0", "5.0"}, {"5.1", "5.1"},
                          {"5.2", "5.2"}, {"6.0", "6.0"}, {"6.1", "6.1"}, {"6.2", "6.2"}});
    else if (id == "mpeg2" || id == "mpeg2_bluray")
        levels = options({{"", tr("Auto")}, {"main", tr("Main")}, {"high", tr("High")}});

    QStringList modes;
    if (isNvenc(id) || isX264(id) || id == "hevc" || id == "vp9" || id == "mpeg2" || id == "mpeg4")
        modes = {"quality", "cbr", "vbr1", "vbr2"};
    else if (isAmf(id) || isQsv(id) || isVaapi(id) || isMf(id))
        modes = {"quality", "cbr", "vbr1"};
    else if (isVideoToolbox(id))
        modes = {"quality", "vbr1"};
    else if (id == "av1" || id == "wmv" || id == "mpeg2_dvd" || id == "mpeg2_bluray")
        modes = {"quality", "vbr1"};

    QStringList audio;
    const QString ext = preset.extension;
    if (preset.kind == "image" || id == "gif")
        audio = {};
    else if (id == "wav" || id == "aiff" || id == "mp3" || id == "aac")
        audio = {audioCodecOf(preset, Settings())};
    else if (ext == "mp4")
        audio = {"aac", "ac3", "libmp3lame"};
    else if (ext == "mov")
        audio = {"pcm_s16le", "pcm_s24le", "aac"};
    else if (ext == "webm")
        audio = {"libopus"};
    else if (ext == "mxf")
        audio = {"pcm_s24le", "pcm_s16le"};
    else if (ext == "m2ts")
        audio = {"ac3", "pcm_bluray"};
    else if (id == "mpeg2_dvd")
        audio = {"ac3", "mp2", "pcm_dvd"};
    else if (ext == "mpg")
        audio = {"mp2", "ac3"};
    else if (ext == "wmv")
        audio = {"wmav2"};
    const QSet<QString> &encoders = encoderCache();
    audio.erase(std::remove_if(audio.begin(), audio.end(), [&](const QString &c) { return !encoders.contains(c); }), audio.end());

    QStringList muxers;
    if (id == "h264" || id == "hevc" || isGpuEncoder(id) || id == "av1" || id == "mpeg4")
        muxers = {"mp4", "ts", "none"};
    else if (id == "mpeg2")
        muxers = {"mpeg", "ts", "none"};

    const QString pix = pixelFormat(preset, Settings());
    const bool alpha = id == "prores_4444" || isProres(id) || id == "qt_animation" || id == "qt_png" || id == "png" || id == "tiff"
                       || id == "targa" || id == "exr" || id == "gif" || id == "vp9" || id == "cineform";
    return {{"profiles", profiles},
            {"defaultProfile", defaultProfile(id)},
            {"levels", levels},
            {"bitrateModes", modes},
            {"audioCodecs", audio},
            {"muxers", muxers},
            {"alpha", alpha},
            {"alphaNeedsProfile", isProres(id) ? QString("4444") : QString()},
            {"interlace", takesInterlace(id)},
            {"hdr", takesHdr(id)},
            {"hdr10", id == "hevc" || id == "av1"},
            {"keyframes", isLongGop(id) && id != "mxf_xdcam"},
            {"embedCaptions", ext == "mp4" || ext == "mov" || ext == "webm"},
            {"chapters", ext == "mp4" || ext == "mov" || ext == "m4a" || ext == "webm"},
            {"timecode", ext == "mov" || ext == "mp4" || ext == "mxf"},
            {"vr", ext == "mp4" || ext == "mov"},
            {"maxDepth", preset.kind != "audio"},
            {"yuv", yuvFormat(pix)},
            {"fixedSize", id == "mpeg2_dvd" || id == "mpeg2_bluray" || id == "h264_bluray" || id == "mxf_xdcam" || isAvcIntra(id)}};
}

QString Exporter::summary(const QString &presetId, const QVariantMap &map, double seconds) const
{
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return {};
    const Settings s = Settings::fromMap(map);
    if (s.tuneSeconds > 0)
        seconds = s.tuneSeconds;
    QStringList parts;
    if (preset->kind != "audio") {
        if (s.width > 0)
            parts.append(QString("%1 × %2").arg(s.width).arg(s.height));
        if (s.fpsNum > 0)
            parts.append(tr("%1 fps").arg(double(s.fpsNum) / s.fpsDen, 0, 'f', s.fpsDen == 1 ? 0 : 3));
        if (s.fieldOrder != "progressive" && takesInterlace(presetId))
            parts.append(s.fieldOrder == "upper" ? tr("upper field first") : tr("lower field first"));
        if (s.colorSpace == "rec2100pq")
            parts.append(tr("Rec. 2100 PQ"));
        else if (s.colorSpace == "rec2100hlg")
            parts.append(tr("Rec. 2100 HLG"));
        else if (s.colorSpace == "rec2020")
            parts.append(tr("Rec. 2020"));
    }
    const QString mode = modeOf(s);
    if (preset->kind == "image") {
        parts.append(tr("numbered frames in a folder"));
    } else if (mode != "quality" && preset->kind == "video" && capabilities(presetId).value("bitrateModes").toStringList().contains(mode)) {
        const double megabytes = (s.videoKbps + s.audioKbps) * seconds / 8 / 1000;
        static const QHash<QString, QString> names{{"cbr", "CBR"}, {"vbr1", "VBR 1-pass"}, {"vbr2", "VBR 2-pass"}};
        parts.append(tr("%1 Mbps %2").arg(s.videoKbps / 1000.0, 0, 'f', 1).arg(names.value(mode)));
        parts.append(tr("about %1 MB").arg(megabytes, 0, 'f', megabytes < 10 ? 1 : 0));
    } else if (preset->kind == "audio" && presetId != "wav" && presetId != "aiff") {
        parts.append(tr("%1 kbps").arg(s.audioKbps));
        parts.append(tr("about %1 MB").arg(s.audioKbps * seconds / 8 / 1000, 0, 'f', 1));
    }
    QString text = parts.join("  ·  ");
    // Premiere's Output summary line.
    if (s.contentCredentials)
        text += "\n" + (c2patool().isEmpty() ? tr("Content Credentials: c2patool not found")
                         : !credentialsFormat(preset->extension) ? tr("Content Credentials: not for this format")
                         : s.credentialsCert.isEmpty() ? tr("Content Credentials: Applied (test certificate)")
                                                       : tr("Content Credentials: Applied"));
    return text;
}

QVariantList Exporter::presets() const
{
    QVariantList list;
    if (!g_presetsKnown)
        return list; // presetsChanged follows (never wait on ffmpeg here)
    // Read by several bindings of the Export dialog: made once per language.
    const QString language = tr("Video");
    if (!m_presetList.isEmpty() && m_presetListLanguage == language)
        return m_presetList;
    for (const Preset &preset : availablePresets())
        list.append(QVariantMap{{"id", preset.id}, {"label", preset.label}, {"extension", preset.extension},
                                {"hardware", preset.hardware}, {"kind", preset.kind}, {"group", preset.group}});
    m_presetList = list;
    m_presetListLanguage = language;
    return list;
}

QString Exporter::extensionFor(const QString &presetId) const
{
    for (const Preset &preset : availablePresets())
        if (preset.id == presetId)
            return preset.extension;
    return "mp4";
}

QString Exporter::defaultPreset() const
{
    const QList<Preset> presets = availablePresets();
    return presets.isEmpty() ? QString() : presets.first().id;
}

void Exporter::range(const TimelineState &state, bool useInOut, const QVariantMap &settings, qint64 *from, qint64 *to)
{
    *from = 0;
    *to = state.duration();
    const qint64 customIn = settings.value("rangeIn", -1).toLongLong(), customOut = settings.value("rangeOut", -1).toLongLong();
    if (customIn >= 0 || customOut >= 0) {
        if (customIn >= 0)
            *from = qMin(customIn, *to);
        if (customOut > *from)
            *to = qMin(*to, customOut);
        return;
    }
    if (useInOut) {
        if (state.inPoint >= 0)
            *from = state.inPoint;
        if (state.outPoint >= 0)
            *to = qMin(*to, state.outPoint);
    }
}

namespace {

// The decoded pictures a frame's layers hold, each once, with about how many
// bytes it takes.
void sourcePictures(const FrameLayers &frame, QHash<const void *, qint64> *held)
{
    const auto inside = [held](const std::shared_ptr<FrameLayers> &layers) {
        if (layers)
            sourcePictures(*layers, held);
    };
    for (const Layer &layer : frame.layers) {
        if (const VideoFrame *video = layer.frame.get()) {
            const qint64 pixels = qint64(video->width) * video->height;
            held->insert(video->frame.get(), video->format == VideoFrame::RGBA     ? pixels * 4
                                             : video->format == VideoFrame::RGBA64 ? pixels * 8
                                             : video->deep()                       ? pixels * 3
                                                                                   : pixels * 3 / 2);
        }
        if (!layer.image.isNull())
            held->insert(layer.image.constBits(), layer.image.sizeInBytes());
        inside(layer.nested);
        inside(layer.matte);
        inside(layer.from);
        inside(layer.to);
        for (const StyleOp &op : layer.styles)
            inside(op.map);
        for (const layerfx::Pass &pass : layer.fx)
            inside(pass.input);
    }
}

}

namespace {

#if QT_CONFIG(opengl) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#define A1EDIT_GLES_FALLBACK 1
#endif

// An offscreen GPU device that renders a frame with GpuRenderer and reads it
// back: Metal on macOS, Direct3D 11 on Windows, Vulkan elsewhere. None of
// them, unlike OpenGL, needs a window or the GUI thread. Lives on, and is
// only touched by, OffscreenGpu's worker thread.
class GpuDevice {
public:
#ifdef Q_OS_WIN
    void createD3D11(QRhi::Flags flags)
    {
        QRhiD3D11InitParams params;
        // The fast GPU of a machine with two: the default adapter is the
        // one the main display hangs on, often the integrated chip.
        QRhiD3D11NativeHandles handles;
        bool picked = false;
        if (qEnvironmentVariableIsEmpty("QT_D3D_ADAPTER_INDEX")) {
            IDXGIFactory6 *factory = nullptr;
            if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory))) && factory) {
                IDXGIAdapter1 *adapter = nullptr;
                if (SUCCEEDED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1),
                                                                  reinterpret_cast<void **>(&adapter))) && adapter) {
                    DXGI_ADAPTER_DESC1 desc;
                    if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                        handles.adapterLuidLow = quint32(desc.AdapterLuid.LowPart);
                        handles.adapterLuidHigh = qint32(desc.AdapterLuid.HighPart);
                        picked = true;
                    }
                    adapter->Release();
                }
                factory->Release();
            }
        }
        if (picked)
            m_rhi.reset(QRhi::create(QRhi::D3D11, &params, flags, &handles));
        if (!m_rhi)
            m_rhi.reset(QRhi::create(QRhi::D3D11, &params, flags));
    }
#endif
#ifdef A1EDIT_EXPORT_VULKAN
    void createVulkan(QRhi::Flags flags)
    {
        m_instance = std::make_unique<QVulkanInstance>();
        m_instance->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        if (m_instance->create()) {
            QRhiVulkanInitParams params;
            params.inst = m_instance.get();
            // A discrete GPU before an integrated one, and either before
            // lavapipe: Qt takes the first device the loader lists.
            QRhiVulkanNativeHandles handles;
            bool picked = false;
            if (qEnvironmentVariableIsEmpty("QT_VK_PHYSICAL_DEVICE_INDEX")) {
                QVulkanFunctions *f = m_instance->functions();
                uint32_t count = 0;
                f->vkEnumeratePhysicalDevices(m_instance->vkInstance(), &count, nullptr);
                QVarLengthArray<VkPhysicalDevice, 4> devices(count);
                if (count > 1 && f->vkEnumeratePhysicalDevices(m_instance->vkInstance(), &count, devices.data()) >= 0) {
                    int best = -1;
                    for (uint32_t i = 0; i < count; ++i) {
                        VkPhysicalDeviceProperties properties;
                        f->vkGetPhysicalDeviceProperties(devices[i], &properties);
                        const int rank = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                                       : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                       : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
                        if (rank > best) {
                            best = rank;
                            handles.physDev = devices[i];
                            picked = true;
                        }
                    }
                }
            }
            if (picked)
                m_rhi.reset(QRhi::create(QRhi::Vulkan, &params, flags, &handles));
            if (!m_rhi)
                m_rhi.reset(QRhi::create(QRhi::Vulkan, &params, flags));
        } else {
            m_instance.reset();
        }
    }
#endif

    bool init(QString *error, QOffscreenSurface *fallbackSurface)
    {
        // The pipelines are kept on disk between exports (below): without
        // that every export compiled every one again, which alone could
        // use up the first frame's allowance.
        const QRhi::Flags flags = QRhi::EnablePipelineCacheDataSave;
#if defined(Q_OS_MACOS)
        Q_UNUSED(fallbackSurface);
        QRhiMetalInitParams params;
        m_rhi.reset(QRhi::create(QRhi::Metal, &params, flags));
#elif defined(Q_OS_WIN)
        Q_UNUSED(fallbackSurface);
        // The Vega iGPUs that hang on Direct3D 11 render through Vulkan, as
        // their interface does (gpuinfo.h); Direct3D 11 if that won't start.
        // An export there waited out 60 s on its first frame and went on
        // through the CPU, three exports in a row, after which the GPU was
        // turned off for exports altogether.
#ifdef A1EDIT_EXPORT_VULKAN
        if (gpuinfo::vulkanBeforeDirect3D11())
            createVulkan(flags);
#endif
        if (!m_rhi)
            createD3D11(flags);
#elif defined(A1EDIT_EXPORT_VULKAN)
        createVulkan(flags);
#endif
        const auto unfit = [this] {
            const QRhiDriverInfo info = m_rhi->driverInfo();
            return gpuguard::mode() != gpuguard::Mode::On
                && gpuguard::isUnfitDevice(QString::fromUtf8(info.deviceName), info.deviceType == QRhiDriverInfo::CpuDevice);
        };
#ifdef A1EDIT_GLES_FALLBACK
        // Without a windowing system (a server, the offscreen platform) Qt
        // can't host Vulkan; OpenGL through EGL often still works there.
        // The same when Vulkan only has lavapipe: on crocus, i965, nouveau
        // and r600 machines the GPU's OpenGL works and was never tried.
        // The fallback surface is a window-system object, made on the main
        // thread (OffscreenGpu does that); without one the CPU takes over.
        if ((!m_rhi || unfit()) && fallbackSurface) {
            std::unique_ptr<QRhi> vulkan = std::move(m_rhi);
            QRhiGles2InitParams params;
            params.fallbackSurface = fallbackSurface;
            m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, flags));
            if (!m_rhi)
                m_rhi = std::move(vulkan); // reported below as it was
        }
#elif !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
        Q_UNUSED(fallbackSurface);
#endif
        if (!m_rhi) {
            *error = QStringLiteral("no GPU device for rendering");
            return false;
        }
        const QRhiDriverInfo info = m_rhi->driverInfo();
        m_deviceName = QString::fromUtf8(info.deviceName);
        // WARP and llvmpipe render on the CPU anyway, through shaders that
        // must be compiled first (minutes for Direct3D's compiler on these
        // shaders): the CPU compositor is the quicker CPU path.
        if (unfit()) {
            *error = QStringLiteral("only a software rasterizer (%1); A1EDIT_GPU=on uses it anyway").arg(m_deviceName);
            return false;
        }
        // One cache file per backend, GPU and driver.
        m_pipelineFile = apppaths::writable(QStandardPaths::CacheLocation) + QStringLiteral("/export-pipelines-%1-%2-%3.bin")
                             .arg(QString::fromLatin1(m_rhi->backendName()).toLower().remove(' '))
                             .arg(quint32(info.vendorId), 4, 16, QLatin1Char('0')).arg(quint32(info.deviceId), 4, 16, QLatin1Char('0'));
        if (QFile file(m_pipelineFile); file.open(QIODevice::ReadOnly))
            m_rhi->setPipelineCacheData(file.readAll());
        Settings::setSystemFact("export", QStringLiteral("GPU (%1, %2)").arg(m_deviceName, QString::fromLatin1(m_rhi->backendName())));
        m_renderer = std::make_unique<GpuRenderer>(m_rhi.get());
        if (!m_renderer->isValid()) {
            *error = m_renderer->error();
            return false;
        }
        return true;
    }

    ~GpuDevice()
    {
        // What this export compiled is kept for the next one.
        if (m_rhi && !m_pipelineFile.isEmpty() && !m_rhi->isDeviceLost()) {
            const QByteArray data = m_rhi->pipelineCacheData();
            if (!data.isEmpty()) {
                QDir().mkpath(QFileInfo(m_pipelineFile).absolutePath());
                QSaveFile file(m_pipelineFile);
                if (file.open(QIODevice::WriteOnly)) {
                    file.write(data);
                    file.commit();
                }
            }
        }
        m_renderer.reset();
        releaseNv12();
        delete m_nv12Pipeline;
        delete m_nv12Bindings;
        delete m_nv12Uniforms;
        delete m_nv12Quad;
        delete m_nv12Sampler;
        delete m_target;
        delete m_pass;
        delete m_texture;
        m_rhi.reset();
    }

    QString deviceName() const { return m_deviceName; }

    // Whether frames can come back as NV12: a small frame, red over blue,
    // drawn through the renderer and the NV12 pass, must read back as the
    // right codes, the right way up. One OpenGL driver read the R8 target
    // back as all 255s; any device that gets it wrong keeps RGBA.
    bool supportsNv12()
    {
        if (!m_rhi || !m_rhi->isTextureFormatSupported(QRhiTexture::R8))
            return false;
        const QSize size(16, 16);
        QImage card(size, QImage::Format_ARGB32_Premultiplied);
        card.fill(QColor(0, 0, 255));
        for (int y = 0; y < size.height() / 2; ++y)
            for (int x = 0; x < size.width(); ++x)
                card.setPixel(x, y, qRgb(255, 0, 0));
        FrameLayers frame;
        frame.width = size.width();
        frame.height = size.height();
        Layer layer;
        layer.kind = Layer::Image;
        layer.image = card;
        layer.size = QSizeF(size);
        layer.center = QPointF(size.width() / 2.0, size.height() / 2.0);
        frame.layers.append(layer);
        QByteArray out;
        if (!render(frame, size, QRectF(QPointF(0, 0), QSizeF(size)), &out, false, Qt::black, true))
            return false;
        const auto codeNear = [&](qsizetype at, int code) { return std::abs(int(uchar(out.at(at))) - code) <= 2; };
        const qsizetype luma = qsizetype(size.width()) * size.height();
        // Red: Y 63, Cb 102, Cr 240 on top; blue: Y 32, Cb 240, Cr 118 below.
        const bool right = out.size() == luma * 3 / 2 && codeNear(0, 63) && codeNear(luma - 1, 32) && codeNear(luma, 102) && codeNear(luma + 1, 240)
                           && codeNear(out.size() - 2, 240) && codeNear(out.size() - 1, 118);
        if (!right)
            qWarning("GPU NV12 output failed its check on %s; export frames go out as RGBA", qPrintable(m_deviceName));
        return right;
    }

    // `deep` renders into half floats and hands back 16-bit RGBA; `nv12`
    // hands back the frame as NV12 (nv12.frag), 1.5 bytes a pixel.
    bool render(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray *rgba, bool deep, const QColor &clear,
                bool nv12 = false)
    {
        if (nv12 && (deep || !prepareNv12(size)))
            return false;
        // 32-bit floats up to UHD, where the device draws them: a 4K frame's
        // targets are 133 MB each, and an 8K one's four times that.
        const bool full = deep && m_renderer->floatTargets() && qint64(size.width()) * size.height() <= 3840 * 2160;
        const QRhiTexture::Format format = full ? QRhiTexture::RGBA32F
                                           : deep && m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) ? QRhiTexture::RGBA16F
                                                                                                         : QRhiTexture::RGBA8;
        if (!m_texture || m_texture->pixelSize() != size || m_texture->format() != format) {
            // Cleared as they go, so a failed create below can't leave
            // dangling pointers for the destructor to delete again.
            delete m_target;
            m_target = nullptr;
            delete m_pass;
            m_pass = nullptr;
            delete m_texture;
            m_texture = m_rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
            ++m_textureSerial;
            if (!m_texture->create()) {
                delete m_texture;
                m_texture = nullptr;
                return false;
            }
            m_target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(m_texture)});
            m_pass = m_target->newCompatibleRenderPassDescriptor();
            m_target->setRenderPassDescriptor(m_pass);
            if (!m_target->create())
                return false;
        }
        // Memory pressure (main.cpp): free the pools between frames, as the
        // monitors do, so a long export doesn't hold them while RAM is short.
        if (const quint64 serial = GpuRenderer::trimSerial(); serial != m_trimSeen) {
            m_trimSeen = serial;
            m_renderer->trim();
        }
        QRhiCommandBuffer *cb = nullptr;
        if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
            return false;
        // A frame the renderer couldn't draw whole (a texture or pipeline
        // that failed) must not be exported with layers missing: false
        // sends this frame to the CPU compositor.
        m_renderer->setDeepOutput(deep);
        m_renderer->setDeepFloat(format == QRhiTexture::RGBA32F);
        const bool drawn = m_renderer->render(cb, m_target, frame, viewport, clear);
        if (!drawn) {
            m_rhi->endOffscreenFrame();
            if (m_rhi->isDeviceLost())
                qWarning("The export's GPU device was lost; the frame is composited on the CPU");
            return false;
        }
        if (nv12) {
            // The picture just drawn, read once a pixel into the NV12 layout.
            QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
            const float uniforms[8] = {float(size.width()), float(size.height()), 0, 0,
                                       m_rhi->isYUpInNDC() ? 1.0f : 0.0f, m_rhi->isYUpInFramebuffer() ? 1.0f : 0.0f,
                                       m_rhi->isYUpInFramebuffer() ? 1.0f : 0.0f, 0};
            updates->updateDynamicBuffer(m_nv12Uniforms, 0, sizeof(uniforms), uniforms);
            if (!m_nv12QuadReady) {
                static const float quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
                updates->uploadStaticBuffer(m_nv12Quad, quad);
                m_nv12QuadReady = true;
            }
            cb->beginPass(m_nv12Target, Qt::black, {1.0f, 0}, updates);
            cb->setGraphicsPipeline(m_nv12Pipeline);
            cb->setViewport(QRhiViewport(0, 0, m_nv12Texture->pixelSize().width(), m_nv12Texture->pixelSize().height()));
            cb->setShaderResources(m_nv12Bindings);
            const QRhiCommandBuffer::VertexInput input(m_nv12Quad, 0);
            cb->setVertexInput(0, 1, &input);
            cb->draw(4);
            QRhiReadbackResult result;
            QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
            readback->readBackTexture({m_nv12Texture}, &result);
            cb->endPass(readback);
            if (m_rhi->endOffscreenFrame() != QRhi::FrameOpSuccess)
                return false;
            const int w = size.width(), rows = size.height() * 3 / 2;
            if (rows <= 0 || result.data.size() < qsizetype(w) * rows)
                return false;
            const qsizetype pitch = result.data.size() / rows; // some backends pad rows
            if (pitch == w) {
                *rgba = result.data;
                rgba->resize(qsizetype(w) * rows);
            } else {
                rgba->resize(qsizetype(w) * rows);
                for (int y = 0; y < rows; ++y)
                    std::memcpy(rgba->data() + qsizetype(y) * w, result.data.constData() + y * pitch, size_t(w));
            }
            return true;
        }
        QRhiReadbackResult result;
        QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
        readback->readBackTexture({m_texture}, &result);
        cb->resourceUpdate(readback);
        if (m_rhi->endOffscreenFrame() != QRhi::FrameOpSuccess)
            return false;
        const int bytesPerPixel = format == QRhiTexture::RGBA32F ? 16 : format == QRhiTexture::RGBA16F ? 8 : 4;
        if (result.data.size() < qsizetype(size.width()) * size.height() * bytesPerPixel)
            return false;
        if (format == QRhiTexture::RGBA32F) {
            // Floats to 16-bit integers.
            rgba->resize(qsizetype(size.width()) * size.height() * 8);
            const float *in = reinterpret_cast<const float *>(result.data.constData());
            quint16 *out = reinterpret_cast<quint16 *>(rgba->data());
            const qsizetype perRow = qsizetype(size.width()) * 4;
            parallelFor(size.height(), qint64(size.width()) * size.height(), [&](int from, int to) {
                for (qsizetype i = from * perRow, n = to * perRow; i < n; ++i)
                    out[i] = quint16(std::clamp(in[i], 0.0f, 1.0f) * 65535.0f + 0.5f);
            });
        } else if (format == QRhiTexture::RGBA16F) {
            // Half floats to 16-bit integers.
            rgba->resize(qsizetype(size.width()) * size.height() * 8);
            const qfloat16 *in = reinterpret_cast<const qfloat16 *>(result.data.constData());
            quint16 *out = reinterpret_cast<quint16 *>(rgba->data());
            // By rows across the cores: 33 million samples a 4K frame, which
            // on one thread took longer than the GPU took to draw it.
            const qsizetype perRow = qsizetype(size.width()) * 4;
            parallelFor(size.height(), qint64(size.width()) * size.height(), [&](int from, int to) {
                for (qsizetype i = from * perRow, n = to * perRow; i < n; ++i)
                    out[i] = quint16(std::clamp(float(in[i]), 0.0f, 1.0f) * 65535.0f + 0.5f);
            });
        } else if (deep) {
            // No half-float targets here: widen the 8-bit result.
            rgba->resize(qsizetype(size.width()) * size.height() * 8);
            quint16 *out = reinterpret_cast<quint16 *>(rgba->data());
            const uchar *in = reinterpret_cast<const uchar *>(result.data.constData());
            const qsizetype perRow = qsizetype(size.width()) * 4;
            parallelFor(size.height(), qint64(size.width()) * size.height(), [&](int from, int to) {
                for (qsizetype i = from * perRow, n = to * perRow; i < n; ++i)
                    out[i] = quint16(in[i] * 257);
            });
        } else {
            *rgba = result.data;
            rgba->resize(qsizetype(size.width()) * size.height() * 4);
        }
        if (m_rhi->isYUpInFramebuffer()) {
            const int stride = size.width() * (deep ? 8 : 4);
            for (int y = 0; y < size.height() / 2; ++y)
                std::swap_ranges(rgba->data() + y * stride, rgba->data() + (y + 1) * stride,
                                 rgba->data() + (size.height() - 1 - y) * stride);
        }
        return true;
    }

private:
#ifdef A1EDIT_EXPORT_VULKAN
    std::unique_ptr<QVulkanInstance> m_instance;
#endif
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<GpuRenderer> m_renderer;
    quint64 m_trimSeen = GpuRenderer::trimSerial();
    QString m_deviceName;
    QString m_pipelineFile;
    QRhiTexture *m_texture = nullptr;
    QRhiTextureRenderTarget *m_target = nullptr;
    QRhiRenderPassDescriptor *m_pass = nullptr;

    // NV12 out (#77): an R8 target width x 1.5 height, drawn from m_texture.
    QRhiTexture *m_nv12Texture = nullptr;
    QRhiTextureRenderTarget *m_nv12Target = nullptr;
    QRhiRenderPassDescriptor *m_nv12Pass = nullptr;
    QRhiGraphicsPipeline *m_nv12Pipeline = nullptr;
    QRhiShaderResourceBindings *m_nv12Bindings = nullptr;
    QRhiBuffer *m_nv12Uniforms = nullptr, *m_nv12Quad = nullptr;
    QRhiSampler *m_nv12Sampler = nullptr;
    quint64 m_textureSerial = 0;     // bumped with each new m_texture
    quint64 m_nv12Source = 0;        // the m_texture the bindings read
    bool m_nv12QuadReady = false;

    void releaseNv12()
    {
        delete m_nv12Target;
        m_nv12Target = nullptr;
        delete m_nv12Pass;
        m_nv12Pass = nullptr;
        delete m_nv12Texture;
        m_nv12Texture = nullptr;
    }

    static QShader nv12Shader(const char *name)
    {
        QFile file(QStringLiteral(":/shaders/%1.qsb").arg(QLatin1String(name)));
        return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
    }

    // The picture target (m_texture) at `size` and the NV12 target and
    // pipeline that read it; made again when the size changes.
    bool prepareNv12(QSize size)
    {
        if (size.width() % 2 || size.height() % 2)
            return false;
        if (!m_texture || m_texture->pixelSize() != size || m_texture->format() != QRhiTexture::RGBA8) {
            delete m_target;
            m_target = nullptr;
            delete m_pass;
            m_pass = nullptr;
            delete m_texture;
            m_texture = m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
            ++m_textureSerial;
            if (!m_texture->create()) {
                delete m_texture;
                m_texture = nullptr;
                return false;
            }
            m_target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(m_texture)});
            m_pass = m_target->newCompatibleRenderPassDescriptor();
            m_target->setRenderPassDescriptor(m_pass);
            if (!m_target->create())
                return false;
        }
        const QSize nv12Size(size.width(), size.height() * 3 / 2);
        if (!m_nv12Texture || m_nv12Texture->pixelSize() != nv12Size) {
            releaseNv12();
            m_nv12Texture = m_rhi->newTexture(QRhiTexture::R8, nv12Size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource);
            if (!m_nv12Texture->create()) {
                releaseNv12();
                return false;
            }
            m_nv12Target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(m_nv12Texture)});
            m_nv12Pass = m_nv12Target->newCompatibleRenderPassDescriptor();
            m_nv12Target->setRenderPassDescriptor(m_nv12Pass);
            if (!m_nv12Target->create()) {
                releaseNv12();
                return false;
            }
            // The pipeline was made against the pass just deleted.
            delete m_nv12Pipeline;
            m_nv12Pipeline = nullptr;
        }
        if (!m_nv12Uniforms) {
            m_nv12Uniforms = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 32);
            m_nv12Quad = m_rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 8 * sizeof(float));
            m_nv12Sampler = m_rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                              QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
            if (!m_nv12Uniforms->create() || !m_nv12Quad->create() || !m_nv12Sampler->create())
                return false;
        }
        if (!m_nv12Bindings || m_nv12Source != m_textureSerial) {
            delete m_nv12Bindings;
            m_nv12Bindings = m_rhi->newShaderResourceBindings();
            m_nv12Bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, m_nv12Uniforms),
                                         QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_texture, m_nv12Sampler)});
            if (!m_nv12Bindings->create()) {
                delete m_nv12Bindings;
                m_nv12Bindings = nullptr;
                return false;
            }
            m_nv12Source = m_textureSerial;
        }
        if (!m_nv12Pipeline) {
            const QShader vertex = nv12Shader("nv12.vert"), fragment = nv12Shader("nv12.frag");
            if (!vertex.isValid() || !fragment.isValid())
                return false;
            m_nv12Pipeline = m_rhi->newGraphicsPipeline();
            m_nv12Pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
            m_nv12Pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
            QRhiVertexInputLayout layout;
            layout.setBindings({{2 * sizeof(float)}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
            m_nv12Pipeline->setVertexInputLayout(layout);
            m_nv12Pipeline->setShaderResourceBindings(m_nv12Bindings);
            m_nv12Pipeline->setRenderPassDescriptor(m_nv12Pass);
            if (!m_nv12Pipeline->create()) {
                delete m_nv12Pipeline;
                m_nv12Pipeline = nullptr;
                return false;
            }
        }
        return true;
    }
};

// GPU export with bounded waits. The device lives on a worker thread and
// every call into it is timed: a driver that hangs creating the device or
// drawing a frame (or a slow software one compiling shaders) costs one
// timeout, after which the export goes on through the CPU compositor and
// the GPU is not tried again by this version of A1Edit. The worker is then
// left behind; it can't be stopped, only no longer waited for.
class OffscreenGpu {
public:
    // Creating the device; the first frame, which also compiles the
    // shaders it uses; any later frame.
    static constexpr int kInitMs = 20'000;
    static constexpr int kFirstFrameMs = 60'000;
    static constexpr int kFrameMs = 20'000;

    // `keepWaiting` is asked while waiting; false stops the wait (a
    // canceled export).
    bool init(QString *error, const std::function<bool()> &keepWaiting)
    {
        // A1EDIT_GPU=off renders on the CPU: for machines whose GPU driver
        // misbehaves, such as virtual Macs.
        if (gpuguard::mode() == gpuguard::Mode::Off) {
            *error = QStringLiteral("GPU rendering is turned off (A1EDIT_GPU=off)");
            return false;
        }
        QString why;
        if (!gpuguard::begin(QStringLiteral("export"), &why)) {
            *error = QStringLiteral("GPU rendering is off after an earlier failure: %1").arg(why);
            return false;
        }
        m_guarded = true;
        QOffscreenSurface *surface = nullptr;
#ifdef A1EDIT_GLES_FALLBACK
        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            m_surface.reset(QRhiGles2InitParams::newFallbackSurface());
            surface = m_surface.get();
        } else {
            // An export runs on its own thread, and the surface has to be
            // made on the main one: asked for there and waited for briefly
            // (the main thread may itself be waiting on this export).
            struct Made {
                QMutex mutex;
                QWaitCondition ready;
                QOffscreenSurface *surface = nullptr;
                bool done = false, wanted = true;
            };
            auto made = std::make_shared<Made>();
            QMetaObject::invokeMethod(QCoreApplication::instance(), [made] {
                QOffscreenSurface *created = QRhiGles2InitParams::newFallbackSurface();
                QMutexLocker locker(&made->mutex);
                if (made->wanted) {
                    made->surface = created;
                } else {
                    delete created; // nobody waited
                }
                made->done = true;
                made->ready.wakeAll();
            }, Qt::QueuedConnection);
            QMutexLocker locker(&made->mutex);
            if (!made->done)
                made->ready.wait(&made->mutex, QDeadlineTimer(2000));
            made->wanted = false;
            m_surface.reset(made->surface);
            surface = m_surface.get();
        }
#endif
        m_worker = std::make_unique<gpuguard::Worker>(QStringLiteral("gpu export"));
        auto device = std::make_shared<GpuDevice>();
        auto result = std::make_shared<std::pair<bool, QString>>(false, QString());
        auto nv12 = std::make_shared<bool>(false);
        if (!m_worker->call([device, result, surface, nv12] {
                result->first = device->init(&result->second, surface);
                *nv12 = result->first && device->supportsNv12();
            }, kInitMs, keepWaiting)) {
            *error = stalled(keepWaiting, QStringLiteral("the GPU didn't start within %1 s").arg(kInitMs / 1000));
            // Whatever drops the device last must be the worker's thread.
            m_worker->post([device = std::move(device)]() mutable { device.reset(); });
            return false;
        }
        if (!result->first) {
            *error = result->second;
            m_worker->post([device = std::move(device)]() mutable { device.reset(); });
            finish();
            return false;
        }
        m_device = std::move(device);
        m_nv12 = *nv12;
        return true;
    }

    // Whether frames can come back as NV12 (render's `nv12`), found at init.
    bool supportsNv12() const { return m_nv12; }

    // Renders on the worker into `rgba`; false when the device failed or
    // didn't answer in time (or `keepWaiting` said stop). After a false the
    // caller renders on the CPU.
    bool render(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray *rgba, bool deep, const QColor &clear,
                const std::function<bool()> &keepWaiting, bool nv12 = false)
    {
        return submit(frame, size, viewport, std::move(*rgba), deep, clear, nv12) && collect(rgba, keepWaiting);
    }

    // render() in two halves: submit() queues the frame on the worker and
    // returns at once, so the export can decode the next frame while the
    // GPU draws this one; collect() waits for it. One frame at a time:
    // collect() before the next submit(). `buffer` is reused for the result.
    bool submit(const FrameLayers &frame, QSize size, const QRectF &viewport, QByteArray buffer, bool deep, const QColor &clear,
                bool nv12 = false)
    {
        m_pending = {};
        if (!m_device || !m_worker || m_worker->abandoned())
            return false;
        // The task owns everything it touches: after a timeout it may still
        // be running when this frame has long gone to the CPU.
        m_pending.out = std::make_shared<QByteArray>(std::move(buffer));
        m_pending.ok = std::make_shared<bool>(false);
        std::shared_ptr<GpuDevice> device = m_device;
        // A1EDIT_GPU_FIRST_FRAME_SECONDS gives a slow driver (a software
        // rasterizer forced on, compiling every pipeline) longer to start.
        static const int firstFrameMs = qEnvironmentVariableIntValue("A1EDIT_GPU_FIRST_FRAME_SECONDS") > 0
                                            ? qEnvironmentVariableIntValue("A1EDIT_GPU_FIRST_FRAME_SECONDS") * 1000
                                            : kFirstFrameMs;
        // A frame's allowance grows with its size: 20 s suits 4K, and an
        // 8K frame on an integrated GPU takes four times the work.
        const double scaleUp = std::max(1.0, double(size.width()) * size.height() / (3840.0 * 2160.0));
        m_pending.budget = int((m_firstFrame ? firstFrameMs : kFrameMs) * scaleUp);
        m_pending.ticket = m_worker->submit([device, frame, size, viewport, out = m_pending.out, ok = m_pending.ok, deep, clear, nv12] {
            *ok = device->render(frame, size, viewport, out.get(), deep, clear, nv12);
        });
        return true;
    }

    bool collect(QByteArray *rgba, const std::function<bool()> &keepWaiting)
    {
        Pending pending = std::exchange(m_pending, {});
        if (!pending.ticket || !m_worker)
            return false;
        if (!m_worker->wait(pending.ticket, pending.budget, keepWaiting)) {
            stalled(keepWaiting, QStringLiteral("the GPU took over %1 s for a frame").arg(pending.budget / 1000));
            m_worker->post([mine = std::move(m_device)]() mutable { mine.reset(); });
            return false;
        }
        if (m_firstFrame) {
            m_firstFrame = false;
            endGuard();
        }
        if (!*pending.ok)
            return false;
        *rgba = std::move(*pending.out);
        ++m_rendered;
        return true;
    }

    ~OffscreenGpu()
    {
        finish();
    }

private:
    // A wait that ended early: a cancel, or a device that hung, which
    // isn't tried again.
    QString stalled(const std::function<bool()> &keepWaiting, const QString &why)
    {
        if (!keepWaiting || keepWaiting()) {
            // One timeout turns the GPU off for this export only; it takes
            // three in a row to turn it off for good (a laptop that slept
            // mid-export, a cold compile and antivirus each cost one).
            qWarning("GPU export stalled: %s; rendering on the CPU", qPrintable(why));
            gpuguard::strike(QStringLiteral("export"), why, 3);
            m_stalled = true;
        }
        endGuard();
        return why;
    }

    void endGuard()
    {
        if (m_guarded) {
            m_guarded = false;
            gpuguard::end(QStringLiteral("export"));
        }
    }
    bool m_stalled = false;
    bool m_nv12 = false; // the device renders NV12 (supportsNv12)
    int m_rendered = 0;

    // Lets the device go on its own thread and stops the worker.
    void finish()
    {
        // An export that drew on the GPU without a stall: earlier strikes
        // were one-offs.
        if (!m_stalled && m_rendered > 0)
            gpuguard::clearStrikes(QStringLiteral("export"));
        m_rendered = 0;
        if (m_worker && m_device)
            m_worker->post([device = std::move(m_device)]() mutable { device.reset(); });
        m_device.reset();
        const bool abandoned = m_worker && m_worker->abandoned();
        m_worker.reset();
#ifdef A1EDIT_GLES_FALLBACK
        // An abandoned device may still be drawing on the surface.
        if (abandoned)
            (void)m_surface.release();
        // The surface belongs to the main thread, wherever this runs.
        if (m_surface)
            m_surface.release()->deleteLater();
#else
        Q_UNUSED(abandoned);
#endif
        endGuard();
    }

    std::unique_ptr<gpuguard::Worker> m_worker;
    // The frame submit() queued and collect() hasn't taken yet.
    struct Pending {
        quint64 ticket = 0;
        int budget = 0;
        std::shared_ptr<QByteArray> out;
        std::shared_ptr<bool> ok;
    };
    Pending m_pending;
    std::shared_ptr<GpuDevice> m_device;
#ifdef A1EDIT_GLES_FALLBACK
    std::unique_ptr<QOffscreenSurface> m_surface;
#endif
    bool m_firstFrame = true;
    bool m_guarded = false;
};

// The GPU hands back premultiplied color; alpha formats want it straight.
template <typename T>
void unpremultiply(QByteArray &pixels, T max)
{
    T *p = reinterpret_cast<T *>(pixels.data());
    for (qsizetype i = 0, n = pixels.size() / qsizetype(sizeof(T)); i + 3 < n; i += 4) {
        const T a = p[i + 3];
        if (a == 0 || a == max)
            continue;
        for (int c = 0; c < 3; ++c)
            p[i + c] = T(std::min<quint32>(max, quint32(p[i + c]) * max / a));
    }
}

// Where an overlay of `size` sits in a frame of `frame` at one of the nine
// positions, inset by a margin.
QPointF placeIn(const QString &position, QSizeF size, QSizeF frame, QPointF offset = {})
{
    const double margin = frame.height() * 0.05;
    double x = (frame.width() - size.width()) / 2, y = (frame.height() - size.height()) / 2;
    if (position.contains("Left") || position == "left")
        x = margin;
    else if (position.contains("Right") || position == "right")
        x = frame.width() - size.width() - margin;
    if (position.startsWith("top"))
        y = margin;
    else if (position.startsWith("bottom"))
        y = frame.height() - size.height() - margin;
    return QPointF(x, y) + offset;
}

// Text on a dark plate, as Premiere's Name and Timecode overlays.
void drawLabel(QPainter &painter, const QString &text, const QString &position, double sizePercent, double opacity, QSizeF frame,
               QPointF offset = {})
{
    if (text.isEmpty())
        return;
    QFont font("DejaVu Sans Mono");
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(qMax(8, int(frame.height() * sizePercent / 100)));
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const QSizeF box(metrics.horizontalAdvance(text) + font.pixelSize(), metrics.height() + font.pixelSize() * 0.3);
    const QRectF rect(placeIn(position, box, frame, offset), box);
    painter.setOpacity(qBound(0.0, opacity / 100, 1.0));
    painter.fillRect(rect, QColor(0, 0, 0, 160));
    painter.setPen(Qt::white);
    painter.drawText(rect, Qt::AlignCenter, text);
    painter.setOpacity(1);
}

// Drop-frame counting applies at 29.97 and 59.94 only.
bool dropFrameRate(double fps) { return std::abs(fps * 1.001 - std::round(fps * 1.001)) < 0.01 && std::abs(fps - std::round(fps)) > 0.01
                                        && (std::lround(fps) == 30 || std::lround(fps) == 60); }

QString formatTimecode(qint64 frame, double fps, bool dropFrame = false)
{
    const int nominal = qMax(1, int(std::lround(fps)));
    dropFrame = dropFrame && dropFrameRate(fps);
    if (dropFrame) {
        // Frame count to display count: skip the dropped numbers.
        const int drop = nominal / 15; // 2 at 29.97, 4 at 59.94
        const qint64 perMinute = qint64(nominal) * 60 - drop, perTen = perMinute * 10 + drop;
        const qint64 tens = frame / perTen, rest = frame % perTen;
        frame += qint64(9) * drop * tens + (rest > drop ? drop * ((rest - drop) / perMinute) : 0);
    }
    const qint64 total = frame / nominal;
    return QString("%1:%2:%3").arg(total / 3600, 2, 10, QChar('0')).arg(total / 60 % 60, 2, 10, QChar('0'))
               .arg(total % 60, 2, 10, QChar('0'))
           + QChar(dropFrame ? ';' : ':') + QString("%1").arg(frame % nominal, 2, 10, QChar('0'));
}

// "HH:MM:SS:FF"; a ';' (or '.') before the frames at 29.97/59.94 counts drop
// frame, so 01:00:00;00 is 107892 frames, not 108000.
qint64 parseTimecode(const QString &text, double fps)
{
    const QStringList parts = text.split(QRegularExpression("[:;.]"));
    if (parts.size() != 4)
        return 0;
    const qint64 nominal = qMax<qint64>(1, std::llround(fps));
    const qint64 hours = parts[0].toLongLong(), minutes = parts[1].toLongLong();
    qint64 frame = ((hours * 60 + minutes) * 60 + parts[2].toLongLong()) * nominal + parts[3].toLongLong();
    const QChar separator = text.size() > parts[3].size() ? text.at(text.size() - parts[3].size() - 1) : QChar(':');
    if (separator != ':' && dropFrameRate(fps)) {
        const qint64 totalMinutes = hours * 60 + minutes;
        frame -= (nominal / 15) * (totalMinutes - totalMinutes / 10);
    }
    return frame;
}

bool isDropTimecode(const QString &text, double fps) { return (text.contains(';') || text.count('.') == 1) && dropFrameRate(fps); }

// The format's fixed frame for disc and broadcast presets.
void conform(const Exporter::Preset &preset, const TimelineState &state, Exporter::Settings &s)
{
    const double rate = double(state.fpsNum) / qMax(1, state.fpsDen);
    const bool wide = double(state.width) * state.settings.pixelAspect / qMax(1, state.height) > 1.5;
    if (preset.id == "mpeg2_dvd") {
        const bool pal = std::abs(rate - 25) < 0.5 || std::abs(rate - 50) < 0.5;
        s.width = 720;
        s.height = pal ? 576 : 480;
        s.fpsNum = pal ? 25 : 30000;
        s.fpsDen = pal ? 1 : 1001;
        // 16:9 or 4:3 anamorphic pixels.
        s.pixelAspect = (wide ? 16.0 / 9 : 4.0 / 3) * s.height / s.width;
    } else if (preset.id == "h264_bluray" || preset.id == "mpeg2_bluray" || preset.id == "mxf_xdcam") {
        s.width = 1920;
        s.height = 1080;
        s.pixelAspect = 1;
        // Blu-ray and XDCAM take 23.976, 24, 25 and 29.97 (interlaced at 25 and 29.97).
        static const QList<QPair<int, int>> rates{{24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}};
        const double wanted = s.fpsNum > 0 ? double(s.fpsNum) / s.fpsDen : rate;
        auto best = rates.first();
        for (const auto &r : rates)
            if (std::abs(double(r.first) / r.second - wanted) < std::abs(double(best.first) / best.second - wanted))
                best = r;
        s.fpsNum = best.first;
        s.fpsDen = best.second;
        if ((best.first == 25 || best.first == 30000) && s.fieldOrder == "progressive")
            s.fieldOrder = "upper";
    } else if (preset.id == "mxf_avcintra") {
        // AVC-Intra 100 in MXF OP1a: 1080 at 23.976, 25 or 29.97 (progressive
        // or interlaced, as set), or 720p at 50 or 59.94.
        s.pixelAspect = 1;
        const double wanted = s.fpsNum > 0 ? double(s.fpsNum) / s.fpsDen : rate;
        const bool upTo720 = (s.height > 0 ? s.height : state.height) <= 720 && wanted > 40;
        const bool pal = std::abs(wanted - 25) < 1 || std::abs(wanted - 50) < 1;
        s.width = upTo720 ? 1280 : 1920;
        s.height = upTo720 ? 720 : 1080;
        s.fpsNum = upTo720 ? (pal ? 50 : 60000) : pal ? 25 : wanted < 24.5 ? 24000 : 30000;
        s.fpsDen = s.fpsNum == 25 || s.fpsNum == 50 ? 1 : 1001;
        if (upTo720)
            s.fieldOrder = "progressive";
    } else if (preset.id == "p2") {
        // AVC-Intra 100 on P2: 720p at 50 or 59.94, 1080i at 25 or 29.97
        // frames, or 1080p at 23.976.
        s.pixelAspect = 1;
        const double wanted = s.fpsNum > 0 ? double(s.fpsNum) / s.fpsDen : rate;
        const bool upTo720 = (s.height > 0 ? s.height : state.height) <= 720 && wanted > 40;
        const bool pal = std::abs(wanted - 25) < 1 || std::abs(wanted - 50) < 1;
        s.width = upTo720 ? 1280 : 1920;
        s.height = upTo720 ? 720 : 1080;
        if (upTo720) {
            s.fpsNum = pal ? 50 : 60000;
            s.fpsDen = pal ? 1 : 1001;
            s.fieldOrder = "progressive";
        } else if (!pal && wanted < 24.5) {
            s.fpsNum = 24000;
            s.fpsDen = 1001;
            s.fieldOrder = "progressive";
        } else {
            s.fpsNum = pal ? 25 : 30000;
            s.fpsDen = pal ? 1 : 1001;
            s.fieldOrder = s.fieldOrder == "lower" ? "lower" : "upper";
        }
    }
    if (preset.kind == "audio" || preset.id == "gif" || (!takesHdr(preset.id) && preset.kind != "image"))
        s.colorSpace = "rec709";
    if (!takesInterlace(preset.id))
        s.fieldOrder = "progressive";
}

}

QString Exporter::loudnessReport(const QString &path)
{
    constexpr int rate = 48000, chunk = 48000;
    // A 5.1 deliverable is measured channel by channel (BS.1770 weights),
    // not as its stereo fold.
    int channels = 2;
    {
        AudioDecoder probe(path, rate);
        if (!probe.isOpen())
            return {};
        if (probe.channelCount() >= 6)
            channels = 6;
    }
    AudioDecoder decoder(path, rate, channels);
    if (!decoder.isOpen())
        return {};
    dsp::LoudnessMeter meter;
    meter.setup(rate);
    std::vector<float> buffer(size_t(chunk) * channels);
    for (qint64 at = 0; at < qint64(rate) * 3 * 3600 && !decoder.atEnd(); at += chunk) {
        decoder.read(at, chunk, buffer.data());
        meter.run(buffer.data(), chunk, channels);
    }
    const double integrated = meter.integrated();
    if (!(integrated > -70))
        return {};
    return tr("%1 LUFS, LRA %2 LU, %3 dBTP")
        .arg(integrated, 0, 'f', 1)
        .arg(meter.range(), 0, 'f', 1)
        .arg(meter.truePeakDb(), 0, 'f', 1);
}

QString Exporter::loudnessFilter(const QString &rawAudio, const Settings &s, double *measured, int rate,
                                 const std::function<bool()> &keepGoing)
{
    const QString target = QString("I=%1:TP=%2:LRA=11").arg(s.loudnessTarget).arg(s.truePeak);
    QProcess ffmpeg;
    ffmpeg.setStandardOutputFile(QProcess::nullDevice());
    ffmpeg.start("ffmpeg", {"-hide_banner", "-nostdin", "-nostats", "-f", "s16le", "-ar", QString::number(rate),
                            "-ac", QString::number(s.channels > 2 ? s.channels : 2), "-i", rawAudio, "-af", "loudnorm=" + target + ":print_format=json", "-f", "null", "-"});
    ffmpeg.closeWriteChannel();
    // The measurement comes last; anything before it only needs reading.
    QByteArray log;
    while (!ffmpeg.waitForFinished(100)) {
        if (ffmpeg.state() == QProcess::NotRunning)
            break;
        log += ffmpeg.readAllStandardError();
        if (log.size() > 256 * 1024)
            log = log.right(64 * 1024);
        if (keepGoing && !keepGoing()) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(5'000);
            return {};
        }
    }
    if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0)
        return {};
    log += ffmpeg.readAllStandardError();
    const qsizetype open = log.lastIndexOf('{'), close = log.lastIndexOf('}');
    if (open < 0 || close < open)
        return {};
    const QJsonObject json = QJsonDocument::fromJson(log.mid(open, close - open + 1)).object();
    const double integrated = json.value("input_i").toString().toDouble();
    if (measured)
        *measured = integrated;
    // Silence measures as -inf; leave it be.
    if (json.value("input_i").toString().contains("inf") || integrated < -70)
        return {};
    if (std::abs(integrated - s.loudnessTarget) <= s.loudnessTolerance)
        return {};
    return QString("loudnorm=%1:measured_I=%2:measured_TP=%3:measured_LRA=%4:measured_thresh=%5:offset=%6:linear=true")
        .arg(target, json.value("input_i").toString(), json.value("input_tp").toString(), json.value("input_lra").toString(),
             json.value("input_thresh").toString(), json.value("target_offset").toString());
}

QString Exporter::loudnormFilter(const Settings &s, double integrated, double truePeak, double range)
{
    // Silence (or a meter that saw nothing) measures below the gate; leave it.
    if (!(integrated > -70) || std::abs(integrated - s.loudnessTarget) <= s.loudnessTolerance)
        return {};
    const QString target = QString("I=%1:TP=%2:LRA=11").arg(s.loudnessTarget).arg(s.truePeak);
    const auto num = [](double v, double lo, double hi) { return QString::number(std::clamp(v, lo, hi), 'f', 2); };
    // measured_thresh is the BS.1770 relative gate, 10 LU under the gated
    // loudness; the offset only fine-tunes loudnorm's dynamic fallback, and
    // linear mode works its gain out from measured_I itself.
    return QString("loudnorm=%1:measured_I=%2:measured_TP=%3:measured_LRA=%4:measured_thresh=%5:offset=0:linear=true")
        .arg(target, num(integrated, -99, 0), num(std::isfinite(truePeak) ? truePeak : -99, -99, 99), num(range, 0, 99),
             num(integrated - 10, -99, 0));
}

bool Exporter::injectSpherical(const QString &path, const Settings &s, QSize size, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    // Walk the top-level boxes by seeking (an export can be many GB), with
    // 64-bit sizes (size 1 + largesize, as ffmpeg writes mdat past 4 GB) and
    // size 0 (to the end of the file). Only the moov is read into memory.
    const qint64 fileSize = file.size();
    qint64 moovAt = -1, moovSize = 0, mdatAt = -1;
    for (qint64 at = 0; at + 8 <= fileSize;) {
        file.seek(at);
        const QByteArray head = file.read(16);
        if (head.size() < 8)
            break;
        auto be = [&](int from, int bytes) {
            quint64 v = 0;
            for (int i = 0; i < bytes; ++i)
                v = v << 8 | uchar(head[from + i]);
            return v;
        };
        qint64 boxSize = qint64(be(0, 4));
        if (boxSize == 1) {
            if (head.size() < 16)
                break;
            boxSize = qint64(be(8, 8));
        } else if (boxSize == 0) {
            boxSize = fileSize - at;
        }
        if (boxSize < 8 || boxSize > fileSize - at)
            break;
        const QByteArray type = head.mid(4, 4);
        if (type == "moov") {
            moovAt = at;
            moovSize = boxSize;
        } else if (type == "mdat" && mdatAt < 0) {
            mdatAt = at;
        }
        at += boxSize;
    }
    if (moovAt < 0 || moovSize > (qint64(1) << 31)) {
        *error = QStringLiteral("no moov box");
        return false;
    }
    file.seek(moovAt);
    QByteArray data = file.read(moovSize);
    if (data.size() != moovSize) {
        *error = file.errorString();
        return false;
    }
    auto u32 = [&](qsizetype at) { return quint32(uchar(data[at])) << 24 | quint32(uchar(data[at + 1])) << 16 | quint32(uchar(data[at + 2])) << 8 | uchar(data[at + 3]); };
    auto put32 = [&](qsizetype at, quint32 v) {
        data[at] = char(v >> 24);
        data[at + 1] = char(v >> 16);
        data[at + 2] = char(v >> 8);
        data[at + 3] = char(v);
    };
    const qsizetype moov = 0;
    // The moov must come after the media, or growing it would move the samples.
    if (mdatAt > moovAt || u32(moov) != quint32(moovSize)) {
        *error = QStringLiteral("the movie header comes before the media");
        return false;
    }
    qsizetype trak = -1;
    for (qsizetype at = moov + 8; at + 8 <= moov + qsizetype(u32(moov));) {
        const quint32 boxSize = u32(at);
        if (boxSize < 8)
            break;
        if (data.mid(at + 4, 4) == "trak" && data.mid(at, boxSize).contains("vide")) {
            trak = at;
            break;
        }
        at += boxSize;
    }
    if (trak < 0) {
        *error = QStringLiteral("no video track");
        return false;
    }
    const QString stereo = s.vrLayout == "overUnder" ? "top-bottom" : s.vrLayout == "sideBySide" ? "left-right" : "mono";
    const int fullWidth = int(std::lround(size.width() * 360.0 / qBound(1.0, s.vrHorizontalFov, 360.0)));
    const int fullHeight = int(std::lround(size.height() * 180.0 / qBound(1.0, s.vrVerticalFov, 180.0)));
    const QByteArray xml = QString(
        "<?xml version=\"1.0\"?><rdf:SphericalVideo xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" "
        "xmlns:GSpherical=\"http://ns.google.com/videos/1.0/spherical/\">"
        "<GSpherical:Spherical>true</GSpherical:Spherical><GSpherical:Stitched>true</GSpherical:Stitched>"
        "<GSpherical:StitchingSoftware>A1Edit</GSpherical:StitchingSoftware>"
        "<GSpherical:ProjectionType>equirectangular</GSpherical:ProjectionType>"
        "<GSpherical:StereoMode>%1</GSpherical:StereoMode>"
        "<GSpherical:CroppedAreaImageWidthPixels>%2</GSpherical:CroppedAreaImageWidthPixels>"
        "<GSpherical:CroppedAreaImageHeightPixels>%3</GSpherical:CroppedAreaImageHeightPixels>"
        "<GSpherical:FullPanoWidthPixels>%4</GSpherical:FullPanoWidthPixels>"
        "<GSpherical:FullPanoHeightPixels>%5</GSpherical:FullPanoHeightPixels>"
        "<GSpherical:CroppedAreaLeftPixels>%6</GSpherical:CroppedAreaLeftPixels>"
        "<GSpherical:CroppedAreaTopPixels>%7</GSpherical:CroppedAreaTopPixels>"
        "</rdf:SphericalVideo>")
        .arg(stereo).arg(size.width()).arg(size.height()).arg(fullWidth).arg(fullHeight)
        .arg((fullWidth - size.width()) / 2).arg((fullHeight - size.height()) / 2).toUtf8();
    QByteArray box(8, 0);
    box += QByteArray::fromHex("ffcc8263f8554a938814587a02521fdd");
    box += xml;
    const qsizetype at = trak + 8;
    const quint32 grow = quint32(box.size());
    box[0] = char(grow >> 24);
    box[1] = char(grow >> 16);
    box[2] = char(grow >> 8);
    box[3] = char(grow);
    box.replace(4, 4, "uuid");
    put32(moov, u32(moov) + grow);
    put32(trak, u32(trak) + grow);
    data.insert(at, box);
    // Write the result to a new file beside the export and swap it in: the
    // original stays intact if the disk fills or the write fails.
    const QString temp = path + QStringLiteral(".vr~");
    QFile out(temp);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = out.errorString();
        return false;
    }
    auto copyRange = [&](qint64 from, qint64 to) {
        file.seek(from);
        QByteArray chunk;
        while (from < to) {
            chunk = file.read(qMin<qint64>(8 << 20, to - from));
            if (chunk.isEmpty() || out.write(chunk) != chunk.size())
                return false;
            from += chunk.size();
        }
        return true;
    };
    const bool written = copyRange(0, moovAt) && out.write(data) == data.size() && copyRange(moovAt + moovSize, fileSize) && out.flush();
    const QString writeError = out.errorString();
    out.close();
    file.close();
    if (!written || !replaceWith(temp, path)) {
        *error = written ? QStringLiteral("couldn't replace the export") : writeError;
        QFile::remove(temp);
        return false;
    }
    return true;
}

QString Exporter::rewrapSource(const SequenceSet &scene, qint64 from, qint64 to, double *startSeconds)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return {};
    // One media clip covers the whole range on the visible video tracks.
    const Clip *only = nullptr;
    for (const Clip &clip : state->clips) {
        const Track &track = state->tracks[clip.track];
        if (!track.video || track.hidden || !clip.enabled || clip.end() <= from || clip.start >= to)
            continue;
        if (only)
            return {};
        only = &clip;
    }
    if (!only || only->kind != "media" || only->start > from || only->end() < to || std::abs(only->speed - 1) > 1e-9 || only->reverse
        || (only->transIn > 0 && only->start + only->transIn > from) || (only->transOut > 0 && only->end() - only->transOut < to))
        return {};
    // Untouched: no effects beyond Motion, Opacity and Time Remapping as they come.
    for (const Effect &effect : only->effects) {
        const EffectDef *def = effects::find(effect.type);
        if (!effect.enabled)
            continue;
        if (!def || !def->intrinsic)
            return {};
        const Effect fresh = effects::make(effect.type);
        for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
            if (it->animated() || std::abs(it->value - fresh.params.value(it.key()).value) > 1e-9)
                return {};
    }
    const MediaInfo info = MediaInfo::probe(only->path);
    static const QStringList essences{"mpeg2video", "dnxhd", "prores", "h264", "jpeg2000", "dvvideo", "hevc"};
    if (!info.hasVideo || !essences.contains(info.videoCodec) || info.width != state->width || info.height != state->height
        || qint64(info.fpsNum) * state->fpsDen != qint64(state->fpsNum) * info.fpsDen)
        return {};
    if (startSeconds)
        *startSeconds = double(only->in + (from - only->start)) * state->fpsDen / state->fpsNum;
    return only->path;
}

static bool &fellBackFlag()
{
    static thread_local bool flag = false;
    return flag;
}

QStringList Exporter::gpuH264Arguments(int qp, int gop)
{
    const QSet<QString> &working = workingHardwareEncoders();
    const QString q = QString::number(qp);
    QStringList a;
    if (working.contains("h264_nvenc"))
        a = {"-c:v", "h264_nvenc", "-preset", "p3", "-rc", "vbr", "-cq", q, "-b:v", "0", "-pix_fmt", "yuv420p"};
    else if (working.contains("h264_amf"))
        a = {"-c:v", "h264_amf", "-usage", "transcoding", "-quality", "speed", "-rc", "cqp", "-qp_i", q, "-qp_p", q, "-pix_fmt", "nv12"};
    else if (working.contains("h264_qsv"))
        a = {"-c:v", "h264_qsv", "-preset", "veryfast", "-global_quality", q, "-pix_fmt", "nv12"};
    else if (working.contains("h264_videotoolbox#quality"))
        a = {"-c:v", "h264_videotoolbox", "-allow_sw", "0", "-q:v", QString::number(qBound(30, 100 - qp * 2, 80)), "-pix_fmt", "nv12"};
    else if (working.contains("h264_mf"))
        a = {"-c:v", "h264_mf", "-hw_encoding", "1", "-rate_control", "quality", "-quality", QString::number(qBound(30, 110 - qp * 2, 90)),
             "-pix_fmt", "nv12"};
    if (!a.isEmpty() && gop > 0)
        a += QStringList{"-g", QString::number(gop)};
    return a;
}

bool Exporter::lastRunFellBack() { return fellBackFlag(); }

namespace {

// Effect files (a graphic's image layer, a particle sprite, a reverb's
// impulse) set but gone from disk: the render falls back without them (no
// image, dots, a dry signal), so the export says so first, like a matte that
// isn't ready. One line per missing file, for the clips in [from, to), their
// tracks' and submixes' inserts, and nested sequences' clips.
void collectMissingFiles(const SequenceSet &scene, int sequence, double from, double to, int depth, QSet<QString> *seen,
                         QStringList *out)
{
    const TimelineState *st = scene.find(sequence);
    if (!st || depth > 8)
        return;
    auto check = [&](const QVector<Effect> &list, const QString &owner) {
        for (const Effect &e : list) {
            if (!e.enabled)
                continue;
            const EffectDef *def = effects::find(e.type);
            if (!def)
                continue;
            for (const StringDef &sd : def->strings) {
                if (sd.kind != QLatin1String("file"))
                    continue;
                const QString file = e.strings.value(sd.key).toString();
                if (file.isEmpty() || seen->contains(owner + QLatin1Char('\n') + file) || QFileInfo::exists(file))
                    continue;
                seen->insert(owner + QLatin1Char('\n') + file);
                out->append(Exporter::tr("“%1”: %2's file %3 is missing. Relink it in Effect Controls.")
                                .arg(owner, def->name, QDir::toNativeSeparators(file)));
            }
        }
    };
    QSet<int> busy;
    for (const Clip &stored : st->clips) {
        if (!stored.enabled || stored.start >= to || stored.end() <= from)
            continue;
        busy.insert(stored.track);
        if (stored.kind == "sequence") {
            if (const TimelineState *inner = scene.find(stored.sequenceId)) {
                const double a = stored.sourceAt(std::max<double>(from, stored.start)),
                             b = stored.sourceAt(std::min<double>(to, stored.end()) - 1);
                const double ratio = inner->fps() / std::max(1e-6, st->fps());
                collectMissingFiles(scene, stored.sequenceId, std::floor(std::min(a, b) * ratio),
                                    std::ceil(std::max(a, b) * ratio) + 1, depth + 1, seen, out);
            }
        }
        Clip scratch;
        const Clip &clip = st->withMasterEffects(stored, scratch);
        check(clip.effects, clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name);
    }
    for (int i = 0; i < st->tracks.size(); ++i)
        if (busy.contains(i) && !st->tracks[i].effects.isEmpty())
            check(st->tracks[i].effects, st->tracks[i].name.isEmpty() ? Exporter::tr("Track %1").arg(i + 1) : st->tracks[i].name);
    for (int i = 0; i < st->submixes.size(); ++i)
        if (!busy.isEmpty())
            check(st->submixes[i].effects,
                  st->submixes[i].name.isEmpty() ? Exporter::tr("Submix %1").arg(i + 1) : st->submixes[i].name);
}

}

QStringList Exporter::effectProblems(const SequenceSet &scene, qint64 from, qint64 to)
{
    QStringList out = bgremove::exportProblems(scene, from, to);
    QSet<QString> seen;
    collectMissingFiles(scene, scene.root, double(from), double(to), 0, &seen, &out);
    return out;
}


bool Exporter::run(const SequenceSet &scene, qint64 from, qint64 to, const QString &destination, const QString &presetId,
                   const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                   const RenderOptions &options, QString *rendererName, const Settings &settings)
{
    // Whether the user stopped it: a cancel isn't a failure to retry.
    bool &t_fellBack = fellBackFlag();
    bool canceled = false;
    const std::function<bool(double)> watched = [&](double value) {
        const bool keep = !progress || progress(value);
        canceled |= !keep;
        return keep;
    };
    t_fellBack = false;
    // An effect that isn't ready leaves its clip as it is: a cut-out
    // exported as the full picture with solid alpha. Refused unless asked.
    if (!settings.ignoreEffectProblems) {
        if (const QStringList problems = effectProblems(scene, from, to); !problems.isEmpty()) {
            if (error)
                *error = tr("Not exported: %1").arg(problems.join(QLatin1Char(' ')));
            return false;
        }
    }
    // Encode and sign entirely inside a private directory. In particular
    // a failed GPU retry, rewrap or P2 finalization cannot touch old output.
    const QFileInfo target(destination);
    const QDir dest = target.absoluteDir();
    QTemporaryDir job(dest.filePath(".a1edit-export-XXXXXX"));
    if (!job.isValid() || target.fileName().isEmpty() || target.fileName() == "." || target.fileName() == "..") {
        if (error)
            *error = tr("Couldn't create export files in %1.").arg(dest.path());
        return false;
    }
    const QString path = job.filePath(target.fileName());
    const int mattesMissed = bgremove::renderFailures();
    QString firstError;
    if (!encode(scene, from, to, path, presetId, watched, &firstError, preferGpu, options, rendererName, settings)) {
        // A GPU encoder fails for reasons the file has nothing to do with:
        // NVENC's session limit with OBS or Discord open, no GPU memory
        // left, a size or bit depth this card's encoder lacks, a driver
        // reset. The same export in software, said in the renderer's name,
        // rather than "ffmpeg failed".
        const QString software = gpuCodec(presetId);
        bool retried = false;
        if (!canceled && !software.isEmpty()) {
            for (const Preset &preset : availablePresets())
                retried |= preset.id == software;
        }
        if (!retried) {
            if (error)
                *error = firstError;
            return false;
        }
        qWarning().noquote() << "GPU encoder" << presetId << "failed (" + firstError.simplified() + "); encoding with" << software << "on the CPU";
        QFile::remove(path);
        if (!encode(scene, from, to, path, software, watched, error, preferGpu, options, rendererName, settings))
            return false;
        t_fellBack = true;
        if (rendererName)
            *rendererName = tr("%1; encoded on the CPU, the GPU encoder failed").arg(*rendererName);
    }
    // A cut-out that couldn't be made mid-render (its analysis failed, its
    // files went missing and couldn't be made again): the file would show
    // those frames uncut, so it's removed.
    if (!settings.ignoreEffectProblems && bgremove::renderFailures() != mattesMissed) {
        if (QFileInfo(path).isFile())
            QFile::remove(path);
        if (error)
            *error = tr("Remove Background couldn't make the cut-out for some frames, so the export was stopped.");
        return false;
    }
    // Signed once the file is complete, before it goes anywhere.
    // Image sequences, P2 cards and "no muxer" leave no file at `path` (their
    // output is a folder or a pair): those aren't signed, rather than failing
    // an export that succeeded.
    if (settings.contentCredentials && QFileInfo(path).isFile() && !applyCredentials(path, settings, error))
        return false;
    const QDir stage(job.path());
    const auto names = stage.entryList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    QLockFile lock(dest.filePath("." + target.completeBaseName() + ".a1edit-export.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        if (error)
            *error = tr("Couldn't lock %1 for export. Check for another export and retry.").arg(destination);
        return false;
    }
    if (!delivery::publish(stage, dest, names, error))
        return false;
    if (!settings.ftp)
        return true;
    QList<QPair<QString, QString>> files;
    for (const auto &name : names) {
        const QString file = dest.filePath(name);
        if (QFileInfo(file).isDir()) {
            QDirIterator it(file, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString part = it.next();
                files.append({part, dest.relativeFilePath(part)});
            }
        } else {
            files.append({file, name});
        }
    }
    return ftpUpload(destination, settings, progress, error, files);
}

QString Exporter::c2patool()
{
    const QString beside = QCoreApplication::applicationDirPath() + "/c2patool";
    if (QFileInfo(beside).isExecutable())
        return beside;
    return QStandardPaths::findExecutable("c2patool");
}

bool Exporter::credentialsFormat(const QString &extension)
{
    // What c2patool embeds a manifest in.
    return QStringList{"mp4", "mov", "m4a", "wav", "jpg", "png", "tif", "mp3"}.contains(extension.toLower());
}

QJsonObject Exporter::credentialsManifest(const Settings &s, const QString &path)
{
    QJsonObject manifest{
        {"claim_generator_info", QJsonArray{QJsonObject{{"name", "A1Edit"}, {"version", QCoreApplication::applicationVersion().isEmpty()
                                                                                                ? QStringLiteral("1.0")
                                                                                                : QCoreApplication::applicationVersion()}}}},
        {"title", s.title.isEmpty() ? QFileInfo(path).fileName() : s.title},
    };
    QJsonArray assertions{QJsonObject{
        {"label", "c2pa.actions"},
        {"data", QJsonObject{{"actions", QJsonArray{QJsonObject{{"action", "c2pa.created"},
                                                                {"softwareAgent", "A1Edit"},
                                                                // An edit: a mix of whatever went into it.
                                                                {"digitalSourceType", "http://cv.iptc.org/newscodes/digitalsourcetype/composite"},
                                                                {"when", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}}}}}}}};
    if (!s.credentialsAuthor.trimmed().isEmpty())
        assertions.append(QJsonObject{
            {"label", "stds.schema-org.CreativeWork"},
            {"data", QJsonObject{{"@context", "https://schema.org"}, {"@type", "CreativeWork"},
                                 {"author", QJsonArray{QJsonObject{{"@type", "Person"}, {"name", s.credentialsAuthor.trimmed()}}}}}}});
    manifest.insert("assertions", assertions);
    if (!s.credentialsCert.isEmpty() && !s.credentialsKey.isEmpty()) {
        manifest.insert("sign_cert", s.credentialsCert);
        manifest.insert("private_key", s.credentialsKey);
        manifest.insert("alg", "es256");
    }
    return manifest;
}

bool Exporter::applyCredentials(const QString &path, const Settings &s, QString *error)
{
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    const QString tool = c2patool();
    if (tool.isEmpty())
        return fail(tr("Content Credentials need c2patool (the C2PA open-source tool) on the PATH or beside A1Edit."));
    if (!credentialsFormat(QFileInfo(path).suffix()))
        return fail(tr("Content Credentials can't be embedded in .%1 files.").arg(QFileInfo(path).suffix()));
    if (s.credentialsCert.isEmpty() != s.credentialsKey.isEmpty())
        return fail(tr("Content Credentials need both a certificate and its private key (or neither, to test)."));
    QTemporaryDir work(QFileInfo(path).absolutePath() + "/.a1edit-c2pa-XXXXXX");
    if (!work.isValid())
        return fail(tr("Couldn't sign %1: no room for a temporary file.").arg(QFileInfo(path).fileName()));
    const QString manifestPath = work.filePath("manifest.json");
    {
        QFile file(manifestPath);
        if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(credentialsManifest(s, path)).toJson()) < 0)
            return fail(tr("Couldn't write the Content Credentials manifest."));
    }
    const QString signedPath = work.filePath("signed." + QFileInfo(path).suffix());
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(tool, {path, "-m", manifestPath, "-o", signedPath, "-f"});
    if (!process.waitForFinished(10 * 60 * 1000) || process.exitCode() != 0 || !QFileInfo::exists(signedPath)) {
        const QString output = QString::fromUtf8(process.readAll()).trimmed();
        return fail(tr("c2patool couldn't sign the file: %1").arg(output.section('\n', -1).left(300)));
    }
    // Into place over the export (same folder, so a rename); if that fails
    // the unsigned export stays, and the signed copy is kept beside it.
    if (!replaceWith(signedPath, path)) {
        const QString kept = path + QStringLiteral(".signed");
        QFile::remove(kept);
        QFile::rename(signedPath, kept);
        return fail(tr("Couldn't put the signed file in place; it was saved as %1.").arg(kept));
    }
    return true;
}

QJsonObject Exporter::readCredentials(const QString &path)
{
    const QString tool = c2patool();
    if (tool.isEmpty())
        return {};
    QProcess process;
    process.start(tool, {path});
    if (!process.waitForFinished(60'000) || process.exitCode() != 0)
        return {};
    return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
}

QList<QPair<QString, QString>> Exporter::outputFiles(const QString &path)
{
    QList<QPair<QString, QString>> files;
    const QFileInfo info(path);
    const QDir dir = info.dir();
    if (info.isFile()) {
        files.append({info.absoluteFilePath(), info.fileName()});
        // Sidecars: captions, XMP, the separate audio of "no muxer".
        // Only `<name>.<sidecar extension>`: an older `clip.final.mp4` or a
        // `clip.prproj` beside the export isn't part of it (and would be
        // uploaded, or moved away with "delete local").
        static const QSet<QString> sidecars = [] {
            QSet<QString> set{"xmp", "264", "265", "m2v", "m4v", "ivf", "aac", "ac3", "mp3", "mp2", "wav"};
            for (const QString &format : captionexport::formats())
                set.insert(captionexport::extension(format).toLower());
            return set;
        }();
        for (const QFileInfo &side : dir.entryInfoList({info.completeBaseName() + ".*"}, QDir::Files, QDir::Name))
            if (side.fileName() != info.fileName() && side.completeBaseName() == info.completeBaseName()
                && sidecars.contains(side.suffix().toLower()))
                files.append({side.absoluteFilePath(), side.fileName()});
        return files;
    }
    // A folder of the export's name: a P2 card, an image sequence.
    const QString folder = dir.filePath(info.completeBaseName());
    if (!QFileInfo(folder).isDir())
        return files;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        files.append({file, info.completeBaseName() + "/" + QDir(folder).relativeFilePath(file)});
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool Exporter::ftpUpload(const QString &path, const Settings &s, const std::function<bool(double)> &progress, QString *error,
                         const QList<QPair<QString, QString>> &delivered)
{
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    QString server = s.ftpServer.trimmed();
    server.remove(QRegularExpression("^ftp://", QRegularExpression::CaseInsensitiveOption));
    while (server.endsWith('/'))
        server.chop(1);
    if (server.isEmpty())
        return fail(tr("The FTP destination has no server."));
    const auto files = delivered.isEmpty() ? outputFiles(path) : delivered;
    if (files.isEmpty())
        return fail(tr("Nothing to upload: %1 isn't there.").arg(QFileInfo(path).fileName()));
    if (QStandardPaths::findExecutable("curl").isEmpty())
        return fail(tr("The FTP destination needs curl."));
    // The remote folder: relative to the login folder, or from the root
    // ("%2F", RFC 1738) when it starts with a slash.
    QString base = "ftp://" + server + ":" + QString::number(s.ftpPort) + "/";
    const QString directory = s.ftpDirectory.trimmed();
    if (directory.startsWith('/'))
        base += "%2F";
    for (const QString &part : directory.split('/', Qt::SkipEmptyParts))
        base += QString::fromLatin1(QUrl::toPercentEncoding(part)) + "/";
    // curl's settings go in on stdin, so the password never shows in the
    // process list.
    auto quoted = [](QString v) { return "\"" + v.replace('\\', "\\\\").replace('"', "\\\"") + "\""; };
    for (int i = 0; i < files.size(); ++i) {
        QString url = base;
        const QStringList parts = files[i].second.split('/');
        for (int p = 0; p < parts.size(); ++p)
            url += QString::fromLatin1(QUrl::toPercentEncoding(parts[p])) + (p + 1 < parts.size() ? "/" : "");
        QByteArray config;
        config += "url = " + quoted(url).toUtf8() + "\n";
        config += "upload-file = " + quoted(files[i].first).toUtf8() + "\n";
        if (!s.ftpUser.isEmpty())
            config += "user = " + quoted(s.ftpUser + ":" + s.ftpPassword).toUtf8() + "\n";
        QProcess curl;
        curl.start("curl", {"--silent", "--show-error", "--ftp-create-dirs", "--connect-timeout", "20", "--retry",
                            QString::number(s.ftpRetries), "--retry-connrefused", "--config", "-"});
        if (!curl.waitForStarted())
            return fail(tr("The FTP destination needs curl."));
        curl.write(config);
        curl.closeWriteChannel();
        while (!curl.waitForFinished(200)) {
            if (curl.state() == QProcess::NotRunning)
                break;
            if (progress && !progress(1)) {
                curl.kill();
                curl.waitForFinished();
                return fail(tr("Upload canceled."));
            }
        }
        if (curl.exitStatus() != QProcess::NormalExit || curl.exitCode() != 0) {
            const QString why = QString::fromUtf8(curl.readAllStandardError()).trimmed().remove(QRegularExpression("^curl: \\(\\d+\\) "));
            return fail(tr("Exported, but the FTP upload of %1 failed: %2").arg(files[i].second, why.isEmpty() ? tr("no answer") : why));
        }
    }
    if (s.ftpDeleteLocal) {
        // Never recursively remove a destination that may have acquired
        // unrelated files during upload.
        for (const auto &file : files)
            if (!QFile::moveToTrash(file.first))
                QFile::remove(file.first);
    }
    return true;
}

namespace {

QStringList probeVideoStream(const QString &path);

// First video stream's codec, profile, and pixel format, read in-process via
// libavformat (matching ffprobe's codec_name / profile / pix_fmt). Kept per
// file (path, size, modified time) so repeated Export dialog forecast and
// render-bar queries hit RAM in microseconds.
QStringList videoStreamOf(const QString &path)
{
    static QMutex lock;
    static QHash<QString, std::pair<QString, QStringList>> known;
    const QFileInfo info(path);
    const QString stamp = QString::number(info.size()) + ':' + QString::number(info.lastModified().toMSecsSinceEpoch());
    {
        QMutexLocker locked(&lock);
        if (const auto it = known.constFind(path); it != known.cend() && it->first == stamp)
            return it->second;
    }
    const QStringList stream = probeVideoStream(path);
    QMutexLocker locked(&lock);
    if (known.size() > 512)
        known.clear();
    known.insert(path, {stamp, stream});
    return stream;
}

QStringList probeVideoStream(const QString &path)
{
    if (path.isEmpty())
        return {};
    AVFormatContext *format = nullptr;
    if (avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr) < 0)
        return {};
    auto close = qScopeGuard([&] { avformat_close_input(&format); });

#ifdef AV_PROFILE_UNKNOWN
    constexpr int kProfileUnknown = AV_PROFILE_UNKNOWN;
#else
    constexpr int kProfileUnknown = FF_PROFILE_UNKNOWN;
#endif

    auto findVideoStream = [](AVFormatContext *ctx) -> int {
        const int idx = av_find_best_stream(ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (idx >= 0 && (ctx->streams[idx]->disposition & AV_DISPOSITION_ATTACHED_PIC))
            return -1;
        return idx;
    };

    int videoIdx = findVideoStream(format);
    bool needStreamInfo = false;
    if (videoIdx < 0) {
        // Headerless containers may not populate streams until find_stream_info().
        needStreamInfo = format->nb_streams == 0;
        for (unsigned i = 0; !needStreamInfo && i < format->nb_streams; ++i)
            if (!format->streams[i]->codecpar || format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_UNKNOWN)
                needStreamInfo = true;
    } else {
        const AVCodecParameters *par = format->streams[videoIdx]->codecpar;
        // MOV/MXF DNxHR and AVC-Intra can leave profile or pix_fmt unknown
        // until avformat_find_stream_info() inspects the first video packet.
        needStreamInfo = !par || par->codec_id == AV_CODEC_ID_NONE
                         || par->profile == kProfileUnknown
                         || par->format == AV_PIX_FMT_NONE;
        if (needStreamInfo) {
            // Skip audio/data/subtitle streams so find_stream_info only reads
            // what is needed for the selected video stream.
            for (unsigned i = 0; i < format->nb_streams; ++i)
                if (int(i) != videoIdx)
                    format->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    if (needStreamInfo) {
        if (avformat_find_stream_info(format, nullptr) < 0)
            return {};
        videoIdx = findVideoStream(format);
    }
    if (videoIdx < 0)
        return {};

    const AVCodecParameters *par = format->streams[videoIdx]->codecpar;
    if (!par || par->codec_id == AV_CODEC_ID_NONE)
        return {};
    const char *codecName = avcodec_get_name(par->codec_id);
    const char *profileName = avcodec_profile_name(par->codec_id, par->profile);
    const char *pixFmtName = av_get_pix_fmt_name(static_cast<AVPixelFormat>(par->format));
    const QString codec = codecName ? QString::fromLatin1(codecName) : QString();
    const QString profile = profileName ? QString::fromLatin1(profileName)
                          : (par->profile != kProfileUnknown ? QString::number(par->profile) : QStringLiteral("unknown"));
    const QString pixFmt = pixFmtName ? QString::fromLatin1(pixFmtName) : QString();
    return {codec, profile, pixFmt};
}

// ffprobe's name for what the preset writes.
QString probedProfile(const Exporter::Preset &preset, const Exporter::Settings &s)
{
    const QString profile = profileOf(preset, s).toLower();
    if (isProres(preset.id)) {
        static const QHash<QString, QString> names{{"proxy", "Proxy"}, {"lt", "LT"}, {"standard", "Standard"}, {"hq", "HQ"},
                                                   {"4444", "4444"}, {"4444xq", "XQ"}, {"xq", "XQ"}};
        return names.value(profile);
    }
    if (isAvcIntra(preset.id))
        return "High 4:2:2 Intra";
    if (isDnx(preset.id)) {
        static const QHash<QString, QString> names{{"lb", "DNXHR LB"}, {"lq", "DNXHR LB"}, {"sq", "DNXHR SQ"}, {"hq", "DNXHR HQ"},
                                                   {"hqx", "DNXHR HQX"}, {"444", "DNXHR 444"}};
        return names.value(profile);
    }
    return {};
}

bool runFfmpeg(const QStringList &arguments, const std::function<bool()> &keepGoing, QString *log = nullptr)
{
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", arguments);
    // Never started (no ffmpeg on PATH, not executable): a failure, not the
    // NormalExit/0 a process that never ran reports.
    if (!ffmpeg.waitForStarted(10000)) {
        if (log)
            *log = QCoreApplication::translate("Exporter", "ffmpeg couldn't be started.");
        return false;
    }
    while (!ffmpeg.waitForFinished(200)) {
        if (ffmpeg.state() == QProcess::NotRunning)
            break;
        if (keepGoing && !keepGoing()) {
            ffmpeg.kill();
            ffmpeg.waitForFinished();
            return false;
        }
    }
    if (log)
        *log = QString::fromUtf8(ffmpeg.readAllStandardError());
    return ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0;
}

}

namespace {
// The clip shown on top at `frame` (highest visible video track, enabled
// media), and the frames [from, to) it stays the answer; -1 for none.
int topClipAt(const TimelineState &state, qint64 frame, qint64 *from, qint64 *to)
{
    // `to` also stops where a clip on a track above starts.
    *from = frame;
    qint64 next = std::numeric_limits<qint64>::max();
    for (int t = state.tracks.size() - 1; t >= 0; --t) {
        if (!state.tracks[t].video || state.tracks[t].hidden)
            continue;
        int found = -1;
        for (const int index : state.clipsOnTrack(t)) {
            const Clip &clip = state.clips[index];
            if (!clip.enabled || clip.kind != "media" || clip.path.isEmpty())
                continue;
            if (frame >= clip.start && frame < clip.end())
                found = index;
            else if (clip.start > frame)
                next = std::min(next, clip.start);
        }
        if (found >= 0) {
            *from = state.clips[found].start;
            *to = std::min(next, state.clips[found].end());
            return found;
        }
    }
    *to = next;
    return -1;
}
}

QString Exporter::overlayText(const Settings &s, const QString &source, const QString &output)
{
    QString body;
    if (s.nameFormat == "source")
        body = QFileInfo(source).fileName();
    else if (s.nameFormat == "sourceNoExt")
        body = QFileInfo(source).completeBaseName();
    else if (s.nameFormat == "output")
        body = QFileInfo(output).fileName();
    else if (s.nameFormat == "outputNoExt")
        body = QFileInfo(output).completeBaseName();
    else if (s.nameFormat != "prefixSuffix")
        body = s.nameOverlay;
    return s.namePrefix + body + s.nameSuffix;
}

QString Exporter::mediaTimecode(const QString &startTimecode, double mediaFps, double seconds, bool frames)
{
    const double fps = mediaFps > 0 ? mediaFps : 30;
    const qint64 frame = parseTimecode(startTimecode, fps) + qMax<qint64>(0, std::llround(seconds * fps));
    return frames ? QString::number(frame) : formatTimecode(frame, fps, isDropTimecode(startTimecode, fps));
}

QVariantList Exporter::smartRenderForecast(const QString &presetId, bool useInOut, const QVariantMap &settingsMap) const
{
    const TimelineState *state = m_scene.find(m_scene.root);
    if (!state)
        return {};
    qint64 from = 0, to = 0;
    range(*state, useInOut, settingsMap, &from, &to);
    return smartRenderForecastFor(m_scene, presetId, from, to, Settings::fromMap(settingsMap));
}

QVariantList Exporter::smartRenderForecastFor(const SequenceSet &scene, const QString &presetId, qint64 from, qint64 to, const Settings &s)
{
    QVariantList out;
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return out;
    auto pushSpan = [&](qint64 a, qint64 b, const QString &status, const QString &reason) {
        if (b <= a)
            return;
        if (!out.isEmpty()) {
            QVariantMap last = out.last().toMap();
            if (last.value("status").toString() == status && last.value("reason").toString() == reason
                && last.value("to").toLongLong() == a) {
                last["to"] = b;
                last["endTimecode"] = state->timecode(b);
                out.last() = last;
                return;
            }
        }
        out.append(QVariantMap{
            {"from", a}, {"to", b},
            {"startTimecode", state->timecode(a)}, {"endTimecode", state->timecode(b)},
            {"status", status}, {"reason", reason}
        });
    };

    const QList<Preset> allPresets = availablePresets();
    const auto presetIt = std::find_if(allPresets.cbegin(), allPresets.cend(), [&](const Preset &p) { return p.id == presetId; });
    if (presetIt == allPresets.cend()) {
        pushSpan(from, to, QStringLiteral("unknown"), tr("Unknown export preset."));
        return out;
    }
    const Preset *preset = &*presetIt;
    if (!s.smartRender) {
        pushSpan(from, to, QStringLiteral("encode"), tr("Smart rendering is disabled in export settings."));
        return out;
    }
    if (!isProres(presetId) && !isDnx(presetId) && presetId != "mxf_avcintra") {
        pushSpan(from, to, QStringLiteral("encode"), tr("Preset %1 requires full encoding (smart render supports ProRes, DNx, and AVC-Intra MXF).").arg(preset->label));
        return out;
    }
    // Check global settings that force a full encode (shared logic with smartEncode()).
    QString globalReason;
    if ((s.width > 0 && s.width != state->width) || (s.height > 0 && s.height != state->height))
        globalReason = tr("Output resolution differs from sequence size.");
    else if (s.fpsNum > 0 && qint64(s.fpsNum) * state->fpsDen != qint64(state->fpsNum) * s.fpsDen)
        globalReason = tr("Output frame rate differs from sequence frame rate.");
    else if (s.colorSpace != "rec709" || hdr::workingTransfer(state->settings.workingColorSpace) != 0)
        globalReason = tr("Color space / HDR conversion requires re-encoding.");
    else if (s.alpha || s.alphaOnly || s.vr || s.fieldOrder != "progressive")
        globalReason = tr("Alpha, VR, or interlaced output requires re-encoding.");
    else if (s.cropLeft != 0 || s.cropTop != 0 || s.cropRight != 0 || s.cropBottom != 0)
        globalReason = tr("Output crop requires re-encoding.");
    else if (s.captions == "burn" || (s.captions == "keep" && state->showCaptions && !state->captions.isEmpty()))
        globalReason = tr("Burned-in captions require re-encoding.");
    else if (s.effects && (!s.lut.isEmpty() || !s.imageOverlay.isEmpty() || !s.nameOverlay.isEmpty() || s.timecodeOverlay
                           || s.videoLimiter || !s.toneMapping.isEmpty() || s.sdrConform || s.loudness))
        globalReason = tr("Export-level LUT, overlay, or limiter requires re-encoding.");
    if (!globalReason.isEmpty()) {
        pushSpan(from, to, QStringLiteral("encode"), globalReason);
        return out;
    }

    const QString wantProfile = probedProfile(*preset, s), wantFormat = pixelFormat(*preset, s, false);
    const QString wantCodec = isProres(preset->id) ? QStringLiteral("prores")
                            : isAvcIntra(preset->id) ? QStringLiteral("h264") : QStringLiteral("dnxhd");
    if (wantProfile.isEmpty()) {
        pushSpan(from, to, QStringLiteral("unknown"), tr("Target codec profile could not be determined."));
        return out;
    }

    QVector<qint64> cuts{from, to};
    for (const Clip &clip : state->clips) {
        if (clip.track < 0 || clip.track >= state->tracks.size() || !state->tracks[clip.track].video)
            continue;
        for (const qint64 f : {clip.start, clip.end(), clip.start + clip.transIn, clip.end() - clip.transOut})
            if (f > from && f < to)
                cuts.append(f);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    QHash<QString, QString> streamMismatchReason;
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const qint64 a = cuts[i], b = cuts[i + 1];
        double start = 0;
        QString source = rewrapSource(scene, a, b, &start);
        bool fromPreview = false;
        if (source.isEmpty() && s.usePreviews && PreviewCache::instance()->previewFor(scene, a, b, &source, &start))
            fromPreview = true;
        if (!source.isEmpty()) {
            if (!streamMismatchReason.contains(source)) {
                const QStringList stream = videoStreamOf(source);
                const MediaInfo probed = MediaInfo::probe(source);
                if (stream.size() < 3)
                    streamMismatchReason.insert(source, tr("unknown"));
                else if (!probed.hdr.isEmpty())
                    streamMismatchReason.insert(source, tr("HDR source requires Rec. 709 tone-mapping."));
                else if (stream[0] != wantCodec || stream[1] != wantProfile || stream[2] != wantFormat)
                    streamMismatchReason.insert(source, tr("Source codec (%1 / %2) differs from preset (%3 / %4).")
                                                            .arg(stream[0], stream[1], wantCodec, wantProfile));
                else
                    streamMismatchReason.insert(source, QString());
            }
            const QString mismatch = streamMismatchReason.value(source);
            if (mismatch.isEmpty()) {
                pushSpan(a, b, QStringLiteral("eligible"),
                         fromPreview ? tr("Eligible (estimate): rendered preview matches %1.").arg(preset->label)
                                     : tr("Eligible (estimate): untouched clip matches %1.").arg(preset->label));
            } else if (mismatch == "unknown") {
                pushSpan(a, b, QStringLiteral("unknown"), tr("Source stream metadata unavailable (estimate)."));
            } else {
                pushSpan(a, b, QStringLiteral("encode"), mismatch);
            }
            continue;
        }
        // Explain why rewrapSource rejected [a, b).
        QVector<const Clip *> active;
        for (const Clip &clip : state->clips) {
            const Track &track = state->tracks[clip.track];
            if (!track.video || track.hidden || !clip.enabled || clip.end() <= a || clip.start >= b)
                continue;
            active.append(&clip);
        }
        QString why;
        if (active.isEmpty())
            why = tr("Empty gap (black frames must be encoded).");
        else if (active.size() > 1)
            why = tr("Composited multi-track layers (%1 clips) require encoding.").arg(active.size());
        else {
            const Clip *c = active.first();
            if (c->kind != "media")
                why = tr("Generated / graphic / nested clip requires encoding.");
            else if (std::abs(c->speed - 1.0) > 1e-9 || c->reverse)
                why = tr("Speed / reverse retiming requires encoding.");
            else if ((c->transIn > 0 && c->start + c->transIn > a) || (c->transOut > 0 && c->end() - c->transOut < b))
                why = tr("Transition requires encoding.");
            else {
                QString fxName;
                for (const Effect &fx : c->effects) {
                    if (!fx.enabled) continue;
                    const EffectDef *def = effects::find(fx.type);
                    if (!def || !def->intrinsic) { fxName = def ? def->name : fx.type; break; }
                    const Effect fresh = effects::make(fx.type);
                    for (auto it = fx.params.begin(); it != fx.params.end(); ++it)
                        if (it->animated() || std::abs(it->value - fresh.params.value(it.key()).value) > 1e-9) {
                            fxName = def->name;
                            break;
                        }
                    if (!fxName.isEmpty()) break;
                }
                if (!fxName.isEmpty())
                    why = tr("Applied or modified effect (%1) requires encoding.").arg(fxName);
                else
                    why = tr("Source size, frame rate, or codec does not match sequence.");
            }
        }
        pushSpan(a, b, QStringLiteral("encode"), why);
    }
    return out;
}

int Exporter::smartEncode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const Preset &preset,
                          const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                          const RenderOptions &options, QString *renderer, const Settings &settings)
{
    // The frames to export: In to Out, or the whole sequence.
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return -1;
    const Settings &s = settings;
    // Only a plain export: nothing done to the whole picture or sound that
    // a copied frame would miss.
    const bool plain = (s.width <= 0 || s.width == state->width) && (s.height <= 0 || s.height == state->height)
                       && (s.fpsNum <= 0 || qint64(s.fpsNum) * state->fpsDen == qint64(state->fpsNum) * s.fpsDen)
                       && (s.pixelAspect <= 0 || std::abs(s.pixelAspect - state->settings.pixelAspect) < 1e-6)
                       && s.colorSpace == "rec709" && hdr::workingTransfer(state->settings.workingColorSpace) == 0
                       && !s.alpha && !s.alphaOnly && !s.vr && s.fieldOrder == "progressive"
                       && s.cropLeft == 0 && s.cropTop == 0 && s.cropRight == 0 && s.cropBottom == 0 && s.tuneSeconds <= 0
                       && s.channels <= 2 && (s.muxer.isEmpty() || s.muxer == preset.extension) && s.startTimecode.isEmpty()
                       && s.captions != "burn" && !(s.captions == "keep" && state->showCaptions && !state->captions.isEmpty())
                       && (!s.markers || state->markers.isEmpty())
                       && (!s.effects || (s.lut.isEmpty() && s.imageOverlay.isEmpty() && s.nameOverlay.isEmpty() && !s.timecodeOverlay
                                          && !s.videoLimiter && s.toneMapping.isEmpty() && !s.sdrConform && !s.loudness))
                       // An audio description stream is mixed by the full encode.
                       && !(s.audioDescription && std::any_of(state->tracks.cbegin(), state->tracks.cend(),
                                                              [](const Track &t) { return !t.video && t.description; }));
    if (!plain)
        return -1;
    const QString wantProfile = probedProfile(preset, s), wantFormat = pixelFormat(preset, s, false);
    const QString wantCodec = isProres(preset.id) ? "prores" : isAvcIntra(preset.id) ? "h264" : "dnxhd";
    if (wantProfile.isEmpty())
        return -1;
    // Every place the picture can change: clip edges and transition ends.
    QVector<qint64> cuts{from, to};
    for (const Clip &clip : state->clips) {
        if (clip.track < 0 || clip.track >= state->tracks.size() || !state->tracks[clip.track].video)
            continue;
        for (const qint64 f : {clip.start, clip.end(), clip.start + clip.transIn, clip.end() - clip.transOut})
            if (f > from && f < to)
                cuts.append(f);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    struct Run {
        qint64 from, to;
        QString source; // empty: encoded
        double start = 0;
    };
    QVector<Run> runs;
    QHash<QString, bool> matches;
    const double fps = double(state->fpsNum) / state->fpsDen;
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const qint64 a = cuts[i], b = cuts[i + 1];
        double start = 0;
        QString source = rewrapSource(scene, a, b, &start);
        // Use Previews: a render preview of this stretch in the same codec
        // is copied as well, instead of rendering its effects again.
        if (source.isEmpty() && s.usePreviews)
            PreviewCache::instance()->previewFor(scene, a, b, &source, &start);
        if (!source.isEmpty()) {
            if (!matches.contains(source)) {
                const QStringList stream = videoStreamOf(source);
                // An HDR source is converted for the Rec. 709 file, never
                // copied into it.
                matches.insert(source, stream.size() == 3 && stream[0] == wantCodec && stream[1] == wantProfile && stream[2] == wantFormat
                                           && MediaInfo::probe(source).hdr.isEmpty());
            }
            if (!matches.value(source))
                source.clear();
        }
        // Joined to the run before when it carries straight on.
        if (!runs.isEmpty() && runs.last().source == source
            && (source.isEmpty() || std::abs(runs.last().start + double(runs.last().to - runs.last().from) / fps - start) < 0.5 / fps)) {
            runs.last().to = b;
            continue;
        }
        runs.append({a, b, source, start});
    }
    if (std::none_of(runs.begin(), runs.end(), [](const Run &r) { return !r.source.isEmpty(); }))
        return -1;
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return 0;
    };
    QTemporaryDir work(QFileInfo(path).absolutePath() + "/.a1edit-smart-XXXXXX");
    if (!work.isValid())
        return -1;
    const qint64 total = to - from;
    qint64 done = 0;
    QStringList list;
    Settings segmentSettings = s;
    segmentSettings.smartRender = false;
    segmentSettings.markers = false;
    segmentSettings.metadata = "none";
    segmentSettings.importIntoProject = false;
    segmentSettings.ftp = false;
    int copied = 0;
    for (int i = 0; i < runs.size(); ++i) {
        const Run &run = runs[i];
        const QString segment = work.filePath(QStringLiteral("%1.%2").arg(i, 4, 10, QChar('0')).arg(preset.extension));
        const qint64 frames = run.to - run.from;
        auto partProgress = [&](double f) { return !progress || progress(0.9 * (double(done) + f * double(frames)) / double(total)); };
        if (!run.source.isEmpty()) {
            // The source's frames as they are (every frame of these codecs
            // is a key frame, so the cut is exact).
            // A coarse seek to a second before, then packets dropped up to
            // the exact frame (a copy seeked straight to it keeps the frame
            // before under an edit list, which joining then loses).
            const double coarse = std::max(0.0, run.start - 1.0);
            if (!runFfmpeg({"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(coarse, 'f', 6), "-i", run.source,
                            "-ss", QString::number(std::max(0.0, run.start - coarse - 0.25 / fps), 'f', 6), "-map", "0:v:0",
                            "-frames:v", QString::number(frames), "-c:v", "copy", "-an", "-avoid_negative_ts", "make_zero", segment},
                           [&] { return partProgress(0.5); }))
                return progress && !progress(0) ? fail(tr("Export canceled.")) : -1;
            ++copied;
        } else {
            QString segmentError;
            if (!encode(scene, run.from, run.to, segment, preset.id, partProgress, &segmentError, preferGpu, options, nullptr, segmentSettings))
                return fail(segmentError);
        }
        list << QStringLiteral("file '%1'").arg(QString(segment).replace('\'', "'\\''"));
        done += frames;
    }
    // The sound for the whole range, then everything into the file.
    QTemporaryFile audio(work.filePath("audio-XXXXXX.raw"));
    if (!audio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    {
        RenderOptions mixOptions = options;
        mixOptions.useProxies = s.useProxies;
        Compositor compositor(mixOptions);
        const qint64 first = state->framesToSamples(from), last = state->framesToSamples(to);
        constexpr int kChunk = 8192;
        std::vector<float> mix(size_t(kChunk) * 2);
        std::vector<qint16> pcm(size_t(kChunk) * 2);
        for (qint64 at = first; at < last; at += kChunk) {
            const int count = int(qMin<qint64>(kChunk, last - at));
            compositor.mixAudio(scene, at, count, mix.data(), nullptr, 2);
            for (int i = 0; i < count * 2; ++i)
                pcm[size_t(i)] = qint16(std::lround(std::clamp(mix[size_t(i)], -1.0f, 1.0f) * 32767));
            // A short write (a full temp disk) is a failed export, not one
            // whose sound ends early; and Cancel works during the mixdown.
            if (audio.write(reinterpret_cast<const char *>(pcm.data()), qint64(count) * 4) != qint64(count) * 4)
                return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
            if (progress && !progress(0.9))
                return fail(tr("Export canceled."));
        }
        if (!audio.flush())
            return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    }
    const QString listPath = work.filePath("list.txt");
    {
        QFile file(listPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
            return fail(tr("Can't write the segment list."));
        file.write((list.join('\n') + '\n').toUtf8());
    }
    const QString audioCodec = audioCodecOf(preset, s);
    QStringList mux{"-hide_banner", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", listPath,
                    "-f", "s16le", "-ar", QString::number(state->sampleRate()), "-ac", "2", "-i", audio.fileName(),
                    "-map", "0:v", "-map", "1:a", "-c:v", "copy"};
    // The export's own audio settings (rate, bitrate, channels), as a full
    // render would use; the mixdown is stereo, so no more than two channels.
    if (audioCodec.isEmpty()) {
        mux += {"-c:a", "pcm_s16le"};
        if (s.channels == 1)
            mux += {"-ac", "1"};
    } else {
        Settings audioSettings = s;
        audioSettings.channels = qBound(1, s.channels, 2);
        mux += audioArguments(preset, audioSettings);
    }
    if (preset.extension == "mov")
        mux += {"-movflags", "+faststart"};
    if (!s.title.isEmpty() && s.metadata != "none")
        mux += {"-metadata", "title=" + s.title};
    const QString partial = QFileInfo(path).dir().filePath("." + QFileInfo(path).fileName() + ".partial." + preset.extension);
    QString log;
    if (!runFfmpeg(mux + QStringList{partial}, [&] { return !progress || progress(0.95); }, &log)) {
        QFile::remove(partial);
        return fail(tr("Couldn't join the smart-rendered parts: %1").arg(log.trimmed()));
    }
    if (!replaceWith(partial, path)) {
        QFile::remove(partial); // the previous file at `path` is back as it was
        return fail(tr("Couldn't write %1.").arg(path));
    }
    if (progress)
        progress(1);
    if (renderer)
        *renderer = tr("smart render: %1 of %2 stretches copied").arg(copied).arg(runs.size());
    return 1;
}

bool Exporter::encode(const SequenceSet &inputScene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                      const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                      const RenderOptions &options, QString *rendererName, const Settings &input)
{
    const TimelineState *root = inputScene.find(inputScene.root);
    if (!root)
        return false;
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (presetId == "mxf_rewrap") {
        // Match Source (Rewrap): the source's frames copied as they are.
        double start = 0;
        QString source = rewrapSource(inputScene, from, to, &start);
        if (input.captions == "sidecar" || input.metadata == "sidecar" || input.metadata == "both")
            source.clear();
        // A stream copy can only start on a keyframe: a long-GOP source cut
        // mid-GOP would start at the previous I-frame (early, and longer),
        // so only from the file's start; otherwise it's encoded.
        const double frameSeconds = double(root->fpsDen) / root->fpsNum;
        if (!source.isEmpty() && start > frameSeconds / 2) {
            static const QStringList longGop{"h264", "hevc", "mpeg2video"};
            if (longGop.contains(MediaInfo::probe(source).videoCodec))
                source.clear();
        }
        // The timeline's own sound: the source's audio is copied only when
        // what's heard is that file's audio, in sync, untouched; no audio
        // clips at all is a silent export. Anything else is encoded.
        bool withAudio = false;
        if (!source.isEmpty()) {
            const Clip *picture = nullptr;
            for (const Clip &clip : root->clips)
                if (root->tracks[clip.track].video && !root->tracks[clip.track].hidden && clip.enabled && clip.end() > from && clip.start < to)
                    picture = &clip;
            bool anySolo = false;
            for (const Track &track : root->tracks)
                anySolo |= !track.video && track.solo;
            auto untouched = [](const QVector<Effect> &list) {
                for (const Effect &effect : list) {
                    if (!effect.enabled)
                        continue;
                    const EffectDef *def = effects::find(effect.type);
                    if (!def || !def->intrinsic)
                        return false;
                    const Effect fresh = effects::make(effect.type);
                    for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
                        if (it->animated() || std::abs(it->value - fresh.params.value(it.key()).value) > 1e-9)
                            return false;
                }
                return true;
            };
            for (const Clip &clip : root->clips) {
                const Track &track = root->tracks[clip.track];
                if (track.video || track.muted || track.description || (anySolo && !track.solo) || !clip.enabled || clip.end() <= from
                    || clip.start >= to)
                    continue;
                const bool same = picture && clip.kind == "media" && clip.path == source && clip.start - clip.in == picture->start - picture->in
                                  && clip.start <= from && clip.end() >= to && std::abs(clip.speed - 1) < 1e-9 && !clip.reverse
                                  && clip.channels == 0 && untouched(clip.effects) && untouched(track.effects) && std::abs(track.volume) < 1e-9
                                  && std::abs(track.pan) < 1e-9 && !track.volumeAuto.animated();
                if (!same) {
                    source.clear();
                    break;
                }
                withAudio = true;
            }
        }
        if (!source.isEmpty()) {
            const double seconds = double(to - from) * root->fpsDen / root->fpsNum;
            QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-ss", QString::number(start, 'f', 6), "-i", source,
                             "-t", QString::number(seconds, 'f', 6), "-map", "0:v:0", "-c:v", "copy"};
            if (withAudio)
                args += {"-map", "0:a?", "-c:a", "pcm_s24le", "-ar", "48000"};
            else
                args += "-an";
            args += {"-f", "mxf", path};
            QProcess ffmpeg;
            ffmpeg.start("ffmpeg", args);
            if (!ffmpeg.waitForStarted(10000))
                return fail(tr("ffmpeg couldn't be started."));
            while (!ffmpeg.waitForFinished(200)) {
                if (ffmpeg.state() == QProcess::NotRunning)
                    break;
                if (progress && !progress(0.5)) {
                    ffmpeg.kill();
                    ffmpeg.waitForFinished();
                    QFile::remove(path);
                    return fail(tr("Export canceled."));
                }
            }
            if (ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0) {
                if (progress)
                    progress(1);
                if (rendererName)
                    *rendererName = tr("rewrap");
                return true;
            }
        }
        // Not one untouched clip (or the copy failed): encode in the
        // source's own codec instead.
        QString codec;
        for (const Clip &clip : root->clips)
            if (clip.kind == "media" && clip.start < to && clip.end() > from && root->tracks[clip.track].video) {
                codec = MediaInfo::probe(clip.path).videoCodec;
                break;
            }
        const QString fallback = codec == "mpeg2video" ? "mxf_xdcam" : codec == "prores" ? "mxf_prores" : codec == "jpeg2000" ? "mxf_jpeg2000"
                               : "mxf_dnxhr";
        return encode(inputScene, from, to, path, fallback, progress, error, preferGpu, options, rendererName, input);
    }
    if (to <= from)
        return fail(tr("The sequence is empty."));
    // Looked up on the PATH once (each export scanned it again).
    static const bool hasFfmpeg = !QStandardPaths::findExecutable("ffmpeg").isEmpty();
    if (!hasFfmpeg && QStandardPaths::findExecutable("ffmpeg").isEmpty())
        return fail(tr("ffmpeg isn't installed; install it to export."));
    const QList<Preset> presets = availablePresets();
    const auto preset = std::find_if(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == presetId; });
    if (preset == presets.end())
        return fail(tr("This ffmpeg can't encode %1.").arg(presetId));
    Settings settings = input;
    conform(*preset, *root, settings);
    // An HDR sequence exported to HDR: the renderer hands over its own
    // signal (no trip through SDR), in 16 bits a channel.
    settings.hdrFrames = hdr::workingTransfer(root->settings.workingColorSpace) > 0 && hdrSpace(settings)
                         && takesHdr(preset->id) && preset->kind == "video";

    // Captions burn in only when asked; "keep" leaves the sequence's switch.
    SequenceSet scene = inputScene;
    if (settings.captions != "keep")
        scene.sequences[scene.root].showCaptions = settings.captions == "burn";
    const TimelineState &state = *scene.find(scene.root);

    const QFileInfo target(path);
    if (!target.dir().exists())
        return fail(tr("The folder %1 doesn't exist.").arg(target.absolutePath()));
    const QString partial = target.dir().filePath("." + target.fileName() + ".partial");

    if (settings.smartRender && settings.captions != "sidecar" && settings.metadata != "sidecar" && settings.metadata != "both"
        && (isProres(presetId) || isDnx(presetId) || presetId == "mxf_avcintra")) {
        const int smart = smartEncode(scene, from, to, path, *preset, progress, error, preferGpu, options, rendererName, settings);
        if (smart >= 0)
            return smart == 1;
    }

    // Warp Stabilizer, Pixel Motion Blur and Optical Flow renders the range
    // needs are made first, so the export never carries a half-done clip.
    // Each reads the one before it (stabilized, then blurred, then
    // retimed), so a later round finds what the earlier one made possible.
    if (preset->kind != "audio") {
        for (int round = 0; round < 3; ++round)
            for (const MediaJob &job : Compositor::missingJobs(scene, from, to)) {
                QString jobError;
                if (!MediaJobs::runNow(job, [&](double) { return progress(0); }, &jobError)) {
                    if (!progress(0))
                        return fail(tr("Export canceled."));
                    qWarning("%s failed, exporting without it: %s", qPrintable(job.label()), qPrintable(jobError));
                }
            }
    }

    const QString ext = preset->extension;
    QString muxer = ext == "mov" ? "mov" : ext == "webm" ? "webm" : ext == "gif" ? "gif" : ext == "wav" ? "wav"
                  : ext == "mp3" ? "mp3" : ext == "m4a" ? "ipod" : ext == "mxf" ? "mxf" : ext == "m2ts" ? "mpegts"
                  : ext == "wmv" ? "asf" : ext == "aif" ? "aiff" : presetId == "mpeg2_dvd" ? "dvd"
                  : ext == "mpg" ? "mpeg" : preset->kind == "image" ? "image2" : "mp4";
    const QStringList muxers = Exporter::capabilitiesOf(presetId).value("muxers").toStringList();
    if (muxers.contains(settings.muxer) && settings.muxer != "none")
        muxer = settings.muxer == "ts" ? "mpegts" : settings.muxer;
    if (muxer == "mp4" && settings.compatibility == "3gpp")
        muxer = "3gp";
    const bool separate = settings.muxer == "none" && muxers.contains("none");
    const bool card = presetId == "p2";

    // Audio description: tracks flagged as such leave the main mix and the
    // full mix goes out as a second stream, in containers that carry one.
    const bool describe = settings.audioDescription && preset->kind != "audio" && preset->kind != "image" && presetId != "gif"
                          && !separate && !card && QStringList{"mp4", "mov", "matroska", "mpegts", "mxf", "webm"}.contains(muxer)
                          && std::any_of(state.tracks.cbegin(), state.tracks.cend(), [](const Track &t) { return !t.video && t.description; });
    SequenceSet mainScene = scene;
    if (describe)
        for (Track &t : mainScene.sequences[mainScene.root].tracks)
            if (!t.video && t.description)
                t.muted = true;
    QTemporaryFile describedAudio(QDir::tempPath() + "/a1edit-described-XXXXXX.raw");
    if (describe && !describedAudio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(describedAudio.errorString()));

    const bool audioOnly = preset->kind == "audio";
    const bool imageSequence = preset->kind == "image";
    const bool hasAudio = !imageSequence && presetId != "gif";
    std::optional<dsp::LoudnessMeter> mixMeter;
    // Audio first, mixed to a temporary file the encoder reads alongside the
    // piped video.
    QTemporaryFile audio(QDir::tempPath() + "/a1edit-audio-XXXXXX.raw");
    if (!audio.open())
        return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
    {
        RenderOptions mixOptions = options;
        mixOptions.useProxies = settings.useProxies;
        Compositor compositor(mixOptions);
        const qint64 first = state.framesToSamples(from), last = state.framesToSamples(to);
        constexpr int kChunk = 8192;
        // 5.1 and Multichannel exports carry the sequence's channels (a
        // stereo sequence on the first pair); everything else the stereo mix.
        const int rawChannels = settings.channels > 2 ? settings.channels : 2;
        std::vector<float> mix(size_t(kChunk) * rawChannels);
        std::vector<qint16> pcm(size_t(kChunk) * rawChannels);
        // Loudness normalisation measures the program mix as it's made
        // (BS.1770, as loudnorm's first pass does), rather than a second
        // full ffmpeg pass over the temp file. The meter knows up to 5.1.
        const bool normalise = !imageSequence && presetId != "gif" && settings.effects && settings.loudness;
        if (normalise && rawChannels <= 6)
            mixMeter.emplace().setup(state.sampleRate());
        for (qint64 at = first; at < last; at += kChunk) {
            const int count = int(qMin<qint64>(kChunk, last - at));
            const qint64 bytes = qint64(count) * rawChannels * 2;
            if (describe) {
                // The described mix: every track, the narration included.
                compositor.mixAudio(scene, at, count, mix.data(), nullptr, rawChannels);
                for (int i = 0; i < count * rawChannels; ++i)
                    pcm[i] = qint16(std::lround(std::clamp(mix[i], -1.0f, 1.0f) * 32767));
                if (describedAudio.write(reinterpret_cast<const char *>(pcm.data()), bytes) != bytes)
                    return fail(tr("Can't write the temporary audio file: %1").arg(describedAudio.errorString()));
            }
            compositor.mixAudio(describe ? mainScene : scene, at, count, mix.data(), nullptr, rawChannels);
            if (mixMeter)
                mixMeter->run(mix.data(), count, rawChannels);
            for (int i = 0; i < count * rawChannels; ++i)
                pcm[i] = qint16(std::lround(std::clamp(mix[i], -1.0f, 1.0f) * 32767));
            if (audio.write(reinterpret_cast<const char *>(pcm.data()), bytes) != bytes)
                return fail(tr("Can't write the temporary audio file: %1").arg(audio.errorString()));
            if (!progress(0.1 * double(at - first) / qMax<qint64>(1, last - first)))
                return fail(tr("Export canceled."));
        }
        audio.flush();
        if (describe)
            describedAudio.flush();
    }
    QString loudness;
    if (hasAudio && settings.effects && settings.loudness && mixMeter)
        loudness = loudnormFilter(settings, mixMeter->integrated(), mixMeter->truePeakDb(), mixMeter->range());
    else if (hasAudio && settings.effects && settings.loudness)
        loudness = loudnessFilter(audio.fileName(), settings, nullptr, state.sampleRate(), [&] { return progress(0.1); });
    if (!progress(0.1))
        return fail(tr("Export canceled."));

    // Output size and rate: the sequence's unless Export Settings say
    // otherwise. A different shape letterboxes, crops or stretches.
    const int width = settings.width > 0 ? settings.width : state.width / 2 * 2;
    const int height = settings.height > 0 ? settings.height : state.height / 2 * 2;
    // A GPU encoder that can't make this file (10-bit on a card that
    // encodes 8, 8K H.264, a frame under NVENC's minimum) is not started:
    // the software encoder of the same codec, said in the renderer's name.
    if (isGpuEncoder(presetId)) {
        const bool tenBit = pixelFormat(*preset, settings).startsWith("p010");
        const QString software = gpuCodec(presetId);
        const bool softwareThere = std::any_of(presets.begin(), presets.end(), [&](const Preset &p) { return p.id == software; });
        QString why;
        if (tenBit && !gpuTenBit(presetId))
            why = tr("this GPU's encoder has no 10-bit");
        else if (!gpuEncoderTakes(preset->encoder, QSize(width, height), tenBit))
            why = tr("this GPU's encoder doesn't take %1x%2").arg(width).arg(height);
        if (!why.isEmpty() && softwareThere) {
            qInfo().noquote() << "Export:" << presetId << "->" << software << "(" + why + ")";
            if (!encode(inputScene, from, to, path, software, progress, error, preferGpu, options, rendererName, input))
                return false;
            if (rendererName)
                *rendererName = tr("%1; encoded on the CPU, %2").arg(*rendererName, why);
            return true;
        }
    }
    const int fpsNum = settings.fpsNum > 0 ? settings.fpsNum : state.fpsNum;
    const int fpsDen = settings.fpsNum > 0 ? settings.fpsDen : state.fpsDen;
    const double sequencePar = state.settings.pixelAspect > 0 ? state.settings.pixelAspect : 1;
    const double outputPar = settings.pixelAspect > 0 ? settings.pixelAspect : sequencePar;
    const int cropL = qMin(settings.cropLeft, state.width - 16), cropT = qMin(settings.cropTop, state.height - 16);
    const int sourceW = qMax(16, state.width - cropL - qMin(settings.cropRight, state.width - 16 - cropL));
    const int sourceH = qMax(16, state.height - cropT - qMin(settings.cropBottom, state.height - 16 - cropT));
    double sx, sy; // output pixels per sequence pixel
    {
        const double kx = width * outputPar / (sourceW * sequencePar), ky = double(height) / sourceH;
        if (settings.scaling == "stretch") {
            sx = kx * sequencePar / outputPar;
            sy = ky;
        } else {
            const double k = settings.scaling == "fill" ? std::max(kx, ky) : std::min(kx, ky);
            sx = k * sequencePar / outputPar;
            sy = k;
        }
    }
    // Maximum Render Quality renders at least at the source's size and lets
    // Lanczos bring it down.
    const double supersample = settings.maxQuality ? std::clamp(1.0 / std::min(sx, sy), 1.0, 4.0) : 1.0;
    const QSize rendered(int(std::lround(width * supersample / 2)) * 2, int(std::lround(height * supersample / 2)) * 2);
    const double rx = sx * rendered.width() / width, ry = sy * rendered.height() / height;
    const QRectF visible((rendered.width() - sourceW * rx) / 2, (rendered.height() - sourceH * ry) / 2, sourceW * rx, sourceH * ry);
    const QRectF viewport(visible.x() - cropL * rx, visible.y() - cropT * ry, state.width * rx, state.height * ry);
    const bool masked = settings.cropLeft + settings.cropTop + settings.cropRight + settings.cropBottom > 0;

    const bool interlaced = settings.fieldOrder != "progressive";
    const double sequenceRate = double(state.fpsNum) / qMax(1, state.fpsDen);
    const double outputRate = double(fpsNum) / qMax(1, fpsDen);
    const double renderRate = outputRate * (interlaced ? 2 : 1); // a frame a field
    const double sourceSeconds = (to - from) / sequenceRate;
    // Time Tuner: at most 10% shorter or longer.
    const double outputSeconds = settings.effects && settings.tuneSeconds > 0
                                     ? std::clamp(settings.tuneSeconds, sourceSeconds * 0.9, sourceSeconds * 1.1)
                                     : sourceSeconds;
    // A short one-pass SVT-AV1 export can end before the default two-second
    // GOP gives rate control a chance to correct its initial overshoot.
    if (presetId == "av1" && modeOf(settings) == "vbr1" && settings.keyframeDistance <= 0 && outputSeconds <= 2.0)
        settings.keyframeDistance = qMax(1, qRound(outputRate));
    const double tempo = sourceSeconds / outputSeconds;
    const qint64 renderFrames = qMax<qint64>(interlaced ? 2 : 1, std::llround(outputSeconds * renderRate) / (interlaced ? 2 : 1) * (interlaced ? 2 : 1));
    const bool alpha = settings.alpha || settings.alphaOnly;
    const bool deep = settings.maxDepth || settings.hdrFrames;
    // An HDR sequence renders to the export's transfer when it's HDR, and
    // tone-mapped SDR otherwise.
    const int outputTransfer = settings.hdrFrames ? hdr::workingTransfer(settings.colorSpace) : 0;

    // Numbered frames go into a folder named after the output, built under a
    // hidden name and renamed into place when done, like single files.
    const QString folder = target.dir().filePath(target.completeBaseName());
    const QString partialFolder = target.dir().filePath("." + target.completeBaseName() + ".partial");
    if (imageSequence || presetId == "p2") {
        if (!QDir().mkpath(partialFolder) || (presetId == "p2" && !p2::makeFolders(partialFolder)))
            return fail(tr("Couldn't create %1.").arg(partialFolder));
    }
    const QString output = imageSequence ? QDir(partialFolder).filePath(QString(target.completeBaseName()).replace("%", "%%") + "_%05d." + preset->extension) /* image2 reads % as a format: a literal one is %% */ : partial;
    const QString clipName = p2::clipName(target.completeBaseName());
    const int cardChannels = qBound(1, settings.channels, 2);

    // Side inputs: chapters and metadata, then captions to embed.
    const double exportFps = outputRate;
    auto relative = [&](qint64 frame) { return (frame - from) / sequenceRate / tempo; };
    QVector<captionexport::Cue> cues;
    for (const Caption &c : state.captions) {
        if (c.end() <= from || c.start >= to)
            continue;
        // As styled: the caption style's look, upper case, keyword emoji
        // and emphasized words go into the formats that can carry them.
        const CaptionStyle &style = state.captionStyleFor(c);
        captionexport::Cue cue{relative(std::max(c.start, from)), relative(std::min(c.end(), to)), c.text};
        cue.text = captionanim::styledText(c, style, &cue.emphasis);
        if (cue.text.trimmed().isEmpty())
            cue.text = c.text;
        cue.style = {style.id > 0 ? style.id : captionexport::kDefaultStyle, style.font, style.size, style.bold, style.italic, style.color,
                     style.background, style.backgroundOpacity, style.align, style.position == "Top",
                     cue.emphasis.isEmpty() ? QString() : style.emphasisColor};
        cues.append(cue);
    }
    QTemporaryDir side;
    QStringList sideInputs;
    QStringList sideMaps;
    const bool chapters = settings.markers && (muxer == "mp4" || muxer == "mov" || muxer == "ipod" || muxer == "webm" || muxer == "3gp");
    const bool embedMeta = settings.metadata == "embed" || settings.metadata == "both";
    const QString title = settings.title.isEmpty() ? target.completeBaseName() : settings.title;
    if (!imageSequence && settings.metadata != "none") {
        QString meta = ";FFMETADATA1\n";
        auto escape = [](QString v) {
            for (const QString &c : {QString("\\"), QString("="), QString(";"), QString("#"), QString("\n")})
                v.replace(c, "\\" + c);
            return v;
        };
        if (embedMeta) {
            meta += "title=" + escape(title) + "\n";
            if (!settings.author.isEmpty())
                meta += "artist=" + escape(settings.author) + "\nauthor=" + escape(settings.author) + "\n";
            if (!settings.copyright.isEmpty())
                meta += "copyright=" + escape(settings.copyright) + "\n";
            if (!settings.description.isEmpty())
                meta += "comment=" + escape(settings.description) + "\ndescription=" + escape(settings.description) + "\n";
        }
        if (chapters && settings.metadata != "minimal") {
            QVector<Marker> markers;
            for (const Marker &m : state.markers)
                if (m.frame >= from && m.frame < to)
                    markers.append(m);
            std::sort(markers.begin(), markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
            // Chapters cover the whole file, so one opens it when no marker does.
            if (!markers.isEmpty() && markers.first().frame > from)
                meta += QString("[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=%1\ntitle=%2\n")
                            .arg(qMax<qint64>(1, std::llround(relative(markers.first().frame) * 1000))).arg(escape(title));
            for (int i = 0; i < markers.size(); ++i) {
                const qint64 start = std::llround(relative(markers[i].frame) * 1000);
                const qint64 end = i + 1 < markers.size() ? std::llround(relative(markers[i + 1].frame) * 1000)
                                                         : std::llround(outputSeconds * 1000);
                meta += QString("[CHAPTER]\nTIMEBASE=1/1000\nSTART=%1\nEND=%2\ntitle=%3\n")
                            .arg(start).arg(qMax(start + 1, end))
                            .arg(escape(markers[i].name.isEmpty() ? tr("Marker %1").arg(i + 1) : markers[i].name));
            }
        }
        QFile file(side.filePath("metadata.txt"));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(meta.toUtf8());
            file.close();
            sideInputs << "-f" << "ffmetadata" << "-i" << file.fileName();
            sideMaps << "metadata";
        }
    }
    QString subtitleCodec;
    if (settings.captions == "embed" && !cues.isEmpty() && !separate) {
        // QuickTime gets real CEA-608 from an SCC; MP4 timed text; WebM WebVTT.
        const QString format = muxer == "mov" ? "scc" : muxer == "webm" ? "vtt" : "srt";
        subtitleCodec = muxer == "mov" ? "copy" : muxer == "webm" ? "webvtt" : (muxer == "mp4" || muxer == "3gp") ? "mov_text" : QString();
        if (!subtitleCodec.isEmpty()) {
            QFile file(side.filePath("captions." + format));
            if (file.open(QIODevice::WriteOnly)) {
                file.write(captionexport::write(format, cues, 30000.0 / 1001, true, title));
                file.close();
                sideInputs << "-i" << file.fileName();
                sideMaps << "captions";
            }
        }
    }

    // Video goes in as input 0 (none for audio), the sound next, side inputs after.
    const int audioInput = audioOnly ? 0 : 1;
    // Asked while waiting on the GPU or on ffmpeg: false once the export is
    // canceled, so no wait outlasts a cancel by more than a moment.
    double reported = 0.1;
    const std::function<bool()> keepWaiting = [&] { return progress(reported); };
    std::unique_ptr<OffscreenGpu> gpu;
    if (preferGpu && !audioOnly) {
        QString gpuError;
        gpu = std::make_unique<OffscreenGpu>();
        if (!gpu->init(&gpuError, keepWaiting)) {
            qWarning("GPU export unavailable, rendering on the CPU: %s", qPrintable(gpuError));
            gpu.reset();
        }
    }
    // GPU encoders get NV12 made on the GPU when nothing needs the RGBA
    // frame on the way (#77); the CPU converts any frame the GPU can't draw.
    const bool nv12 = gpu && gpu->supportsNv12() && nv12Fits(*preset, settings, QSize(width, height), rendered);
    if (nv12)
        qInfo("Export frames go to ffmpeg as NV12 made on the GPU");
    const bool hdrYuv = !audioOnly && deep && hdrYuvFits(*preset, settings, QSize(width, height), rendered);
    const QString chain = audioOnly ? QString() : videoFilters(*preset, settings, QSize(width, height), rendered, nv12 || hdrYuv);
    QStringList audioFilters;
    if (std::abs(tempo - 1) > 1e-6)
        audioFilters << QString("atempo=%1").arg(tempo, 0, 'f', 6);
    if (!loudness.isEmpty())
        audioFilters << loudness << "aresample=" + QString::number(state.sampleRate());

    auto inputs = [&](bool withSides) {
        QStringList a{"-hide_banner", "-loglevel", "error", "-y"};
        if (!audioOnly && isVaapi(presetId))
            a += {"-vaapi_device", QString::fromLatin1(ff::vaapiDevice())};
        if (!audioOnly)
            a += {"-f", "rawvideo", "-pix_fmt", nv12 ? "nv12" : hdrYuv ? "yuv420p10le" : deep ? "rgba64le" : "rgba", "-s", QString("%1x%2").arg(rendered.width()).arg(rendered.height()),
                  "-framerate", QString("%1/%2").arg(qint64(fpsNum) * (interlaced ? 2 : 1)).arg(fpsDen), "-i", "pipe:0"};
        a += {"-f", "s16le", "-ar", QString::number(state.sampleRate()), "-ac", QString::number(settings.channels > 2 ? settings.channels : 2), "-i", audio.fileName()};
        if (withSides)
            a += sideInputs;
        // Last, so the side inputs keep their numbers.
        if (withSides && describe)
            a += {"-f", "s16le", "-ar", QString::number(state.sampleRate()), "-ac", QString::number(settings.channels > 2 ? settings.channels : 2),
                  "-i", describedAudio.fileName()};
        return a;
    };
    auto videoMap = [&](QStringList &a) {
        if (chain.isEmpty()) {
            a += {"-map", "0:v"};
        } else {
            a += {"-filter_complex", "[0:v]" + chain + "[v]", "-map", "[v]"};
        }
    };

    QTemporaryDir passDir;
    const QString passLog = passDir.filePath("pass");
    const bool twoPass = !audioOnly && modeOf(settings) == "vbr2" && !isGpuEncoder(presetId)
                         && Exporter::capabilitiesOf(presetId).value("bitrateModes").toStringList().contains("vbr2")
                         && presetId != "av1";
    QList<QStringList> passes;
    const QString videoPart = separate ? QFileInfo(partial).path() + "/." + target.completeBaseName() + ".video.partial" : QString();
    const QString audioPart = separate ? QFileInfo(partial).path() + "/." + target.completeBaseName() + ".audio.partial" : QString();
    const QString codecForAudio = audioCodecOf(*preset, settings);
    const QString videoExt = presetId.startsWith("h264") ? "264" : presetId.startsWith("hevc") ? "265"
                           : presetId == "mpeg2" ? "m2v" : presetId == "mpeg4" ? "m4v" : "ivf";
    const QString audioExt = codecForAudio == "aac" ? "aac" : codecForAudio == "ac3" ? "ac3" : codecForAudio == "libmp3lame" ? "mp3"
                           : codecForAudio == "mp2" ? "mp2" : "wav";
    const QString videoFile = target.dir().filePath(target.completeBaseName() + "." + videoExt);
    const QString audioFile = target.dir().filePath(target.completeBaseName() + "." + audioExt);
    if (twoPass) {
        QStringList first = inputs(false);
        videoMap(first);
        first += encodeArguments(*preset, settings, 1, passLog);
        first += {"-f", "null", "-"};
        passes.append(first);
    }
    {
        QStringList a = inputs(true);
        if (card) {
            videoMap(a);
            a += videoArguments(*preset, settings, 0, passLog);
            if (!settings.startTimecode.isEmpty())
                a += {"-timecode", formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate, isDropTimecode(settings.startTimecode, outputRate))};
            a += {"-f", "mxf_opatom", p2::videoPath(partialFolder, clipName)};
            const QString codec = audioCodecOf(*preset, settings);
            for (int c = 0; c < cardChannels; ++c) {
                QStringList filters = audioFilters;
                filters << (cardChannels == 1 ? QString("pan=mono|c0=0.5*c0+0.5*c1") : QString("pan=mono|c0=c%1").arg(c));
                a += {"-map", QString("%1:a").arg(audioInput), "-af", filters.join(','), "-c:a", codec, "-ar", "48000", "-ac", "1",
                      "-mxf_audio_edit_rate", QString("%1/%2").arg(fpsNum).arg(fpsDen), "-f", "mxf_opatom",
                      p2::audioPath(partialFolder, clipName, c)};
            }
        } else if (separate) {
            videoMap(a);
            a += videoArguments(*preset, settings, twoPass ? 2 : 0, passLog);
            a += {"-f", videoExt == "264" ? "h264" : videoExt == "265" ? "hevc" : videoExt == "m2v" ? "mpeg2video" : videoExt == "m4v" ? "m4v" : "ivf", videoPart};
            a += {"-map", QString("%1:a").arg(audioInput)};
            if (!audioFilters.isEmpty())
                a += {"-af", audioFilters.join(',')};
            a += audioArguments(*preset, settings);
            a += {"-f", audioExt == "aac" ? "adts" : audioExt, audioPart};
        } else {
            if (audioOnly) {
                a += {"-map", "0:a"};
            } else {
                videoMap(a);
                if (hasAudio)
                    a += {"-map", QString("%1:a").arg(audioInput)};
            }
            if (hasAudio && !audioFilters.isEmpty())
                a += {"-af", audioFilters.join(',')};
            int next = audioInput + 1;
            for (const QString &kind : sideMaps) {
                if (kind == "metadata") {
                    a += {"-map_metadata", QString::number(next)};
                    if (chapters)
                        a += {"-map_chapters", QString::number(next)};
                } else if (kind == "captions") {
                    a += {"-map", QString("%1:s").arg(next), "-c:s", subtitleCodec, "-metadata:s:s:0", "language=eng"};
                }
                ++next;
            }
            if (describe && hasAudio) {
                a += {"-map", QString("%1:a").arg(audioInput + 1 + sideMaps.size()), "-disposition:a:1", "descriptions+visual_impaired",
                      // The track's name: title in Matroska and TS, the handler
                      // name in MP4 and QuickTime.
                      "-metadata:s:a:1", "title=" + tr("Audio Description"), "-metadata:s:a:1", "handler_name=" + tr("Audio Description")};
            }
            if (settings.metadata == "none")
                a += {"-map_metadata", "-1", "-fflags", "+bitexact"};
            if (!settings.startTimecode.isEmpty() && (muxer == "mov" || muxer == "mp4" || muxer == "mxf"))
                a += {"-timecode", formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate, isDropTimecode(settings.startTimecode, outputRate))};
            if (!audioOnly && outputPar > 0 && std::abs(outputPar - 1) > 1e-3)
                a += {"-aspect", QString::number(width * outputPar / height, 'f', 6)};
            a += encodeArguments(*preset, settings, twoPass ? 2 : 0, passLog);
            if (muxer == "mxf")
                a += {"-strict", "unofficial"}; // rates outside the broadcast list
            if (muxer == "mpegts" && ext == "m2ts")
                a += {"-mpegts_m2ts_mode", "1"};
            a += {"-f", muxer, output};
        }
        passes.append(a);
    }

    auto cleanup = [&] {
        QFile::remove(partial);
        if (separate) {
            QFile::remove(videoPart);
            QFile::remove(audioPart);
        }
        if (imageSequence || card)
            QDir(partialFolder).removeRecursively();
    };

    // Each pass renders the frames again; the first pass only analyzes.
    RenderOptions renderOptions = options;
    renderOptions.useProxies = settings.useProxies;
    if (const auto map = exportToneMap(settings, root->settings))
        renderOptions.toneMap = map;
    // Use Previews: rendered previews stand in for their stretch, but only
    // at the sequence's own size and rate, where they match pixel for pixel.
    renderOptions.usePreviews = settings.usePreviews && settings.fpsNum <= 0
                                && (settings.width <= 0 || (settings.width == root->width && settings.height == root->height));
    const QImage overlayImage = settings.effects && !settings.imageOverlay.isEmpty() ? imageload::loadAny(settings.imageOverlay) : QImage();
    const qint64 startFrame = parseTimecode(settings.startTimecode, outputRate);
    const QString overlayName = settings.nameOverlay;
    const QString outputName = settings.outputNameHint.isEmpty() ? path : settings.outputNameHint;
    const bool wantsTopClip = (!overlayName.isEmpty() && settings.nameFormat.startsWith("source"))
                              || (settings.timecodeOverlay && settings.timecodeSource == "media");
    int topClip = -1;
    qint64 topFrom = 1, topTo = 0; // empty: found at the first frame
    QHash<QString, QPair<QString, double>> mediaStarts;
    if (rendererName)
        *rendererName = audioOnly ? tr("audio") : gpu ? QStringLiteral("GPU") : QStringLiteral("CPU");

    for (int pass = 0; pass < passes.size(); ++pass) {
        const double p0 = 0.1 + 0.9 * pass / passes.size(), p1 = 0.1 + 0.9 * (pass + 1) / passes.size();
        QProcess ffmpeg;
        // Nothing comes out on stdout (outputs are files), and a pipe nobody
        // reads blocks its writer once full, so it goes nowhere. Messages on
        // stderr are read as the export goes, keeping the last few.
        ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
        ffmpeg.setStandardOutputFile(QProcess::nullDevice());
        ffmpeg.setWorkingDirectory(passDir.path());
        ffmpeg.start("ffmpeg", passes[pass]);
        if (!ffmpeg.waitForStarted(10'000)) {
            cleanup();
            return fail(tr("Couldn't start ffmpeg: %1").arg(ffmpeg.errorString()));
        }
        QByteArray messages;
        auto readMessages = [&] {
            messages += ffmpeg.readAllStandardError();
            if (messages.size() > 64 * 1024)
                messages = messages.right(16 * 1024);
        };
        auto lastMessages = [&] {
            readMessages();
            return QString::fromUtf8(messages).trimmed().right(400);
        };
        auto abort = [&](const QString &message) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(5'000);
            cleanup();
            return fail(message);
        };
        // Lets ffmpeg take the queued frames down to `backlog` bytes. The
        // waits are short, so stderr keeps being read and a cancel is heard
        // within a moment however slowly the encoder goes; never a fixed
        // deadline, as a slow encoder (AV1 at 8K) can take minutes a frame.
        enum class Fed { Ok, Canceled, Stopped };
        auto feed = [&](qint64 backlog) {
            while (ffmpeg.bytesToWrite() > backlog) {
                if (ffmpeg.state() != QProcess::Running)
                    return Fed::Stopped;
                ffmpeg.waitForBytesWritten(100);
                readMessages();
                if (!keepWaiting())
                    return Fed::Canceled;
            }
            return ffmpeg.state() == QProcess::Running ? Fed::Ok : Fed::Stopped;
        };
        auto stopped = [&] {
            const QString log = lastMessages();
            return abort(tr("ffmpeg stopped: %1").arg(log.isEmpty() ? ffmpeg.errorString() : log));
        };
        if (!audioOnly) {
            Compositor compositor(renderOptions);
            QByteArray rgba, nv12Buf, hdrBuf;
            const int bytesPerPixel = deep ? 8 : 4;
            // The sequence frame on screen at an output frame's time.
            const auto frameAt = [&](qint64 index) {
                return qMin(to - 1, from + qint64(std::floor(index / renderRate * tempo * sequenceRate + 1e-6)));
            };
            const auto layersAt = [&](qint64 index) {
                FrameLayers made = compositor.layers(scene, frameAt(index), std::max(rx, ry));
                made.output = outputTransfer;
                if (alpha)
                    made.transparent = true;
                return made;
            };
            // One frame painted by the software renderer straight into the
            // buffer that goes to ffmpeg (tightly packed, so it can be an
            // image's memory). It touches nothing but its arguments: several
            // frames are painted at once below.
            const auto drawOnCpu = [&](const FrameLayers &layers, QByteArray *into) {
                into->resize(qsizetype(rendered.width()) * rendered.height() * bytesPerPixel);
                QImage canvas(reinterpret_cast<uchar *>(into->data()), rendered.width(), rendered.height(),
                              qsizetype(rendered.width()) * bytesPerPixel, deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
                // An HDR sequence composites in its working space in 16
                // bits (A1 147) and goes out in the export's transfer.
                const bool hdrComposite = layers.working > 0 && deep;
                const QSize pixels = viewport.size().toSize().expandedTo(QSize(1, 1));
                QImage picture = hdrComposite ? hdrsoft::toOutput(Compositor::flattenHdr(layers, pixels), layers.working, outputTransfer,
                                                                  layers.toneMap)
                                 : deep       ? Compositor::flattenHdr(layers, pixels)
                                              : Compositor::flatten(layers, pixels);
                if (!alpha && picture.size() == rendered && viewport == QRectF(QPointF(0, 0), QSizeF(rendered))) {
                    // The whole frame and opaque: copied, not painted.
                    if (deep && picture.format() == QImage::Format_RGBA64_Premultiplied)
                        picture.reinterpretAsFormat(QImage::Format_RGBA64);
                    const QImage from = std::move(picture).convertToFormat(canvas.format());
                    uchar *const to = canvas.bits();
                    const qsizetype stride = canvas.bytesPerLine();
                    parallelFor(from.height(), qint64(from.width()) * from.height(), [&](int first, int last) {
                        for (int y = first; y < last; ++y)
                            std::memcpy(to + y * stride, from.constScanLine(y), size_t(stride));
                    });
                } else {
                    canvas.fill(alpha ? QColor(Qt::transparent) : QColor(Qt::black));
                    QPainter painter(&canvas);
                    painter.drawImage(viewport, picture);
                }
                // An SDR sequence's frames are lifted into the HDR
                // signal the GPU's would be.
                if (outputTransfer && !hdrComposite)
                    hdr::sdrImageToHdr(reinterpret_cast<uchar *>(into->data()), qsizetype(rendered.width()) * rendered.height(),
                                       outputTransfer, std::clamp(colorpipe::options().hdrWhite.load(), 50.0f, 1000.0f));
            };
            const auto toHdrYuv = [&](const QByteArray &from, QByteArray *into) {
                if (!hdrYuv)
                    return;
                into->resize(qsizetype(rendered.width()) * rendered.height() * 3);
                hdrToYuv420p10(reinterpret_cast<const quint16 *>(from.constData()), rendered, reinterpret_cast<quint16 *>(into->data()));
            };
            // Without a GPU, frames are painted a few ahead, side by side:
            // the layers still come one at a time and in order (decoders,
            // plug-ins), and so do the frames written. One frame's painting
            // alone keeps a few cores busy at best. As many as there are
            // cores, within about 512 MB (a frame takes some four copies of
            // itself while it's painted), or four within 1 GB: fewer leave
            // cores idle, more take memory and save next to no time.
            // The pictures the layers read count apart (sourcePictures): 8K
            // media in a 1080p sequence is far more than what's painted.
            struct Painted {
                qint64 index = -1;
                QHash<const void *, qint64> sources;
                QByteArray picture, yuv;
                std::future<void> done;
            };
            const qint64 frameBytes = qint64(rendered.width()) * rendered.height() * bytesPerPixel;
            const qint64 paintBytes = std::max<qint64>(1, frameBytes * 4);
            const int paintAhead = int(std::clamp<qint64>(std::max((qint64(1) << 29) / paintBytes, std::min<qint64>(4, (qint64(1) << 30) / paintBytes)),
                                                          1, std::clamp(QThread::idealThreadCount(), 1, 8)));
            std::deque<std::unique_ptr<Painted>> painting; // before the pool: the pool's end waits for its jobs
            std::vector<std::unique_ptr<Painted>> spare; // their buffers, to paint into again
            QThreadPool painters;
            painters.setMaxThreadCount(paintAhead);
            // However the export ends, frames still being painted are given
            // up: the pool's end waited for up to eight whole frames.
            std::atomic<bool> stopPainting{false};
            const auto stopPainters = qScopeGuard([&] {
                stopPainting = true;
                painters.clear();
                painters.waitForDone();
            });
            // Whether a frame's sources fit beside those in use: within
            // 544 MB together (two 8K frames of 16-bit RGBA), a still on
            // every frame counted once, and `more` for a frame that isn't
            // decoded yet.
            const auto sourcesFit = [&](QHash<const void *, qint64> held, qint64 more) {
                for (const auto &job : painting)
                    if (job->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                        held.insert(job->sources);
                return painting.empty() || std::accumulate(held.cbegin(), held.cend(), more) <= qint64(544) << 20;
            };
            // What the last frame's sources took that the frame before it
            // didn't have already: about what the next one's will.
            QHash<const void *, qint64> lastSources;
            qint64 lastNew = 0;
            // How many are painted at once: more each time writing waits for
            // one, fewer while ffmpeg has plenty left to read. An encoder
            // slower than the painting (ProRes) gains nothing from more.
            // Small frames cost little to hold: always two of them.
            const int fewest = paintBytes > 48 << 20 ? 1 : std::min(2, paintAhead);
            int wanted = fewest, behind = 0;
            // What may wait for ffmpeg: four frames, within 24 to 64 MB.
            const qint64 writtenBytes = qint64(rendered.width()) * rendered.height() * (hdrYuv ? 3 : bytesPerPixel);
            const qint64 queueBytes = std::clamp<qint64>(writtenBytes * 4, 24 << 20, 64 << 20);
            // The next frame's layers, made while the GPU draws this one:
            // decoding and drawing overlap instead of taking turns (#107).
            // Still one frame at a time through the compositor, in order.
            std::optional<FrameLayers> ahead;
            // Higher output rates and slow motion can request one sequence
            // picture several times. Output timecode changes on each copy.
            const bool repeatable = !(settings.effects && settings.timecodeOverlay && settings.timecodeSource == "output");
            // The first output frame after `index` with another picture.
            const auto after = [&](qint64 index) {
                qint64 next = index + 1;
                if (repeatable)
                    while (next < renderFrames && next - index < 256 && frameAt(next) == frameAt(index))
                        ++next;
                return next;
            };
            for (qint64 index = 0; index < renderFrames; ++index) {
                reported = p0 + (p1 - p0) * double(index) / renderFrames;
                if (!progress(reported))
                    return abort(tr("Export canceled."));
                const qint64 frame = frameAt(index);
                const qint64 next = after(index);
                if (!gpu) {
                    for (qint64 at = painting.empty() ? index : after(painting.back()->index);
                         at < renderFrames && int(painting.size()) < wanted; at = after(at)) {
                        if (!ahead) {
                            if (!sourcesFit({}, lastNew))
                                break;
                            ahead = layersAt(at);
                        }
                        QHash<const void *, qint64> sources;
                        sourcePictures(*ahead, &sources);
                        if (!sourcesFit(sources, 0))
                            break; // its layers wait in `ahead`
                        lastNew = 0;
                        for (auto it = sources.cbegin(); it != sources.cend(); ++it)
                            if (!lastSources.contains(it.key()))
                                lastNew += it.value();
                        lastSources = sources;
                        std::unique_ptr<Painted> job;
                        if (spare.empty()) {
                            job = std::make_unique<Painted>();
                        } else {
                            job = std::move(spare.back());
                            spare.pop_back();
                        }
                        job->index = at;
                        auto layers = std::make_shared<FrameLayers>(std::move(*ahead));
                        ahead.reset();
                        job->sources = std::move(sources);
                        auto paint = std::make_shared<std::packaged_task<void()>>(
                            [&drawOnCpu, &toHdrYuv, &stopPainting, layers = std::move(layers), into = job.get()]() mutable {
                                paintStop() = &stopPainting;
                                const auto done = qScopeGuard([] { paintStop() = nullptr; });
                                drawOnCpu(*layers, &into->picture);
                                layers.reset(); // its sources go before the frame counts as done
                                if (!paintStopped())
                                    toHdrYuv(into->picture, &into->yuv);
                            });
                        job->done = paint->get_future();
                        painting.push_back(std::move(job));
                        painters.start([paint] { (*paint)(); });
                        // The first is what's written next: once it's there,
                        // writing it comes before starting more.
                        if (painting.front()->done.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                            break;
                    }
                    ffmpeg.waitForBytesWritten(0); // what it took since the last frame
                    if (ffmpeg.bytesToWrite() > std::max(queueBytes * 5 / 8, writtenBytes * 3)) {
                        if (++behind >= 4) {
                            wanted = std::max(wanted - 1, fewest);
                            behind = 0;
                        }
                    } else {
                        behind = 0;
                        if (painting.front()->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                            wanted = std::min(wanted + 1, paintAhead);
                    }
                    while (painting.front()->done.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready)
                        if (!keepWaiting())
                            return abort(tr("Export canceled."));
                    painting.front()->done.get();
                    rgba.swap(painting.front()->picture);
                    hdrBuf.swap(painting.front()->yuv);
                    spare.push_back(std::move(painting.front()));
                    painting.pop_front();
                    while (!spare.empty() && int(spare.size() + painting.size()) > wanted)
                        spare.pop_back();
                }
                FrameLayers layers;
                if (gpu) {
                    layers = ahead ? std::move(*ahead) : layersAt(index);
                    ahead.reset();
                }
                const QColor clear = alpha ? QColor(Qt::transparent) : QColor(Qt::black);
                const bool painted = !gpu;
                bool drawn = false;
                if (gpu && gpu->submit(layers, rendered, viewport, std::move(rgba), deep, clear, nv12)) {
                    if (next < renderFrames)
                        ahead = layersAt(next);
                    drawn = gpu->collect(&rgba, keepWaiting);
                }
                if (!drawn && !painted) {
                    if (!keepWaiting()) // the GPU wait ended in a cancel
                        return abort(tr("Export canceled."));
                    gpu.reset();
                    drawOnCpu(layers, &rgba);
                } else if (drawn && alpha) {
                    if (deep)
                        unpremultiply<quint16>(rgba, 65535);
                    else
                        unpremultiply<uchar>(rgba, 255);
                }
                // Crop masks, then the Effects section's overlays.
                const bool overlays = settings.effects && (!overlayImage.isNull() || !overlayName.isEmpty() || settings.timecodeOverlay);
                // The topmost clip at this frame, for the file name and media
                // timecode overlays; found again only when the frame leaves it.
                const Clip *top = nullptr;
                if (overlays && wantsTopClip) {
                    if (frame < topFrom || frame >= topTo)
                        topClip = topClipAt(state, frame, &topFrom, &topTo);
                    if (topClip >= 0)
                        top = &state.clips[topClip];
                }
                if (masked || overlays) {
                    QImage view(reinterpret_cast<uchar *>(rgba.data()), rendered.width(), rendered.height(),
                                rendered.width() * bytesPerPixel, deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
                    QPainter painter(&view);
                    if (masked) {
                        painter.setCompositionMode(QPainter::CompositionMode_Source);
                        QPainterPath outside;
                        outside.addRect(QRectF(QPointF(0, 0), QSizeF(rendered)));
                        QPainterPath inside;
                        inside.addRect(visible);
                        painter.fillPath(outside.subtracted(inside), clear);
                        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
                    }
                    if (overlays) {
                        painter.setRenderHint(QPainter::Antialiasing);
                        painter.setRenderHint(QPainter::SmoothPixmapTransform);
                        const QSizeF frameSize(rendered);
                        if (!overlayImage.isNull()) {
                            const double w = settings.imageAbsolute
                                                 ? (settings.imagePixels > 0 ? settings.imagePixels : overlayImage.width()) * supersample
                                                 : frameSize.width() * qBound(1.0, settings.imageSize, 100.0) / 100;
                            const QSizeF size(w, w * overlayImage.height() / qMax(1, overlayImage.width()));
                            const QPointF offset(settings.imageOffsetX * supersample, settings.imageOffsetY * supersample);
                            painter.setOpacity(qBound(0.0, settings.imageOpacity / 100, 1.0));
                            painter.drawImage(QRectF(placeIn(settings.imagePosition, size, frameSize, offset), size), overlayImage);
                            painter.setOpacity(1);
                        }
                        if (!overlayName.isEmpty())
                            drawLabel(painter, overlayText(settings, top ? top->path : QString(), outputName),
                                      settings.namePosition, settings.nameSize, settings.nameOpacity, frameSize,
                                      QPointF(settings.nameOffsetX, settings.nameOffsetY) * supersample);
                        if (settings.timecodeOverlay) {
                            const qint64 outputIndex = index / (interlaced ? 2 : 1);
                            const bool count = settings.timecodeFormat == "frames";
                            QString tc;
                            if (settings.timecodeSource == "output")
                                tc = count ? QString::number(startFrame + outputIndex) : formatTimecode(startFrame + outputIndex, outputRate, isDropTimecode(settings.startTimecode, outputRate));
                            else if (settings.timecodeSource == "media") {
                                if (top) {
                                    auto it = mediaStarts.find(top->path);
                                    if (it == mediaStarts.end())
                                        it = mediaStarts.insert(top->path, [&] {
                                            const MediaInfo info = MediaInfo::probe(top->path);
                                            return qMakePair(info.startTimecode, info.fps());
                                        }());
                                    tc = mediaTimecode(it->first, it->second, top->sourceAt(frame) * state.fpsDen / qMax(1, state.fpsNum), count);
                                }
                            } else
                                tc = count ? QString::number(frame + state.startTimecode) : state.timecode(frame);
                            drawLabel(painter, tc, settings.timecodePosition, settings.timecodeSize, settings.timecodeOpacity, frameSize,
                                      QPointF(settings.timecodeOffsetX, settings.timecodeOffsetY) * supersample);
                        }
                    }
                }
                const qsizetype pixels = qsizetype(rendered.width()) * rendered.height();
                if (nv12 && !drawn) {
                    nv12Buf.resize(pixels * 3 / 2);
                    rgbaToNv12(reinterpret_cast<const uchar *>(rgba.constData()), rendered, reinterpret_cast<uchar *>(nv12Buf.data()));
                }
                if (!painted)
                    toHdrYuv(rgba, &hdrBuf);
                const QByteArray &picture = hdrYuv ? hdrBuf : nv12 && !drawn ? nv12Buf : rgba;
                const qsizetype bytes = hdrYuv ? pixels * 3 : nv12 ? pixels * 3 / 2 : pixels * bytesPerPixel;
                // Keep cancellation, progress and encoder backpressure per
                // output frame even when the rendered buffer is reused.
                for (;;) {
                    if (ffmpeg.state() != QProcess::Running || ffmpeg.write(picture.constData(), bytes) != bytes)
                        return stopped();
                    const Fed fed = feed(queueBytes);
                    if (fed == Fed::Canceled)
                        return abort(tr("Export canceled."));
                    if (fed == Fed::Stopped)
                        return stopped();
                    if (index + 1 == next)
                        break;
                    ++index;
                    reported = p0 + (p1 - p0) * double(index) / renderFrames;
                    if (!progress(reported))
                        return abort(tr("Export canceled."));
                }
            }
            const Fed fed = feed(0);
            if (fed == Fed::Canceled)
                return abort(tr("Export canceled."));
            if (fed == Fed::Stopped && ffmpeg.bytesToWrite() > 0)
                return stopped();
            ffmpeg.closeWriteChannel();
        } else {
            ffmpeg.closeWriteChannel();
            reported = 0.5;
            progress(reported);
        }
        // ffmpeg finishes the file (a second pass, the moov atom); a cancel
        // still stops it.
        reported = p1;
        while (!ffmpeg.waitForFinished(100)) {
            if (ffmpeg.state() == QProcess::NotRunning)
                break;
            readMessages();
            if (!keepWaiting())
                return abort(tr("Export canceled."));
        }
        if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
            const QString log = lastMessages();
            cleanup();
            return fail(tr("ffmpeg failed: %1").arg(log.isEmpty() ? tr("exit code %1").arg(ffmpeg.exitCode()) : log));
        }
    }
    // The GPU may have given way to the CPU along the way.
    if (rendererName && !audioOnly)
        *rendererName = gpu ? QStringLiteral("GPU") : QStringLiteral("CPU");

    // These names are private to the job. Only run() publishes to disk.
    if (imageSequence) {
        if (!QDir().rename(partialFolder, folder)) {
            cleanup();
            return fail(tr("Couldn't move the frames into place at %1.").arg(folder));
        }
    } else if (card) {
        p2::Clip clip;
        clip.name = clipName;
        clip.userName = settings.title.isEmpty() ? target.completeBaseName() : settings.title;
        clip.frames = renderFrames / (interlaced ? 2 : 1);
        clip.fpsNum = fpsNum;
        clip.fpsDen = fpsDen;
        clip.interlaced = interlaced;
        clip.height = height;
        clip.startTimecode = formatTimecode(startFrame, outputRate, isDropTimecode(settings.startTimecode, outputRate));
        // A drop-frame start (";") stays drop-frame on NTSC rates.
        if (fpsDen == 1001 && settings.startTimecode.contains(';'))
            clip.startTimecode = clip.startTimecode.left(8) + ';' + clip.startTimecode.mid(9);
        clip.bitsPerSample = audioCodecOf(*preset, settings) == "pcm_s16le" ? 16 : 24;
        clip.created = QDateTime::currentDateTime().toOffsetFromUtc(QDateTime::currentDateTime().offsetFromUtc());
        QString cardError;
        if (!p2::finish(partialFolder, clip, cardChannels, &cardError) || !QDir().rename(partialFolder, folder)) {
            cleanup();
            return fail(cardError.isEmpty() ? tr("Couldn't move the P2 card into place at %1.").arg(folder) : cardError);
        }
    } else if (separate) {
        if (!QFile::rename(videoPart, videoFile) || !QFile::rename(audioPart, audioFile)) {
            cleanup();
            return fail(tr("Couldn't move the streams into place beside %1.").arg(path));
        }
    } else {
        if (settings.vr && !audioOnly && (muxer == "mp4" || muxer == "mov")) {
            QString vrError;
            if (!injectSpherical(partial, settings, QSize(width, height), &vrError))
                qWarning("Couldn't mark the export as 360° video: %s", qPrintable(vrError));
        }
        if (!replaceWith(partial, path)) {
            // Neither file lost: the old one is back, the new one kept aside
            // (cleanup() would have deleted it with the temporaries).
            const QString kept = path + QStringLiteral(".unsaved");
            QFile::remove(kept);
            const bool saved = QFile::rename(partial, kept);
            cleanup();
            return fail(saved ? tr("Couldn't move the export into place at %1; it was saved as %2.").arg(path, kept)
                              : tr("Couldn't move the export into place at %1.").arg(path));
        }
    }

    // Sidecars beside the output.
    auto sidecarFailure = [&](const QSaveFile &file) {
        return fail(tr("Couldn't write %1. Check available space and permissions, then retry. %2")
                        .arg(QFileInfo(file.fileName()).fileName(), file.errorString()));
    };
    if (settings.captions == "sidecar" && !cues.isEmpty()) {
        const double fps = settings.captionFps > 0 ? settings.captionFps : exportFps;
        QSaveFile file(target.dir().filePath(target.completeBaseName() + "." + captionexport::extension(settings.captionFormat)));
        const auto data = captionexport::write(settings.captionFormat, cues, fps, state.dropFrame && dropFrameRate(fps), title);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            return sidecarFailure(file);
    }
    if (settings.metadata == "sidecar" || settings.metadata == "both") {
        // An XMP packet with Dublin Core fields and the markers.
        QSaveFile file(target.dir().filePath(target.completeBaseName() + ".xmp"));
        if (!file.open(QIODevice::WriteOnly))
            return sidecarFailure(file);
        {
            QXmlStreamWriter xml(&file);
            xml.setAutoFormatting(true);
            xml.writeStartDocument();
            xml.writeNamespace("adobe:ns:meta/", "x");
            xml.writeNamespace("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "rdf");
            xml.writeNamespace("http://purl.org/dc/elements/1.1/", "dc");
            xml.writeNamespace("http://ns.adobe.com/xap/1.0/", "xmp");
            xml.writeNamespace("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "xmpDM");
            xml.writeStartElement("adobe:ns:meta/", "xmpmeta");
            xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "RDF");
            xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Description");
            xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "about", "");
            xml.writeTextElement("http://ns.adobe.com/xap/1.0/", "CreatorTool", "A1Edit");
            auto alt = [&](const QString &name, const QString &value) {
                if (value.isEmpty())
                    return;
                xml.writeStartElement("http://purl.org/dc/elements/1.1/", name);
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", name == "creator" ? "Seq" : "Alt");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                if (name != "creator")
                    xml.writeAttribute("xml:lang", "x-default");
                xml.writeCharacters(value);
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
            };
            alt("title", title);
            alt("creator", settings.author);
            alt("rights", settings.copyright);
            alt("description", settings.description);
            if (!settings.startTimecode.isEmpty()) {
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "startTimecode");
                xml.writeAttribute("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "timeValue",
                                   formatTimecode(parseTimecode(settings.startTimecode, outputRate), outputRate, isDropTimecode(settings.startTimecode, outputRate)));
                xml.writeEndElement();
            }
            if (settings.markers) {
                // Premiere's own layout: one Tracks entry holding the markers in frames.
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "Tracks");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Bag");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "parseType", "Resource");
                xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "trackName", "Comment");
                xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "frameRate", QString("f%1s%2").arg(fpsNum).arg(fpsDen));
                xml.writeStartElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "markers");
                xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "Seq");
                for (const Marker &m : state.markers) {
                    if (m.frame < from || m.frame >= to)
                        continue;
                    xml.writeStartElement("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "li");
                    xml.writeAttribute("http://www.w3.org/1999/02/22-rdf-syntax-ns#", "parseType", "Resource");
                    xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "startTime",
                                         QString::number(std::llround(relative(m.frame) * outputRate)));
                    if (m.duration > 0)
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "duration",
                                             QString::number(std::llround(m.duration / sequenceRate / tempo * outputRate)));
                    xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "name", m.name);
                    if (!m.comment.isEmpty())
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "comment", m.comment);
                    if (!m.type.isEmpty())
                        xml.writeTextElement("http://ns.adobe.com/xmp/1.0/DynamicMedia/", "type", m.type);
                    xml.writeEndElement();
                }
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
            }
            xml.writeEndDocument();
            if (xml.hasError() || !file.commit())
                return sidecarFailure(file);
        }
    }
    progress(1.0);
    return true;
}

QStringList Exporter::preflight(bool useInOut, const QVariantMap &settings) const
{
    const TimelineState state = m_scene.find(m_scene.root) ? *m_scene.find(m_scene.root) : TimelineState::makeDefault();
    qint64 from = 0, to = 0;
    range(state, useInOut, settings, &from, &to);
    return effectProblems(m_scene, from, to);
}

void Exporter::start(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settingsMap)
{
    if (m_running)
        return;
    Job job;
    job.scene = m_scene;
    const TimelineState state = m_scene.find(m_scene.root) ? *m_scene.find(m_scene.root) : TimelineState::makeDefault();
    range(state, useInOut, settingsMap, &job.from, &job.to);
    job.path = path;
    job.presetId = presetId;
    job.name = QFileInfo(path).fileName();
    job.settings = Settings::fromMap(settingsMap);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    // A direct export runs ahead of anything queued.
    m_queue.prepend(job);
    emit queueChanged();
    runJob(0);
}

void Exporter::runJob(int index)
{
    if (index < 0 || index >= m_queue.size() || m_running)
        return;
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
    Job &job = m_queue[index];
    job.status = "running";
    job.startedMs = QDateTime::currentMSecsSinceEpoch();
    m_current = index;
    m_cancel = false;
    m_running = true;
    m_progress = 0;
    m_status = tr("Rendering");
    emit runningChanged();
    emit progressChanged();
    emit queueChanged();

    QPointer<Exporter> self(this);
    const Job copy = job;
    m_thread = QThread::create([self, copy, this] {
        QString error;
        double last = -1;
        QString renderer;
        const bool ok = run(copy.scene, copy.from, copy.to, copy.path, copy.presetId, [&](double value) {
            if (value - last >= 0.002 || value >= 1.0) {
                last = value;
                QMetaObject::invokeMethod(qApp, [self, value] {
                    if (!self)
                        return;
                    self->m_progress = value;
                    emit self->progressChanged();
                }, Qt::QueuedConnection);
            }
            // Preferences > Playback > Pause Media Encoder queue during
            // playback: queued exports wait here while the monitors play.
            while (m_queuePaused.load() && m_queueRunning && !m_cancel.load())
                QThread::msleep(50);
            return !m_cancel.load();
        }, &error, copy.preferGpu, copy.options, &renderer, copy.settings);
        // What it measures now it's written (integrated, range, true peak).
        const QString loudness = ok && !m_cancel.load() ? loudnessReport(copy.path) : QString();
        QMetaObject::invokeMethod(qApp, [self, ok, copy, error, renderer, loudness] {
            if (!self)
                return;
            self->m_running = false;
            self->m_status = ok ? tr("Done") : error;
            if (self->m_current >= 0 && self->m_current < self->m_queue.size()) {
                Job &done = self->m_queue[self->m_current];
                done.status = ok ? "done" : "failed";
                done.message = ok ? tr("Exported with the %1 renderer").arg(renderer)
                                        + (loudness.isEmpty() ? QString() : QStringLiteral(" · ") + loudness)
                                  : error;
                done.elapsedMs = QDateTime::currentMSecsSinceEpoch() - done.startedMs;
                self->logJob(done);
                if (ok && self->m_queueRunning)
                    self->m_queueOutputs << done.path;
            }
            const bool canceled = self->m_cancel.load();
            self->m_current = -1;
            emit self->runningChanged();
            emit self->progressChanged();
            emit self->queueChanged();
            QString done = tr("Exported %1 (%2 render)").arg(QFileInfo(copy.path).fileName(), renderer);
            if (copy.settings.ftp)
                done += tr(", uploaded to %1").arg(copy.settings.ftpServer.trimmed());
            if (!loudness.isEmpty())
                done += QStringLiteral(" · ") + loudness;
            emit self->finished(ok, copy.path, ok ? done : error);
            if (ok && copy.settings.importIntoProject)
                emit self->importRequested(copy.path);
            // The queue carries on with the next waiting export.
            if (self->m_queueRunning && !canceled) {
                for (int i = 0; i < self->m_queue.size(); ++i)
                    if (self->m_queue[i].status == "waiting") {
                        self->runJob(i);
                        return;
                    }
                self->m_queueRunning = false;
                self->queueEnded();
            }
            self->m_queueRunning = false;
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

QVariantList Exporter::queue() const
{
    QVariantList list;
    for (const Job &job : m_queue) {
        const Preset preset = presetById(job.presetId);
        list.append(QVariantMap{{"name", job.name}, {"path", job.path}, {"preset", preset.label}, {"presetId", job.presetId},
                                {"status", job.status}, {"message", job.message},
                                {"frames", double(job.to - job.from)}});
    }
    return list;
}

void Exporter::enqueue(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings, const QString &name)
{
    Job job;
    job.scene = m_scene;
    const TimelineState state = m_scene.find(m_scene.root) ? *m_scene.find(m_scene.root) : TimelineState::makeDefault();
    range(state, useInOut, settings, &job.from, &job.to);
    job.path = path;
    job.presetId = presetId;
    job.name = name.isEmpty() ? QFileInfo(path).fileName() : name;
    job.settings = Settings::fromMap(settings);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    m_queue.append(job);
    emit queueChanged();
}

void Exporter::enqueueScene(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                            const QVariantMap &settings, const QString &name)
{
    Job job;
    job.scene = scene;
    job.from = from;
    job.to = to;
    job.path = path;
    job.presetId = presetId;
    job.name = name.isEmpty() ? QFileInfo(path).fileName() : name;
    job.settings = Settings::fromMap(settings);
    job.options = m_options;
    job.preferGpu = m_preferGpu;
    m_queue.append(job);
    emit queueChanged();
}

void Exporter::startQueue()
{
    if (!m_queueRunning)
        m_queueOutputs.clear();
    m_queueRunning = true;
    if (m_running)
        return;
    for (int i = 0; i < m_queue.size(); ++i)
        if (m_queue[i].status == "waiting") {
            runJob(i);
            return;
        }
    m_queueRunning = false;
}

void Exporter::removeFromQueue(int index)
{
    if (index < 0 || index >= m_queue.size() || index == m_current)
        return;
    m_queue.removeAt(index);
    if (m_current > index)
        --m_current;
    emit queueChanged();
}

int Exporter::addOutput(int index, const QString &presetId, const QVariantMap &settings, const QString &label)
{
    if (index < 0 || index >= m_queue.size() || presetById(presetId).id.isEmpty())
        return -1;
    Job job = m_queue[index];
    const QFileInfo first(job.path);
    // Beside the first output, not over any file or another item's output.
    const QString ext = extensionFor(presetId);
    QString path;
    for (int n = 0;; ++n) {
        path = first.absolutePath() + "/" + first.completeBaseName() + (n ? QString("_%1").arg(n) : QString()) + "." + ext;
        const bool taken = QFileInfo::exists(path)
                           || std::any_of(m_queue.cbegin(), m_queue.cend(), [&](const Job &j) { return j.path == path; });
        if (!taken)
            break;
    }
    job.path = path;
    job.presetId = presetId;
    job.settings = Settings::fromMap(settings);
    job.name = QFileInfo(path).fileName() + (label.isEmpty() ? QString() : QStringLiteral(" · ") + label);
    job.status = "waiting";
    job.message.clear();
    job.startedMs = job.elapsedMs = 0;
    m_queue.insert(index + 1, job);
    if (m_current > index)
        ++m_current;
    emit queueChanged();
    return index + 1;
}

QString Exporter::encodeLogPath()
{
    return apppaths::writable(QStandardPaths::AppDataLocation) + "/Encode Log.txt";
}

QString Exporter::encodeLogUrl() const
{
    return QUrl::fromLocalFile(encodeLogPath()).toString();
}

void Exporter::logJob(const Job &job)
{
    QFile file(encodeLogPath());
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    const QString line = QStringList{QDateTime::fromMSecsSinceEpoch(job.startedMs).toString(Qt::ISODate), job.name,
                                     presetById(job.presetId).label, job.path, job.status,
                                     QString::number(job.elapsedMs / 1000.0, 'f', 1) + " s",
                                     QString(job.message).replace('\n', ' ')}
                             .join('\t');
    file.write(line.toUtf8() + "\n");
}

QStringList Exporter::encodeLog(int lines) const
{
    QFile file(encodeLogPath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    // The tail only: the log grows with every export.
    const qint64 tail = 256 * 1024;
    if (file.size() > tail)
        file.seek(file.size() - tail);
    QStringList all = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
    if (file.size() > tail && !all.isEmpty())
        all.removeFirst(); // cut mid-line
    return all.mid(std::max<qsizetype>(0, all.size() - lines));
}

void Exporter::clearEncodeLog()
{
    QFile::remove(encodeLogPath());
}

QStringList Exporter::shutdownCommand()
{
#if defined(Q_OS_WIN)
    return {"shutdown", "/s", "/t", "60"};
#elif defined(Q_OS_MACOS)
    return {"osascript", "-e", "tell application \"System Events\" to shut down"};
#else
    return {"systemctl", "poweroff"};
#endif
}

void Exporter::setAfterQueue(const QString &action)
{
    const QString value = QStringList{"none", "openFolder", "copy", "shutdown"}.contains(action) ? action : "none";
    if (value == m_afterQueue)
        return;
    m_afterQueue = value;
    emit afterQueueChanged();
}

void Exporter::setAfterQueueFolder(const QString &folder)
{
    if (folder == m_afterQueueFolder)
        return;
    m_afterQueueFolder = folder;
    emit afterQueueChanged();
}

void Exporter::queueEnded()
{
    const QStringList outputs = m_queueOutputs;
    m_queueOutputs.clear();
    if (outputs.isEmpty() || m_afterQueue == "none")
        return;
    if (m_afterQueue == "openFolder") {
        emit revealRequested(QFileInfo(outputs.last()).absolutePath());
        return;
    }
    if (m_afterQueue == "copy") {
        if (m_afterQueueFolder.isEmpty() || !QDir().mkpath(m_afterQueueFolder)) {
            emit afterQueueDone(tr("Couldn't copy the exports: no folder to copy to."));
            return;
        }
        // On a worker: exports can be gigabytes.
        const QString folder = m_afterQueueFolder;
        QPointer<Exporter> self(this);
        QThreadPool::globalInstance()->start([self, outputs, folder] {
            int copied = 0;
            for (const QString &path : outputs) {
                // Every file of the export: an image sequence's or P2 card's
                // folder, "no muxer"'s pair, caption and XMP sidecars.
                const QList<QPair<QString, QString>> files = outputFiles(path);
                bool whole = !files.isEmpty();
                for (const auto &[file, relative] : files) {
                    const QString target = folder + "/" + relative;
                    // Already there (the copy folder is the export's own):
                    // replacing the "old copy" would delete the export itself.
                    const QString source = QFileInfo(file).canonicalFilePath();
                    if (!source.isEmpty() && source == QFileInfo(target).canonicalFilePath())
                        continue;
                    QDir().mkpath(QFileInfo(target).absolutePath());
                    if (!copyOver(file, target))
                        whole = false;
                }
                copied += whole ? 1 : 0;
            }
            QMetaObject::invokeMethod(qApp, [self, copied, total = outputs.size(), folder] {
                if (self)
                    emit self->afterQueueDone(copied == total ? tr("Copied %n export(s) to %1", nullptr, copied).arg(folder)
                                                              : tr("Copied %1 of %2 exports to %3").arg(copied).arg(total).arg(folder));
            }, Qt::QueuedConnection);
        });
        return;
    }
    if (m_afterQueue == "shutdown") {
        const QStringList command = shutdownCommand();
        const bool ok = QProcess::startDetached(command.first(), command.mid(1));
        emit afterQueueDone(ok ? tr("The queue is done; shutting down.") : tr("The queue is done, but the system wouldn't shut down."));
    }
}

void Exporter::clearFinished()
{
    for (int i = int(m_queue.size()) - 1; i >= 0; --i)
        if (i != m_current && (m_queue[i].status == "done" || m_queue[i].status == "failed"))
            removeFromQueue(i);
}

// ---- Presets -----------------------------------------------------------------------

QString Exporter::presetFolder()
{
    return apppaths::writable(QStandardPaths::AppDataLocation) + "/Export Presets";
}

namespace {
QString presetFileName(const QString &name)
{
    QString safe = name;
    safe.replace(QRegularExpression("[/\\\\:*?\"<>|]"), "_");
    return Exporter::presetFolder() + "/" + safe + ".json";
}
}

QVariantList Exporter::userPresets() const
{
    QVariantList list;
    const QDir dir(presetFolder());
    for (const QString &file : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
        if (json.value("format").toString().isEmpty())
            continue;
        list.append(QVariantMap{{"name", json.value("name").toString(QFileInfo(file).completeBaseName())},
                                {"presetId", json.value("format").toString()},
                                {"group", json.value("group").toString()},
                                {"settings", json.value("settings").toObject().toVariantMap()}});
    }
    return list;
}

bool Exporter::savePreset(const QString &name, const QString &presetId, const QVariantMap &settings)
{
    if (name.trimmed().isEmpty() || presetId.isEmpty())
        return false;
    QDir().mkpath(presetFolder());
    QVariantMap clean = Settings::fromMap(settings).toMap();
    // Destinations aren't part of a preset (and the password never is).
    for (auto it = clean.begin(); it != clean.end();)
        it = it.key().startsWith("ftp") ? clean.erase(it) : std::next(it);
    QJsonObject json{{"name", name.trimmed()}, {"format", presetId}, {"settings", QJsonObject::fromVariantMap(clean)},
                     {"application", "A1Edit"}};
    // Saving over a preset keeps its Preset Manager group. The old file is
    // closed before the new one replaces it (Windows can't rename over an
    // open file).
    {
        QFile old(presetFileName(name.trimmed()));
        if (old.open(QIODevice::ReadOnly)) {
            const QString group = QJsonDocument::fromJson(old.readAll()).object().value("group").toString();
            if (!group.isEmpty())
                json.insert("group", group);
        }
    }
    QSaveFile file(presetFileName(name.trimmed()));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(json).toJson()) < 0 || !file.commit())
        return false;
    emit userPresetsChanged();
    return true;
}

bool Exporter::setPresetGroup(const QString &name, const QString &group)
{
    QFile file(presetFileName(name));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    if (json.value("format").toString().isEmpty())
        return false;
    if (group.trimmed().isEmpty())
        json.remove("group");
    else
        json.insert("group", group.trimmed());
    QSaveFile out(presetFileName(name));
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(json).toJson()) < 0 || !out.commit())
        return false;
    emit userPresetsChanged();
    return true;
}

bool Exporter::deletePreset(const QString &name)
{
    if (!QFile::remove(presetFileName(name)))
        return false;
    emit userPresetsChanged();
    return true;
}

QString Exporter::importPreset(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const QString format = json.value("format").toString();
    if (format.isEmpty() || presetById(format).id.isEmpty())
        return {};
    const QString name = json.value("name").toString(QFileInfo(path).completeBaseName());
    if (!savePreset(name, format, json.value("settings").toObject().toVariantMap()))
        return {};
    if (!json.value("group").toString().isEmpty())
        setPresetGroup(name, json.value("group").toString());
    return name;
}

bool Exporter::exportPreset(const QString &name, const QString &path) const
{
    const QString source = presetFileName(name);
    if (!QFile::exists(source))
        return false;
    return copyOver(source, path);
}

void Exporter::cancelPreview()
{
    m_previewLatest->store(++m_previewSerial);
    if (m_previewPool)
        m_previewPool->clear();
}

void Exporter::renderPreview(qint64 frame, const QVariantMap &map)
{
    cancelPreview();
    const SequenceSet scene = m_scene;
    const TimelineState *state = scene.find(scene.root);
    const qint64 duration = state ? state->duration() : 0;
    if (duration <= 0) {
        emit previewFailed();
        return;
    }
    frame = qBound<qint64>(0, frame, duration - 1);
    // Only what shapes the picture; a preview needs no sound or sidecars.
    Settings s = Settings::fromMap(map);
    s.captions = "keep";
    s.metadata = "none";
    s.loudness = false;
    s.tuneSeconds = 0;
    s.maxQuality = false;
    s.fieldOrder = "progressive";
    s.fpsNum = 0;
    const int w = s.width > 0 ? s.width : state->width, h = s.height > 0 ? s.height : state->height;
    if (s.imageAbsolute && s.imagePixels <= 0 && !s.imageOverlay.isEmpty())
        s.imagePixels = imageload::probeSize(s.imageOverlay).width();
    if (w > 960) {
        s.width = 960;
        s.height = qMax(2, int(std::lround(h * 960.0 / w)) / 2 * 2);
        for (int *v : {&s.imageOffsetX, &s.imageOffsetY, &s.imagePixels, &s.nameOffsetX, &s.nameOffsetY, &s.timecodeOffsetX,
                       &s.timecodeOffsetY})
            *v = *v * 960 / w;
    }
    s.outputNameHint = map.value("outputPath").toString();
    const int serial = m_previewSerial;
    const RenderOptions options = m_options;
    QPointer<Exporter> self(this);
    // One preview worker of its own: settings tweaks queue behind the render
    // in progress instead of piling up on the global pool beside playback,
    // a queued request that a newer one replaced never starts, and the one
    // rendering stops at its next progress check.
    if (!m_previewPool) {
        m_previewPool = new QThreadPool;
        m_previewPool->setMaxThreadCount(1);
    }
    const std::shared_ptr<std::atomic<int>> latest = m_previewLatest;
    m_previewPool->start([self, scene, frame, s, serial, options, latest] {
        const auto current = [latest, serial] { return latest->load() == serial; };
        if (!current())
            return;
        const QString folder = previewFolder();
        QDir().mkpath(folder);
        const QString name = QString("preview-%1").arg(serial);
        // Every older preview folder, not just serial - 4 (a serial that
        // never rendered left its folder behind for good).
        for (const QString &old : QDir(folder).entryList({"preview-*"}, QDir::Dirs | QDir::NoDotAndDotDot))
            if (bool ok = false; old.mid(8).toInt(&ok) <= serial - 4 && ok)
                QDir(folder + "/" + old).removeRecursively();
        QString error;
        if (!run(scene, frame, frame + 1, folder + "/" + name + ".png", "png", [current](double) { return current(); }, &error, false,
                 options, nullptr, s)) {
            QMetaObject::invokeMethod(qApp, [self, serial] {
                if (self && serial == self->m_previewSerial)
                    emit self->previewFailed();
            }, Qt::QueuedConnection);
            return;
        }
        const QString file = folder + "/" + name + "/" + name + "_00001.png";
        QMetaObject::invokeMethod(qApp, [self, file, serial] {
            if (self && serial == self->m_previewSerial)
                emit self->previewReady(QUrl::fromLocalFile(file).toString());
        }, Qt::QueuedConnection);
    });
}

QString Exporter::previewFolder()
{
    return QDir(QDir::tempPath()).filePath(QStringLiteral("a1edit-preview-%1").arg(QCoreApplication::applicationPid()));
}

void Exporter::removePreviewFolder()
{
    QDir(previewFolder()).removeRecursively();
}

void Exporter::sweepStalePreviewFolders()
{
    const QDir temp(QDir::tempPath());
    for (const QString &name : temp.entryList({"a1edit-preview*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        // "a1edit-preview" alone: the folder every instance once shared.
        bool ok = false;
        const qint64 pid = name.mid(int(qstrlen("a1edit-preview-"))).toLongLong(&ok);
        if (name == "a1edit-preview" || (ok && pid != QCoreApplication::applicationPid() && !gpuguard::isProcessAlive(pid)))
            QDir(temp.filePath(name)).removeRecursively();
    }
}

void Exporter::exportFrameLater(qint64 frame, const QString &path, const QString &presetId)
{
    // Export Frame's render and encode on a worker; frameExported when done.
    const TimelineState *state = m_scene.find(m_scene.root);
    const Preset preset = presetById(presetId);
    if (!state || state->duration() <= 0 || preset.kind != "image") {
        emit frameExported(false, path, tr("Nothing to export."));
        return;
    }
    frame = qBound<qint64>(0, frame, state->duration() - 1);
    QPointer<Exporter> self(this);
    QThreadPool::globalInstance()->start([self, scene = m_scene, frame, path, presetId, extension = preset.extension, options = m_options] {
        QTemporaryDir folder;
        QString error;
        Settings s;
        s.quality = "best";
        s.captions = "keep";
        s.metadata = "none";
        bool ok = folder.isValid()
                  && run(scene, frame, frame + 1, folder.filePath("frame." + extension), presetId, [](double) { return true; }, &error,
                         false, options, nullptr, s);
        if (ok) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            ok = copyOver(folder.filePath("frame/frame_00001." + extension), path);
        }
        QMetaObject::invokeMethod(qApp, [self, ok, path, error] {
            if (self)
                emit self->frameExported(ok, path, error);
        }, Qt::QueuedConnection);
    });
}

bool Exporter::exportFrame(qint64 frame, const QString &path, const QString &presetId)
{
    const TimelineState *state = m_scene.find(m_scene.root);
    const Preset preset = presetById(presetId);
    if (!state || state->duration() <= 0 || preset.kind != "image")
        return false;
    frame = qBound<qint64>(0, frame, state->duration() - 1);
    // A one-frame image sequence, then its only file moves into place.
    QTemporaryDir folder;
    QString error;
    Settings s;
    s.quality = "best";
    s.captions = "keep";
    s.metadata = "none";
    if (!folder.isValid()
        || !run(m_scene, frame, frame + 1, folder.filePath("frame." + preset.extension), presetId, [](double) { return true; }, &error,
                false, m_options, nullptr, s)) {
        m_status = error;
        emit progressChanged();
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    return copyOver(folder.filePath("frame/frame_00001." + preset.extension), path);
}

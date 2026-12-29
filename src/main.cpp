// a1edit: a non-linear video editor in the shape of Premiere Pro.

// From VERSION, set by CMake or qmake.
#ifndef A1EDIT_VERSION
#define A1EDIT_VERSION "0.0.0-dev"
#endif

#include <QLibrary>
#include "hdroutput.h"
#include "keyedlistmodel.h"
#include "sequenceindex.h"
#include "audioautotag.h"
#include "apppaths.h"
#include "audiopreview.h"
#include "audiodecoder.h"
#include "cli.h"
#include "conform.h"
#include "exporter.h"
#include "sequencesettings.h"
#include "focusguard.h"
#include "gesturewatch.h"
#include "keywatch.h"
#include "gpuguard.h"
#include "fx_reframe.h"
#include "bgremove.h"
#include "aimodels.h"
#include "objectpicker.h"
#include "imageedit.h"
#include "formattemplates.h"
#include "watchfolders.h"
#include "colorlut.h"
#include "ingest.h"
#include "mediameta.h"
#include "transcriber.h"
#include "agentbridge.h"
#include "transcriptedit.h"

#include <QThreadPool>
#include <QMediaDevices>
#include <QThread>
#include <private/qplatformaudiodevices_p.h>
#include <private/qplatformmediaintegration_p.h>
#include "ffmpeg.h"
#include "mediapool.h"
#include "mediaviews.h"
#include "clipstrip.h"
#include "iconprovider.h"
#include <QSocketNotifier>
#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <rhi/qrhi.h>
#include <chrono>
#include <thread>
#include "sampleview.h"
#include "spectrogram.h"
#include "interfacebackend.h"
#include "gpuinfo.h"
#include "gpurenderer.h"
#include "parallel.h"
#include "perfprobe.h"
#include "textviewportsweep.h"
#include "movecoalescer.h"
#include "childwindowstacking.h"
#include "safeareaquiet.h"
#include "player.h"
#include "filepicker.h"
#include "portalfilepicker.h"
#include "audiotap.h"
#include "previewcache.h"
#include "rawsdk.h"
#include "voiceover.h"
#include "voicesession.h"
#include "programview.h"
#include "scopes.h"
#include "screencolor.h"
#include "collab.h"
#include "keymap.h"
#include "windowfilters.h"
#ifdef Q_OS_MACOS
#include "macfilepicker.h"
#endif
#include "klipy.h"
#include "openverse.h"
#include "presetlibrary.h"
#include "clipops.h"
#include "motiontools.h"
#include "screentools.h"
#include "recorder.h"
#include "project.h"
#include "proxymanager.h"
#include "compositor.h"
#include "mediajobs.h"
#include "settings.h"
#include "scriptdriver.h"
#include "session.h"
#include "desktopaccess.h"
#include "pointerscrub.h"
#include "srtstream.h"
#include "theme.h"
#include "interfacefont.h"
#include "timeline.h"
#include "translator.h"
#include "transitions.h"
#include "trimcursors.h"
#include "updater.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QRegularExpression>
#if defined(A1EDIT_PORTAL)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#endif
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlDebuggingEnabler>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtGui/qtguiglobal.h>
// QVulkanInstance is only declared when the Vulkan headers are there at
// build time (Qt loads the Vulkan library itself when the app runs).
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#define A1EDIT_VULKAN_PROBE 1
#include <QVulkanInstance>
#include <QVulkanFunctions>
#include <QVarLengthArray>
#endif
#include <QDateTime>
#include <QSysInfo>
#include <QScreen>
#include <QSGRendererInterface>
#include <QMutex>
#include <QStandardPaths>
#include <ctime>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifdef Q_OS_WIN
// Hybrid laptops (NVIDIA Optimus, AMD switchable graphics) run a program on
// the integrated GPU unless its executable exports these: the interface,
// exports, the HDR window and D3D11VA decoding all landed on the weak chip.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {
// The calling thread's own CPU time, in ms.
qint64 threadCpuMs()
{
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
        return 0;
    auto ticks = [](const FILETIME &t) { return (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; }; // 100 ns
    return (ticks(kernel) + ticks(user)) / 10000;
#else
    timespec cpu{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu);
    return qint64(cpu.tv_sec) * 1000 + cpu.tv_nsec / 1000000;
#endif
}
}
#include <QElapsedTimer>
#include <QFuture>
#include <QtConcurrent/QtConcurrentRun>

// Every message Qt and A1Edit log also goes to a file, a1edit.log in the
// app's data folder (%LOCALAPPDATA%\a1edit on Windows), so a window that
// never shows up on someone's machine still leaves a trail to look at.
static QtMessageHandler g_previousHandler = nullptr;
static QFile *g_logFile = nullptr;
static void logToFile(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (g_logFile) {
        static QMutex mutex;
        QMutexLocker lock(&mutex);
        static const char *kinds[] = {"debug", "warning", "critical", "fatal", "info"};
        const QByteArray line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz ").toUtf8() + kinds[qBound(0, int(type), 4)]
                                + (context.category && qstrcmp(context.category, "default") ? QByteArray(" ") + context.category : QByteArray())
                                + ": " + message.toUtf8() + "\n";
        g_logFile->write(line);
        g_logFile->flush();
    }
    if (g_previousHandler)
        g_previousHandler(type, context, message);
}
#if defined(A1EDIT_PORTAL)
// The desktop's interface font family ("Adwaita Sans 11" from the settings
// portal, which every desktop with a portal answers), or Noto Sans.
static QString desktopInterfaceFont()
{
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                       "org.freedesktop.portal.Settings", "ReadOne");
    call << QStringLiteral("org.gnome.desktop.interface") << QStringLiteral("font-name");
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        QVariant value = reply.arguments().first();
        while (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        // "Family Name 11": the size goes; the app keeps its own.
        const QString family = value.toString().remove(QRegularExpression("\\s+[0-9.]+$")).trimmed();
        if (!family.isEmpty() && QFontDatabase::hasFamily(family))
            return family;
    }
    return QStringLiteral("Noto Sans");
}
#elif !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
static QString desktopInterfaceFont() { return QStringLiteral("Noto Sans"); }
#endif

static void startLog()
{
    const QString folder = apppaths::writable(QStandardPaths::GenericDataLocation) + "/a1edit";
    QDir().mkpath(folder);
    // The last run's log stays beside it: when A1Edit restarted itself after
    // a hang (or someone sends the log after one), that run is the one to read.
    if (QFileInfo::exists(folder + "/a1edit.log")) {
        QFile::remove(folder + "/a1edit-previous.log");
        QFile::rename(folder + "/a1edit.log", folder + "/a1edit-previous.log");
    }
    auto *file = new QFile(folder + "/a1edit.log");
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        delete file;
        return;
    }
    g_logFile = file;
    g_previousHandler = qInstallMessageHandler(logToFile);
}

// Set at the first frame: the font list may be asked for from then on.
static bool g_fontsReady = false;

int main(int argc, char *argv[])
{
    if (argc == 3 && QByteArrayView(argv[1]) == "--probe-vst3") {
        QCoreApplication probe(argc, argv);
        QLibrary module(probe.arguments().at(2));
        return module.load() && module.resolve("GetPluginFactory") ? 0 : 1;
    }
    // Startup time to the first frame, for the log.
    QElapsedTimer sinceStart;
    sinceStart.start();
    // A1EDIT_QML_PROFILE=1: lets qmlprofiler attach (-qmljsdebugger), to see
    // which bindings and handlers cost the time.
    if (qEnvironmentVariableIntValue("A1EDIT_QML_PROFILE") > 0)
        QQmlDebuggingEnabler::enableDebugging(true);
#ifdef Q_OS_MACOS
    // Opened from the Finder or the Dock, an app gets launchd's bare PATH,
    // without Homebrew, so ffmpeg and ffprobe (export, previews, scans)
    // would not be found. Add Homebrew's folders when they're missing.
    {
        QByteArray path = qgetenv("PATH");
        const QList<QByteArray> parts = path.split(':');
        for (const QByteArray &dir : {QByteArray("/usr/local/bin"), QByteArray("/opt/homebrew/bin")})
            if (!parts.contains(dir))
                path = dir + (path.isEmpty() ? QByteArray() : ":" + path);
        qputenv("PATH", path);
    }
#endif
    const bool command = cli::handles(argc, argv);
    // Commands never show a window. With a display they still connect to it,
    // which is what lets Vulkan render exports on the GPU; without one they
    // run offscreen and render on the CPU. Only where a display is optional:
    // macOS and Windows always have theirs (and their packages carry only the
    // cocoa or windows platform plugin, so offscreen would fail to start).
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (command && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY")
        && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif

    // Qt Multimedia only plays and records audio here, yet its FFmpeg
    // backend opens every hardware video API when first used (VDPAU, CUDA,
    // VA-API, QSV, Vulkan), and VA-API can hang on NVIDIA's Linux driver.
    // A list with no names in it turns that off (an empty value would
    // unset the variable on Windows).
    for (const char *name : {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"})
        if (!qEnvironmentVariableIsSet(name))
            qputenv(name, ",");

    // Keep fractional scaling crisp on Linux Wayland/X11 and HiDPI monitors (#91, #93).
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    app.setApplicationName("a1edit");
    app.setApplicationVersion(QStringLiteral(A1EDIT_VERSION));
    // The Windows package carries ffmpeg.exe and ffprobe.exe next to
    // a1edit.exe; put that folder first on PATH so every lookup and every
    // QProcess finds them, not only Windows' own search of the app folder.
    {
        const QString here = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
        const bool bundled = QFileInfo::exists(here + "/ffmpeg.exe");
#else
        const bool bundled = QFileInfo::exists(here + "/ffmpeg");
#endif
        if (bundled)
            qputenv("PATH", QDir::toNativeSeparators(here).toLocal8Bit() + QDir::listSeparator().toLatin1() + qgetenv("PATH"));
    }
    ff::quietLogs();
    if (command) {
        const int status = cli::run(argc, argv);
        // As at the window's quit: a command that never got a hardware frame
        // back (no GPU decoder here) didn't crash in one. Left open, the next
        // start counted it as a crash, and a second export turned hardware
        // decoding off.
        ff::endHardwareGuard();
        return status;
    }
    // Qt Multimedia's FFmpeg backend tries every hardware video API (VDPAU,
    // CUDA, VA-API, QSV, Vulkan) when first used, over a second here. It
    // loads on a pool thread beside the window, instead of on the GUI
    // thread at startup or at the first play; its objects then belong to
    // the GUI thread as if made there. Commands skip it: they never play
    // audio, and one that ends first would tear Qt down under it.
    QFuture<void> mediaWarmup = QtConcurrent::run([] {
        QMediaDevices::defaultAudioOutput();
        QPlatformMediaIntegration *integration = QPlatformMediaIntegration::instance();
        if (QPlatformAudioDevices *devices = integration->audioDevices(); devices && devices->thread() == QThread::currentThread())
            devices->moveToThread(QCoreApplication::instance()->thread());
        if (integration->thread() == QThread::currentThread())
            integration->moveToThread(QCoreApplication::instance()->thread());
    });
    startLog();
    qInfo().noquote() << "A1Edit" << app.applicationVersion() << "on" << QSysInfo::prettyProductName() << QSysInfo::currentCpuArchitecture();

    // The interface draws through the GPU unless A1EDIT_GPU=off, or the GPU
    // took A1Edit down (or hung it until it was closed) twice in a row while
    // showing the window: then Qt Quick's software renderer draws it, and the
    // monitors composite on the CPU.
    QString uiGpuProblem;
    const bool gpuOff = gpuguard::mode() == gpuguard::Mode::Off;
    // A block holds for these GPUs and drivers only: a driver update or a
    // new card gets a fresh try (gpuguard.h).
    gpuguard::setDriverSignature(gpuinfo::signature());
    // --after-gpu-restart=STEP:N: the watchdog further down started this
    // process after STEP's backend hung, for the Nth time in a row.
    QString restartedFrom;
    int gpuRestarts = 0;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg.startsWith(QLatin1String("--after-gpu-restart="))) {
            const QString value = arg.section('=', 1);
            restartedFrom = value.section(':', 0, 0);
            gpuRestarts = value.section(':', 1, 1).toInt();
        }
    }
    // Which guard step the interface draws under, so the handlers further
    // down clear or block the backend actually in use.
    QString uiStep = QStringLiteral("ui");
    bool softwareUi = true;
    // That verdict belongs to one graphics API, though, not to the card: the
    // Direct3D 11 backend Qt Quick picks by default on Windows can stall on a
    // driver that runs Vulkan perfectly. On an AMD Vega iGPU the render thread
    // starts its first frame and never finishes it -- no scene graph error, no
    // crash, just a window that never paints until it is killed, which is what
    // the guard counts. So each API has its own step, tried in turn: on
    // Windows Direct3D 11, Direct3D 12, Vulkan, then OpenGL (Intel HD
    // 2000-4600 has no Vulkan driver there, and the CPU renderer is the
    // slowest choice on those machines); on Linux OpenGL, then Vulkan. Only
    // when every one is blocked does the software renderer take over. A
    // backend asked for by hand wins over all of this (interfacebackend.h).
    struct UiStep {
        QString id;
        QSGRendererInterface::GraphicsApi api; // Unknown: Qt Quick's default
        QString name;
    };
    QList<UiStep> chain;
#if defined(Q_OS_WIN)
    chain = {{QStringLiteral("ui"), QSGRendererInterface::Unknown, QStringLiteral("Direct3D 11")},
             {QStringLiteral("ui-d3d12"), QSGRendererInterface::Direct3D12, QStringLiteral("Direct3D 12")},
             {QStringLiteral("ui-vulkan"), QSGRendererInterface::Vulkan, QStringLiteral("Vulkan")},
#if QT_CONFIG(opengl)
             {QStringLiteral("ui-opengl"), QSGRendererInterface::OpenGL, QStringLiteral("OpenGL")},
#endif
    };
    // The Radeon Vega chips in Ryzen 2000G-5000G hang on Direct3D 11 and run
    // Vulkan: start them there rather than finding out by hanging twice.
    if (gpuinfo::vulkanBeforeDirect3D11())
        chain.move(2, 0);
#elif defined(Q_OS_MACOS)
    chain = {{QStringLiteral("ui"), QSGRendererInterface::Unknown, QStringLiteral("Metal")}};
#else
    chain = {{QStringLiteral("ui"), QSGRendererInterface::Unknown, QStringLiteral("OpenGL")},
             {QStringLiteral("ui-vulkan"), QSGRendererInterface::Vulkan, QStringLiteral("Vulkan")}};
#endif
    const bool backendByHand = !qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") || !qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND");
    if (backendByHand)
        chain.resize(1);
    QString uiApiName = QStringLiteral("Software");
    for (const UiStep &step : std::as_const(chain)) {
        if (gpuOff)
            break;
        QString why;
        if (!gpuguard::begin(step.id, &why)) {
            if (uiGpuProblem.isEmpty())
                uiGpuProblem = why;
            continue;
        }
        if (step.api == QSGRendererInterface::Vulkan) {
#ifdef A1EDIT_VULKAN_PROBE
            // Qt Quick makes its own instance; this asks whether the loader
            // has a real device. With none, or only lavapipe, the instance
            // is still created, and the window then failed twice more.
            bool real = false;
            if (QVulkanInstance vulkan; vulkan.create()) {
                QVulkanFunctions *f = vulkan.functions();
                uint32_t count = 0;
                f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, nullptr);
                QVarLengthArray<VkPhysicalDevice, 4> devices(count);
                if (count > 0 && f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, devices.data()) >= 0) {
                    for (uint32_t i = 0; i < count; ++i) {
                        VkPhysicalDeviceProperties properties;
                        f->vkGetPhysicalDeviceProperties(devices[i], &properties);
                        if (gpuguard::mode() == gpuguard::Mode::On
                            || !gpuguard::isUnfitDevice(QString::fromUtf8(properties.deviceName),
                                                        properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU))
                            real = true;
                    }
                }
                vulkan.destroy();
            }
            if (!real) {
                gpuguard::end(step.id);
                continue;
            }
#else
            gpuguard::end(step.id);
            continue;
#endif
        }
        if (step.api != QSGRendererInterface::Unknown) {
            // Empty when no step failed: a Vega that starts on Vulkan by rule.
            qWarning().noquote() << "Drawing with" << step.name << "rather than the default:"
                                 << (uiGpuProblem.isEmpty() ? QStringLiteral("this GPU hangs on Direct3D 11") : uiGpuProblem);
            QQuickWindow::setGraphicsApi(step.api);
        }
        uiStep = step.id;
        uiApiName = step.name;
        softwareUi = false;
        break;
    }
    if (softwareUi) {
        if (!uiGpuProblem.isEmpty())
            qWarning("Drawing without the GPU: %s", qPrintable(uiGpuProblem));
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }
    // What the last start's backend was called, for the notice.
    QString restartNote;
    if (!restartedFrom.isEmpty()) {
        QString hung = restartedFrom;
        for (const UiStep &step : std::as_const(chain))
            if (step.id == restartedFrom)
                hung = step.name;
        restartNote = softwareUi ? QObject::tr("Drawing without the GPU because %1 stopped responding.").arg(hung)
                                 : QObject::tr("Drawing with %1 because %2 stopped responding.").arg(uiApiName, hung);
    }

    // The GPU's pipelines kept on disk between runs: the transition shader's
    // pipeline took 14.5 s to compile on every launch on NVIDIA's Vulkan
    // driver, the window frozen meanwhile ("not responding"). With the
    // cache, only the first launch after an install or a driver update pays.
    // One file per backend and set of drivers: a shared one was overwritten
    // by every switch of backend or GPU, and the next start paid again.
    bool coldGpuStart = false;
    if (!softwareUi && qEnvironmentVariableIsEmpty("QSG_RHI_PIPELINE_CACHE_SAVE")
        && qEnvironmentVariableIsEmpty("QSG_RHI_PIPELINE_CACHE_LOAD")) {
        const QString folder = apppaths::writable(QStandardPaths::CacheLocation);
        QDir().mkpath(folder);
        QFile::remove(folder + "/pipelines.qtcache"); // the shared file of earlier versions
        const QByteArray machine = QCryptographicHash::hash(gpuinfo::signature().toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
        const QByteArray file = QFile::encodeName(folder + "/pipelines-" + uiStep + "-" + QString::fromLatin1(machine) + ".qtcache");
        // No file yet: the driver compiles everything this start.
        coldGpuStart = !QFileInfo::exists(QFile::decodeName(file));
        qputenv("QSG_RHI_PIPELINE_CACHE_SAVE", file);
        qputenv("QSG_RHI_PIPELINE_CACHE_LOAD", file);
    }

    // Matches the window to a1edit.desktop, so the compositor and the
    // launcher pick up the installed icon. Flatpak renames the desktop file
    // to the app id (io.github.panelab.a1edit), which it puts in FLATPAK_ID.
    app.setDesktopFileName(qEnvironmentVariable("FLATPAK_ID", QStringLiteral("a1edit")));
    app.setWindowIcon(QIcon::fromTheme("a1edit", QIcon(":/icon.svg")));
    // Basic controls, styled by A1Edit's own components, and native text
    // rendering: hinted glyphs stay sharp at small sizes, where Qt Quick's
    // default distance-field text looks soft.
    QQuickStyle::setStyle("Basic");
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    // The interface's font (interfacefont.h): SF Pro on macOS, the bundled
    // Inter on Windows and Linux, or the one chosen in Preferences, which
    // sets it once they are read, below.
    QFont interfaceBase = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    interfaceBase.setPixelSize(11);
#if defined(Q_OS_WIN)
    // DirectWrite: full hinting means GDI-classic rendering, which widens
    // and unevens the spacing at 11px (Explorer and Edge stopped drawing
    // that way). Vertical hinting is ClearType natural: stems and the
    // x-height snap to the pixel grid, letters keep their designed widths.
    interfaceBase.setHintingPreference(QFont::PreferVerticalHinting);
#endif
    // macOS: Core Text ignores hinting and draws as every native app does.
    // Linux: fontconfig's hinting, as the rest of the desktop draws with;
    // full hinting forced on top of it snaps glyphs and spaces them unevenly.
    InterfaceFont interfaceFont(interfaceBase, [interfaceBase] {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        return interfaceBase.family();
#else
        // The desktop's interface font when it says which. The family
        // fontconfig really draws with: where Noto Sans isn't installed it
        // substitutes one (DejaVu Sans), and Canvas text, which only takes
        // installed families, warned on every font it set.
        return QFontInfo(QFont(desktopInterfaceFont())).family();
#endif
    });

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    DesktopAccess desktopAccess;
    PointerScrub pointerScrub;
    SrtStream srtStream;

    // Made here so the application owns it (parallel.h).
    backgroundPool();
    ioPool();
    processPool();
    Settings prefs;
    interfaceFont.choose(prefs.get("appearanceFont").toString());
    QObject::connect(&prefs, &Settings::changed, &interfaceFont, [&](const QString &key) {
        if (key == QLatin1String("appearanceFont"))
            interfaceFont.choose(prefs.get(key).toString());
    });
    // Before any window: the interface draws in software where the only
    // "GPU" is a CPU rasterizer (interfacebackend.h), or where the crash
    // guard above already ruled the GPU out; probing that GPU again could
    // take A1Edit down with it.
    // Preferences > Graphics > GPU, on a machine with two: before any
    // device is made, the interface's and the export's alike.
    if (const QString wanted = prefs.get("graphicsAdapter").toString(); !wanted.isEmpty() && !softwareUi) {
        const QString name = gpuinfo::prefer(wanted);
        if (name.isEmpty()) {
            qWarning().noquote() << "The GPU chosen in Preferences (" + wanted + ") isn't in this computer; the system picks";
        } else {
            qInfo().noquote() << "GPU chosen in Preferences:" << name;
#ifdef A1EDIT_VULKAN_PROBE
            // Vulkan's index for it, should the window or the export draw
            // with Vulkan.
            if (qEnvironmentVariableIsEmpty("QT_VK_PHYSICAL_DEVICE_INDEX") && uiStep == QLatin1String("ui-vulkan")) {
                if (QVulkanInstance vulkan; vulkan.create()) {
                    QVulkanFunctions *f = vulkan.functions();
                    uint32_t count = 0;
                    f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, nullptr);
                    QVarLengthArray<VkPhysicalDevice, 4> devices(count);
                    if (count > 0 && f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, devices.data()) >= 0) {
                        for (uint32_t i = 0; i < count; ++i) {
                            VkPhysicalDeviceProperties properties;
                            f->vkGetPhysicalDeviceProperties(devices[i], &properties);
                            if (QStringLiteral("%1:%2").arg(properties.vendorID, 4, 16, QLatin1Char('0')).arg(properties.deviceID, 4, 16, QLatin1Char('0')) == wanted) {
                                qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", QByteArray::number(int(i)));
                                break;
                            }
                        }
                    }
                    vulkan.destroy();
                }
            }
#endif
        }
    }
    interfacebackend::choose(softwareUi ? QStringLiteral("software") : prefs.get("graphicsInterfaceRenderer").toString(),
                             uiStep == QLatin1String("ui-vulkan"));
    qInfo().noquote() << "Interface renderer:" << (interfacebackend::software() ? QStringLiteral("software") : uiApiName)
                      << "(crash guard:" << (softwareUi ? "GPU ruled out)" : "GPU allowed)");
    Settings::setSystemFact("interface", interfacebackend::software() ? QStringLiteral("Software") : uiApiName);
    if (const QStringList blocked = gpuguard::blockedSteps(); !blocked.isEmpty())
        qInfo().noquote() << "GPU steps turned off:" << blocked.join(QStringLiteral("; "));
    // Preferences > General > Language picks the catalog over Omarchy's.
    translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    QObject::connect(&prefs, &Settings::changed, &translator, [&](const QString &key) {
        if (key == "generalLanguage")
            translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    });
    Keymap keymap;
    ProxyManager proxies;
    Compositor::setCacheDirectory(prefs.cacheDirectory());
    MediaPool pool;
    Timeline timeline(&pool);
    Project project(&pool, &timeline);
    Player program;
    program.setAllowPastEnd(true);
    Player source;
    Exporter exporter;
    SequencePresets sequencePresets;
    // Voice-over takes land on their track at the frame recording began.
    VoiceOver voiceOver;
    Klipy klipy; // the GIF search window's KLIPY client
    Openverse openverse; // the Stock Audio and Stock Images panels
    QObject::connect(&voiceOver, &VoiceOver::recorded, &app, [&](const QString &path, int track, qint64 frame) {
        // A line recorded line by line: the next one is already recording.
        if (!voiceOver.recording())
            program.pause();
        // Probed on a worker: the stop doesn't wait for it; the take lands
        // on its track once it's in the pool.
        pool.addLater(path, 0, [&timeline, path, frame, track](bool ok) {
            if (ok)
                timeline.placeMedia(path, frame, track, false);
        });
    });
    // Merge Clips for the Voice sequence (and any audio clips).
    VoiceSession voiceSession(&timeline, &pool);
    // Punch-in takes cover exactly In to Out; the preroll and postroll they
    // also recorded stay in the file as handles.
    QObject::connect(&voiceOver, &VoiceOver::punchRecorded, &app,
                     [&](const QString &path, int track, qint64 frame, qint64 in, qint64 out, double seconds) {
                         program.pause();
                         timeline.placePunchIn(path, track, frame, in, out, seconds);
                     });
    // The encoder warm-up runs from the Exporter itself (presetsChanged).
#ifdef A1EDIT_PORTAL
    PortalFilePicker portalPicker;
    FilePicker *picker = &portalPicker;
#elif defined(Q_OS_MACOS)
    // The panels straight from AppKit (macfilepicker.h), on a real screen
    // only (off-screen test runs keep Qt's dialogs). A1EDIT_BENCH_QT keeps
    // Qt's for the open-time measurement's "before".
    MacFilePicker macPicker;
    FilePicker *picker = QGuiApplication::platformName() == QLatin1String("cocoa") && qEnvironmentVariableIsEmpty("A1EDIT_BENCH_QT")
                             ? static_cast<FilePicker *>(&macPicker) : nullptr;
#else
    FilePicker *picker = nullptr;
#endif
    Session session(&pool, &timeline, &program, &source);
    PresetLibrary library(&timeline);
    Collab collab(&project, &timeline, &pool, &prefs);
    ClipOps clipOps(&timeline, &pool);
    MotionTools motionTools(&timeline);
    ScreenTools screenTools(&timeline);
    Recorder screenRecorder(&timeline, &pool);

    AudioAutoTagger autoTagger(&timeline);
    QObject::connect(&project, &Project::pathChanged, &autoTagger, &AudioAutoTagger::reset);

    // Preferences that reach into the engine.
    auto applyAudio = [&] {
        AudioOutputOptions audio;
        audio.deviceClass = prefs.get("audioClass").toString();
        audio.deviceId = prefs.get("audioDevice").toByteArray();
        audio.bufferMs = prefs.get("audioBufferMs").toInt();
        // A hard disk under the media makes every read late by a seek: the
        // longer buffer there whatever the preference says.
        audio.extendBuffer = prefs.get("audioExtendBuffer").toBool() || Settings::rotationalMedia();
        audio.sampleRate = prefs.get("audioSampleRate").toInt();
        // Attempt to force hardware to document sample rate: the active
        // sequence's audio rate rather than the one picked above.
        if (prefs.get("audioForceDocumentRate").toBool() && timeline.state().settings.audioRate > 0)
            audio.sampleRate = timeline.state().settings.audioRate;
        audio.channels = prefs.get("audioOutputChannels").toInt();
        audio.mapLeft = prefs.get("audioMapLeft").toInt();
        audio.mapRight = prefs.get("audioMapRight").toInt();
        for (int i = 0; i < 6; ++i)
            audio.extraMap[i] = prefs.get(QStringLiteral("audioMap%1").arg(i + 3)).toInt();
        audio.deviceClock = prefs.get("audioClock").toString() == "device";
        audio.shuttlePitch = prefs.get("audioShuttlePitch").toBool();
        program.setAudioOutput(audio);
        // Sum multichannel outputs to mono: only the Source Monitor, and
        // only for media with more than two channels.
        const MediaInfo *sourceInfo = session.sourcePath().isEmpty() ? nullptr : pool.info(session.sourcePath());
        audio.monoSum = prefs.get("audioSourceMono").toBool() && sourceInfo && sourceInfo->channels > 2;
        source.setAudioOutput(audio);
    };
    // Memory gate: set while A1Edit is over the RAM Preferences > Memory
    // gives it (or the system is nearly out); everything then keeps less.
    bool memoryPressure = false;
    // The preference keys applyPrefs reads, recorded as it runs: only a
    // change of one of those applies them again (recentImports or the
    // workspace layout, written on every import and tab switch, don't).
    QSet<QString> enginePrefKeys;
    auto applyPrefsNow = [&] {
        RenderOptions options;
        options.hardwareDecode = prefs.get("graphicsHardwareDecode").toBool();
        // Set to Frame Size fits through each placed clip's Motion > Scale,
        // so only Scale to Frame Size fits in the renderer.
        options.fitToFrame = prefs.get("mediaScaling").toString() == "fit";
        // Memory > Optimize rendering for Memory: fewer open decoders and
        // less read-ahead than the numbers below ask for.
        const bool lean = prefs.get("memoryOptimize").toString() == "memory" || memoryPressure;
        // RAM left after Preferences > Memory reserves some for other
        // programs bounds the decoders kept open (about 0.4 GB each at 4K).
        const double ramGb = prefs.availableRamGb();
        options.maxDecoders = qBound(2, prefs.get("memoryMaxDecoders").toInt(), lean ? 4 : qMax(2, int(ramGb / 0.4)));
        // The scrub caches take up to 4% of allowed RAM (capped at 768 MB in
        // VideoDecoder), half as much under pressure.
        Settings::setMemoryState(prefs.availableRamGb(), memoryPressure);
        VideoDecoder::setScrubBudget(qint64(ramGb * (memoryPressure ? 0.02 : 0.04) * 1024.0) << 20);
        options.useProxies = program.useProxies();
        RenderOptions programOptions = options;
        programOptions.usePreviews = true;
        programOptions.backgroundJobs = true;
        program.setRenderOptions(programOptions);
        RenderOptions sourceOptions = options;
        sourceOptions.useProxies = source.useProxies();
        sourceOptions.backgroundJobs = true;
        source.setRenderOptions(sourceOptions);
        exporter.setRenderOptions(options);
        exporter.setPreferGpu(prefs.get("graphicsExportGpu").toBool());
        applyAudio();
        autoTagger.setEnabled(prefs.get("audioAutoTag").toBool());
        AudioPreviews::instance()->setEnabled(prefs.get("audioRenderWithVideo").toBool());
        autoTagger.setOverride(prefs.get("audioOverrideTags").toBool());
        AudioDecoder::setMixdown(prefs.get("audioMixdown").toString());
        voiceOver.setInputDevice(prefs.get("audioInputDevice").toByteArray());
        voiceOver.setMonitorInput(!prefs.get("audioMuteInputRecording").toBool());
        voiceOver.setInputChannel(prefs.get("voiceOverInputChannel").toInt());
        voiceOver.setTakeName(prefs.get("voiceOverName").toString());
        voiceOver.setInputGain(prefs.get("voiceOverGain").toDouble());
        voiceOver.setLatencyMs(prefs.get("voiceOverLatencyMs").toInt());
        timeline.setAutomationThinning(prefs.get("audioThinLinear").toBool(),
                                       prefs.get("audioThinInterval").toBool() ? prefs.get("audioThinIntervalMs").toInt() : 0);
        // Read-ahead gets an eighth of the RAM allowed (a sixteenth when lean).
        program.setPrefetch(lean ? qMin(2, prefs.get("memoryPrefetchFrames").toInt()) : prefs.get("memoryPrefetchFrames").toInt(),
                            ramGb / (lean ? 16 : 8));
        source.setPrefetch(lean ? 2 : 6, ramGb / 16);
        program.setScrubAudio(prefs.get("audioScrub").toBool());
        source.setScrubAudio(prefs.get("audioScrub").toBool());
        project.setAutosaveInterval(prefs.get("autosaveRecoverySeconds").toInt());
        project.setVersions(prefs.get("autosaveEnabled").toBool(), prefs.get("autosaveMinutes").toInt(),
                            prefs.get("autosaveMaxVersions").toInt());
        pool.setProperty("importFolders", prefs.get("mediaImportFolders").toBool());
        pool.setProperty("importImageSequence", prefs.get("mediaImportImageSequence").toBool());
        pool.setProperty("cardFolder", prefs.cacheDirectory() + "/Card Clips");
        proxies.setHeight(prefs.get("mediaProxyHeight").toInt());
        proxies.setCodec(prefs.get("mediaProxyCodec").toString());
        proxies.setWatermark(prefs.get("mediaProxyWatermark").toBool());
        Compositor::setCacheDirectory(prefs.cacheDirectory());
        // Thumbnails kept: the Memory number, within what RAM allows (about
        // 40 KB each).
        ThumbnailProvider::setCacheLimit(memoryPressure ? 200 : qMin(prefs.get("memoryThumbnailCache").toInt(), int(ramGb * 4000)));
        // Waveforms: threads, and where their .pek files go (Media Cache).
        const QString database = prefs.get("mediaCacheDatabase").toString();
        conform::setOptions(prefs.get("mediaCacheNextToMedia").toBool(), prefs.cacheDirectory());
        conform::setMultithreaded(prefs.get("audioMultithreadWaveforms").toBool());
        WaveformStore::instance()->setOptions(prefs.get("audioMultithreadWaveforms").toBool(), prefs.get("mediaCacheNextToMedia").toBool(),
                                              database.isEmpty() ? prefs.cacheDirectory() : database);
        // Still images: Timeline > Still Image Default Duration, in seconds or frames.
        const double still = prefs.get("timelineStillSeconds").toDouble();
        pool.setProperty("stillSeconds", prefs.get("timelineStillUnit").toString() == "frames" ? still / qMax(1.0, timeline.fps()) : still);
        MediaInfo::setIndeterminateRate(std::llround(prefs.get("mediaIndeterminateFps").toDouble() * 1000), 1000);
        project.setBackupFolder(prefs.get("autosaveBackup").toBool() ? prefs.get("autosaveBackupFolder").toString() : QString());
    };
    auto applyPrefs = [&] { prefs.recordReads(&enginePrefKeys, applyPrefsNow); };
    applyPrefs();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (enginePrefKeys.contains(key))
            applyPrefs();
    });
    QObject::connect(&session, &Session::sourceChanged, &app, applyAudio);
    // How ripple edits treat sync-locked tracks and markers (Trim
    // preferences, Markers > Ripple Sequence Markers).
    auto applyEditPrefs = [&] {
        TimelineState::EditOptions &edits = TimelineState::editOptions();
        edits.rippleMarkers = prefs.get("markersRipple").toBool();
        edits.shiftOverlapping = prefs.get("trimShiftOverlapping").toBool();
        edits.addEdits = prefs.get("trimAddEdits").toBool();
        edits.videoTransition = prefs.get("transitionVideoDefault").toString();
        edits.audioTransition = prefs.get("transitionAudioDefault").toString();
        EditPrefs timelinePrefs;
        timelinePrefs.restoreOpen = prefs.get("timelineRestoreSequences").toBool();
        timelinePrefs.mismatchWarning = prefs.get("timelineMismatchWarning").toBool();
        timelinePrefs.autoTracks = prefs.get("timelineAutoTracks").toBool();
        timelinePrefs.monoAsStereo = prefs.get("timelineMonoMedia").toString() == "stereo";
        timelinePrefs.stereoAsMono = prefs.get("timelineStereoMedia").toString() == "mono";
        timelinePrefs.surroundAsMono = prefs.get("timeline51Media").toString() == "mono";
        timelinePrefs.multiAsMono = prefs.get("timelineMultiMonoMedia").toString() == "mono";
        timelinePrefs.multiAsStereo = prefs.get("timelineMultiMonoMedia").toString() == "stereo";
        timelinePrefs.setToFrame = prefs.get("mediaScaling").toString() == "set";
        timeline.setEditPrefs(timelinePrefs);
        program.setReturnToStart(prefs.get("timelineReturnToStart").toBool());
        // Playback > Transmit offset: the external display's own delay, added
        // to the Program picture's wait while Transmit is on (the monitor
        // and the display share one picture).
        const bool transmitting = prefs.get("playbackTransmit").toBool() && prefs.get("transmitVideo").toBool();
        for (Player *player : {&program, &source}) {
            player->setAudioOffset(prefs.get("playbackAudioOffsetMs").toInt()
                                   + (transmitting && player == &program ? prefs.get("transmitOffsetMs").toInt() : 0));
            player->setBackgroundVideo(prefs.get("playbackBackgroundVideo").toBool());
        }
        project.setAutosaveProject(prefs.get("autosaveSaveProject").toBool());
        project.setAutoRelink(prefs.get("mediaAutoRelink").toBool());
        ff::setProresHardware(prefs.get("mediaProresHardware").toBool());
        session.setUseMediaTimecode(prefs.get("mediaTimecode").toString() == "source");
        pool.setGrowingRefresh(prefs.get("mediaGrowingRefresh").toBool(), prefs.get("mediaGrowingSeconds").toInt());
        effects::GraphicsOptions graphics;
        auto join = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "miter" ? 0 : v == "bevel" ? 2 : 1; };
        auto cap = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "butt" ? 0 : v == "square" ? 2 : 1; };
        graphics.ligatures = prefs.get("graphicsLigatures").toBool();
        graphics.hindiDigits = prefs.get("graphicsHindiDigits").toBool();
        graphics.smartQuotes = prefs.get("graphicsSmartQuotes").toBool();
        graphics.rightToLeft = prefs.get("graphicsDirection").toString() == "rtl";
        graphics.textJoin = join("graphicsTextJoin");
        graphics.miterLimit = qBound(1.0, prefs.get("graphicsMiterLimit").toDouble(), 100.0);
        graphics.textCap = cap("graphicsTextCap");
        graphics.backgroundPerLine = prefs.get("graphicsBackgroundFill").toString() == "perLine";
        graphics.shapeJoin = join("graphicsShapeJoin");
        graphics.shapeCap = cap("graphicsShapeCap");
        // New text in the chosen font, or, where that isn't installed
        // ("Noto Sans", the default, isn't on a stock Mac), the platform's
        // own: the Font list showed the first family it had instead.
        graphics.defaultFont = prefs.get("graphicsDefaultFont").toString();
        // Asked once the window is up: the question makes Qt list every
        // installed font, seconds with a cold font cache or a hard disk
        // full of fonts, and nothing needs the answer before the first
        // text layer is made.
        if (g_fontsReady && !QFontDatabase::hasFamily(graphics.defaultFont)) {
#if defined(Q_OS_MACOS)
            graphics.defaultFont = QStringLiteral("Helvetica Neue");
#elif defined(Q_OS_WIN)
            graphics.defaultFont = QStringLiteral("Segoe UI");
#else
            graphics.defaultFont = QStringLiteral("Noto Sans");
#endif
        }
        graphics.missingFont = prefs.get("graphicsMissingFont").toString();
        graphics.emojiFont = prefs.get("graphicsEmojiFont").toString();
        graphics.captionFont = prefs.get("graphicsCaptionFont").toString();
        effects::setGraphicsOptions(graphics);
    };
    prefs.watch(&app, applyEditPrefs);
    // Ingest Settings: copy or transcode each import into the destination
    // and relink to it; proxies through the ProxyManager.
    Ingest ingest;
    QObject::connect(&ingest, &Ingest::message, &project, &Project::message);
    QObject::connect(&ingest, &Ingest::ingested, &app, [&](const QString &from, const QString &to) {
        if (from != to)
            project.relinkFile(from, to);
        if (project.settings().value("ingestMode").toString() == "copyProxy" && project.settings().value("ingestEnabled").toBool())
            proxies.create({to});
    });
    // Media: XMP IDs and the captions files bring, on import; clip markers
    // to XMP sidecars as they change; captions under placed clips.
    MediaMetaService mediaMeta;
    QObject::connect(&pool, &MediaPool::imported, &mediaMeta, [&](const QStringList &paths) {
        mediaMeta.imported(paths, prefs.get("mediaWriteXmpId").toBool(), prefs.get("mediaIncludeCaptions").toBool());
    });
    QObject::connect(&mediaMeta, &MediaMetaService::captionsFound, &project, [&](const QString &path, int count) {
        emit project.message(QObject::tr("%1 has %n caption(s); they come along when it's edited into a sequence.", "", count)
                                 .arg(QFileInfo(path).fileName()));
    });
    Timeline::captionSource() = [&](const QString &path) {
        return prefs.get("mediaIncludeCaptions").toBool() ? mediaMeta.captions(path) : QString();
    };
    // Preferences > Graphics: Always import embedded CEA-708 closed captions
    // with wide aspect: closed captions come in as 708 (42 characters a row).
    Timeline::captionKindSource() = [&](const QString &path) {
        if (!mediaMeta.closedCaptions(path))
            return QString();
        return prefs.get("captions708Wide").toBool() ? QStringLiteral("cea708") : QStringLiteral("cea608");
    };
    QTimer markerSync;
    markerSync.setSingleShot(true);
    markerSync.setInterval(1500);
    QObject::connect(&markerSync, &QTimer::timeout, &mediaMeta, [&] {
        if (!prefs.get("mediaWriteMarkersXmp").toBool())
            return;
        const TimelineState &state = timeline.state();
        const double fps = qMax(1.0, state.fps());
        // Nothing to do unless some clip's markers changed since the last
        // pass: each clip's marker list is shared data, so a cheap key.
        QVector<const void *> fingerprint;
        for (const Clip &clip : state.clips)
            if (!clip.markers.isEmpty())
                fingerprint.append(clip.markers.constData());
        static QVector<const void *> lastFingerprint;
        static double lastFps = 0;
        static bool synced = false;
        if (synced && fingerprint == lastFingerprint && fps == lastFps)
            return;
        lastFingerprint = fingerprint;
        lastFps = fps;
        synced = true;
        QHash<QString, QVector<mediameta::XmpMarker>> byFile;
        QHash<QString, QSet<QPair<qint64, QString>>> seen; // (ms, name) per file
        for (const Clip &clip : state.clips) {
            if (clip.markers.isEmpty() || clip.path.isEmpty() || clip.path.contains("://"))
                continue;
            auto &list = byFile[clip.path];
            auto &taken = seen[clip.path];
            for (const Marker &m : clip.markers) {
                const mediameta::XmpMarker x{m.frame / fps, m.duration / fps, m.name, m.comment};
                const QPair<qint64, QString> key{std::llround(x.startSeconds * 1000), x.name};
                if (!taken.contains(key)) {
                    taken.insert(key);
                    list.append(x);
                }
            }
        }
        for (auto &list : byFile)
            std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.startSeconds < b.startSeconds; });
        mediaMeta.syncMarkers(byFile);
    });
    QObject::connect(&timeline, &Timeline::stateChanged, &markerSync, [&] { markerSync.start(); });

    // Media Analysis & Transcription: whisper on this computer.
    Transcriber transcriber(&timeline);
    QObject::connect(&transcriber, &Transcriber::message, &project, &Project::message);
    auto applyTranscription = [&] {
        Transcriber::Options o;
        o.command = prefs.get("transcribeCommand").toString();
        o.model = prefs.get("transcribeModel").toString();
        o.language = prefs.get("transcribeLanguage").toString();
        o.autoLanguage = prefs.get("transcribeAutoLanguage").toBool();
        o.speakers = prefs.get("transcribeSpeakers").toString() == "auto";
        o.cache = prefs.get("analysisCache").toString();
        o.cacheFolder = Compositor::cacheDirectoryPath();
        // The project's custom vocabulary goes to whisper as its prompt.
        o.vocabulary = project.settings().value("transcriptVocabulary").toString();
        o.skipSilence = prefs.get("transcribeSkipSilence").toBool();
        transcriber.setOptions(o);
    };
    applyTranscription();
    QObject::connect(&project, &Project::settingsChanged, &transcriber, applyTranscription);
    // Camera RAW SDK folders (Preferences > Media).
    auto applyRawSdks = [&] {
        rawsdk::setLibraryPath(rawsdk::Braw, prefs.get("brawSdkPath").toString());
        rawsdk::setLibraryPath(rawsdk::R3d, prefs.get("r3dSdkPath").toString());
    };
    applyRawSdks();
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key == "brawSdkPath" || key == "r3dSdkPath")
            applyRawSdks();
    });
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key.startsWith("transcribe") || key == "analysisCache" || key == "mediaCacheLocation")
            applyTranscription();
    });
    // Automatically transcribe: every import, or what the sequence uses.
    const auto applyAutoTranscribe = [&] {
        transcriber.setAutoScope(prefs.get("transcribeAuto").toBool() ? prefs.get("transcribeScope").toString() : QString());
    };
    applyAutoTranscribe();
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key == "transcribeAuto" || key == "transcribeScope")
            applyAutoTranscribe();
    });
    QObject::connect(&pool, &MediaPool::imported, &transcriber, &Transcriber::mediaImported);

    QObject::connect(&pool, &MediaPool::imported, &app, [&](const QStringList &paths) {
        const QVariantMap ps = project.settings();
        if (!ps.value("ingestEnabled").toBool())
            return;
        const QString mode = ps.value("ingestMode").toString();
        if (mode == "proxy") {
            proxies.create(paths);
            return;
        }
        ingest.add(paths, mode == "transcode" ? "transcode" : "copy", project.scratchFolder("ingest"), ps.value("ingestPreset").toString());
    });

    // Playback: queued exports wait while the monitors play.
    auto pauseQueue = [&] {
        // Thumbnails and peaks hold off too, on machines with few cores.
        setPlaybackActive(program.playing() || source.playing());
        exporter.setQueuePaused(prefs.get("playbackPauseQueue").toBool() && (program.playing() || source.playing()));
    };
    // Auto resolution found decoding, not drawing, to be what's slow: said
    // once, with what helps.
    for (Player *player : {&program, &source})
        QObject::connect(player, &Player::decodingTooSlow, &project, [&project] {
            static bool said = false;
            if (said)
                return;
            said = true;
            emit project.message(QObject::tr("This computer can't decode this media fast enough to play it smoothly. Clip > Create Proxies makes light copies to edit with."));
        });
    QObject::connect(&program, &Player::playingChanged, &app, pauseQueue);
    QObject::connect(&source, &Player::playingChanged, &app, pauseQueue);

    // Media > Enable proxies is the monitors' Toggle Proxies, both ways.
    auto applyProxies = [&] {
        const bool on = prefs.get("mediaEnableProxies").toBool();
        if (program.useProxies() != on)
            program.setUseProxies(on);
        if (source.useProxies() != on)
            source.setUseProxies(on);
    };
    applyProxies();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaEnableProxies")
            applyProxies();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.useProxies() != prefs.get("mediaEnableProxies").toBool())
            prefs.set("mediaEnableProxies", program.useProxies());
    });

    // Media Cache management runs at start, when its settings change and
    // every hour after.
    auto pruneCache = [&] { prefs.pruneCacheLater(); };
    // A minute in, not five seconds: the prune walks the whole cache folder
    // while thumbnails and probes are still filling the window.
    QTimer::singleShot(60'000, &app, pruneCache);
    QTimer cacheTimer;
    cacheTimer.setInterval(3'600'000);
    QObject::connect(&cacheTimer, &QTimer::timeout, &app, pruneCache);
    cacheTimer.start();
    // Typing a limit changes the preference on every keystroke: prune once
    // the typing stops.
    QTimer pruneSoon;
    pruneSoon.setSingleShot(true);
    pruneSoon.setInterval(1500);
    QObject::connect(&pruneSoon, &QTimer::timeout, &app, pruneCache);
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key.startsWith("mediaCache"))
            pruneSoon.start();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.renderOptions().useProxies != program.useProxies())
            applyPrefs();
    });
    QObject::connect(&project, &Project::opened, &prefs, &Settings::addRecent);
    QObject::connect(&pool, &MediaPool::grown, &app, [&](const QString &path, qint64 durationUs) {
        timeline.updateSourceLength(path, durationUs);
        session.sourceGrew(path, prefs.get("mediaGrowingResume").toBool());
    });
    // An opened project's media counts the same as an import's.
    QObject::connect(&project, &Project::openFinished, &app, [&] {
        const QStringList paths = pool.paths();
        if (!paths.isEmpty() && Settings::noteMediaDisk(paths.first()))
            applyAudio();
    });
    QObject::connect(&pool, &MediaPool::imported, &proxies, [&](const QStringList &paths) {
        if (!paths.isEmpty() && Settings::noteMediaDisk(paths.first()))
            applyAudio();
        if (prefs.get("mediaCreateProxies").toBool())
            proxies.create(paths);
        // Generate waveforms automatically during import: start each file's
        // peaks now rather than when a clip of it first shows.
        // Not from a hard disk: a folder import kept its heads busy for
        // minutes; there each file's peaks wait for a clip of it to show.
        if (prefs.get("audioWaveformsOnImport").toBool() && !(paths.isEmpty() ? false : Settings::isRotational(paths.first())))
            for (const QString &path : paths)
                if (const MediaInfo *info = pool.info(path); info && info->hasAudio)
                    WaveformStore::instance()->peaks(path);
    });

    quint64 lastProjectSerial = timeline.projectSerial();
    QPointer<QQmlApplicationEngine> qmlEngine;
    auto syncSequence = [&] {
        const quint64 serial = timeline.projectSerial();
        if (serial != lastProjectSerial) {
            lastProjectSerial = serial;
            program.releaseMedia();
            ProgramView::trimGpuMemory();
            if (qmlEngine)
                QMetaObject::invokeMethod(qmlEngine, [qmlEngine] {
                    if (qmlEngine)
                        qmlEngine->collectGarbage();
                }, Qt::QueuedConnection);
        }
        const SequenceSet scene = timeline.scene();
        // The monitors compile a transition shader's pipelines ahead of
        // playback only once a sequence has a transition it draws (#111).
        // Kept per sequence: only the ones an edit touched are looked through.
        static QHash<int, QPair<QVector<Clip>, int>> known;
        QHash<int, QPair<QVector<Clip>, int>> now;
        int families = 0;
        for (auto it = scene.sequences.cbegin(); it != scene.sequences.cend(); ++it) {
            const auto before = known.constFind(it.key());
            int mine = 0;
            if (before != known.constEnd() && before->first.isSharedWith(it->clips)) {
                mine = before->second;
            } else {
                auto note = [&](qint64 length, const QString &type, const QVariantMap &settings) {
                    if (length <= 0)
                        return;
                    const QString drawn = transitions::drawnType(type, settings);
                    if (transitions::twoSided(drawn))
                        if (const transitions::Info *info = transitions::find(drawn))
                            mine |= 1 << transitions::shaderFamily(info->kind);
                };
                for (const Clip &clip : it->clips) {
                    note(clip.transIn, clip.transInType, clip.transInSettings);
                    note(clip.transOut, clip.transOutType, clip.transOutSettings);
                    if (mine == 7)
                        break;
                }
            }
            now.insert(it.key(), {it->clips, mine});
            families |= mine;
        }
        known = now;
        GpuRenderer::setTransitionFamilies(families);
        program.setScene(scene);
        exporter.setScene(scene);
        PreviewCache::instance()->setScene(scene);
        SequenceThumbProvider::setScene(scene);
    };
    QObject::connect(&timeline, &Timeline::stateChanged, &program, syncSequence);
    syncSequence();
    // Source Settings changed how a file decodes: draw everything again.
    QObject::connect(&pool, &MediaPool::sourceSettingsChanged, &app, [&] {
        Compositor::flushFrames();
        syncSequence();
    });
    // Project Settings reach the engine: display format (with Preferences >
    // Media > Frame Count), the color pipeline, and where previews go.
    auto applyProjectSettings = [&] {
        const QVariantMap ps = project.settings();
        const QString count = prefs.get("mediaFrameCount").toString();
        timeline.setDisplayOptions(ps.value("videoDisplayFormat").toString(), count == "timecode" ? -1 : count == "1" ? 1 : 0,
                                   ps.value("audioDisplayFormat").toString());
        colorpipe::Options &color = colorpipe::options();
        const bool tetrahedral = ps.value("lutInterpolation").toString() != "trilinear";
        // The active sequence's overrides win over the project's (Graphics
        // White Override, Color Space Aware Effects "Same as Project").
        const SequenceSettings seq = SequenceSettings::fromMap(timeline.sequenceSettings());
        const float white = float(qBound(50.0, seq.effectiveGraphicsWhite(ps.value("hdrGraphicsWhite").toDouble()), 1000.0));
        const bool manageLog = ps.value("colorManageLogRaw").toBool();
        const bool passthrough = ps.value("colorManagementOff").toBool();
        const bool linearEffects = !passthrough && seq.effectiveAwareEffects(ps.value("colorSpaceAwareEffects").toBool());
        const bool colorChanged = color.tetrahedral != tetrahedral || std::abs(color.hdrWhite - white) > 0.01f
                                  || color.manageLog != manageLog || color.linearEffects != linearEffects
                                  || color.passthrough != passthrough;
        color.passthrough = passthrough;
        color.tetrahedral = tetrahedral;
        color.hdrWhite = white;
        color.manageLog = manageLog;
        color.linearEffects = linearEffects;
        if (colorChanged)
            Compositor::flushFrames();
        PreviewCache::instance()->setFolders(project.scratchFolder("videoPreviews"), project.scratchFolder("audioPreviews"));
        if (colorChanged)
            syncSequence();
    };
    QObject::connect(&project, &Project::settingsChanged, &app, applyProjectSettings);
    // Another sequence, or its settings changed: its color overrides apply.
    QObject::connect(&timeline, &Timeline::formatChanged, &app, applyProjectSettings);
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaFrameCount")
            applyProjectSettings();
        if (key == "audioForceDocumentRate")
            applyAudio();
    });
    // Only a change of the sequence's audio rate matters here, not each edit.
    int documentRate = timeline.state().settings.audioRate;
    QObject::connect(&timeline, &Timeline::stateChanged, &app, [&] {
        const int rate = timeline.state().settings.audioRate;
        if (rate == documentRate)
            return;
        documentRate = rate;
        if (prefs.get("audioForceDocumentRate").toBool())
            applyAudio();
    });

    applyProjectSettings();
    // A finished stabilize or Optical Flow render replaces what the monitors
    // drew; re-rendering the same scene picks it up.
    // These come in bursts (a batch of renders finishing, an analysis
    // reporting every few frames, an image edit's slider): one re-sync per
    // burst, a moment after it, rather than a whole re-sync each.
    QTimer syncSoon;
    syncSoon.setSingleShot(true);
    syncSoon.setInterval(40);
    QObject::connect(&syncSoon, &QTimer::timeout, &program, syncSequence);
    auto resync = [&syncSoon] {
        if (!syncSoon.isActive())
            syncSoon.start();
    };
    QObject::connect(MediaJobs::instance(), &MediaJobs::finished, &program, resync);
    // A Pixel Motion Blur removed or switched off stops its render; the scan
    // runs only while such a render is queued or running.
    QObject::connect(&timeline, &Timeline::stateChanged, &app, [&] {
        if (MediaJobs::instance()->hasOwned())
            MediaJobs::instance()->retainOwners(kPixelBlurOwner, pixelBlurOwners(timeline.scene()));
    });
    // So does a finished Smart Reframe analysis, which until then left the
    // clip centered.
    reframe::onAnalyzed([&program, resync] { QMetaObject::invokeMethod(&program, resync, Qt::QueuedConnection); });
    // Remove Background's analysis fills in the cut-out as it goes.
    bgremove::MatteTool matteTool(&timeline);
    QObject::connect(&matteTool, &bgremove::MatteTool::changed, &program, resync);
    // The optional AI models, and the Object Mask tool's live selection.
    // On the GPU unless that's switched off (sessions reopen on a change).
    aimodels::setUseGpu(prefs.get("aiUseGpu").toBool());
    QObject::connect(&prefs, &Settings::changed, &app, [&prefs](const QString &key) {
        if (key == "aiUseGpu")
            aimodels::setUseGpu(prefs.get("aiUseGpu").toBool());
    });
    aimodels::AiModels aiModels;
    // A model arriving: analyses that failed for want of it may run now.
    QObject::connect(&aiModels, &aimodels::AiModels::installed, &program, [resync] {
        bgremove::flush();
        resync();
    });
    ObjectPicker objectPicker(&timeline);
    QObject::connect(&objectPicker, &ObjectPicker::message, &timeline, &Timeline::message);
    imageedit::Editor imageEditor(&pool, &program);
    QObject::connect(&imageEditor, &imageedit::Editor::changed, &program, resync);

    qmlRegisterType<ProgramView>("A1Edit", 1, 0, "ProgramView");
    qmlRegisterType<ClipStrip>("A1Edit", 1, 0, "ClipStrip");
    qmlRegisterType<WaveformItem>("A1Edit", 1, 0, "Waveform");
    qmlRegisterType<SpectrogramItem>("A1Edit", 1, 0, "Spectrogram");
    qmlRegisterType<SampleViewItem>("A1Edit", 1, 0, "SampleView");
    qmlRegisterType<ScopeItem>("A1Edit", 1, 0, "Scope");
    qmlRegisterType<KeyedListModel>("A1Edit", 1, 0, "KeyedListModel");
    qmlRegisterType<SequenceIndexModel>("A1Edit", 1, 0, "SequenceIndexModel");
    qmlRegisterSingletonInstance("A1Edit", 1, 0, "ScopeSource", ScopeSource::instance());
    // The swatches' eyedropper, reading anywhere on screen (screencolor.h).
    qmlRegisterSingletonInstance("A1Edit", 1, 0, "ScreenColor", new ScreenColor(&app));
    qmlRegisterUncreatableType<Player>("A1Edit", 1, 0, "Player", "Players come from C++");
    qmlRegisterUncreatableType<FilePicker>("A1Edit", 1, 0, "FilePicker", "Pickers come from C++");

    // Window-level filters on each window, not on the application (see
    // windowfilters.h).
    auto *windowFilters = new WindowFilters(&app);
    windowFilters->add(new FocusGuard(&app));
    windowFilters->add(&keymap);
    // Key releases for the momentary tools (keywatch.h).
    auto *keyWatch = new KeyWatch(&app);
    windowFilters->add(keyWatch);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, keyWatch, [keyWatch](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive)
            keyWatch->releaseAll(); // let go while away: nothing stays held
    });
    // OpenFX plug-ins: scanned on a worker, not before the first frame.
    timeline.scanVideoPluginsLater();
    // Audio plug-ins in the folders added in Audio Plug-in Manager.
    timeline.scanAudioPluginsLater(prefs.get("audioPluginFolders").toStringList());
    // A mouse press to its release is one undo step (see gesturewatch.h).
    auto *gestureWatch = new GestureWatch(&timeline, &app);
    windowFilters->add(gestureWatch);
    // Auto-save versions wait for a quiet moment (no input, no playback).
    windowFilters->add(&project);
    project.setBusyCheck([&] { return program.playing() || source.playing(); });
    QQmlApplicationEngine engine;
    qmlEngine = &engine;
    // Network images and media the interface loads say they're A1Edit
    // (Openverse refuses generic clients).
    AppNetworkFactory networkFactory;
    engine.setNetworkAccessManagerFactory(&networkFactory);
    // Collect the script heap while idle after a drag (gesturewatch.h), not
    // when the next drag runs out of budget in its first frames. Skipped
    // while playing: a full collection would cost a frame or two there.
    gestureWatch->setAfterDrag([&] {
        if (!program.playing() && !source.playing())
            engine.collectGarbage();
    });
    engine.addImageProvider("thumb", new ThumbnailProvider);
    engine.addImageProvider("lookpreview", new LookPreviewProvider);
    engine.addImageProvider("icon", new IconProvider);
    engine.addImageProvider("seqthumb", new SequenceThumbProvider);
    engine.addImageProvider("srcfx", new SourceFxThumbProvider);
    engine.addImageProvider("fxpreview", new FxPreviewProvider);
    // ffmpeg's encoder list and the ProRes engine test, asked once in the
    // background now rather than blocking the first GUI caller.
    processPool()->start([] { ff::warmCapabilities(); });
    // The GPU's memory (nvidia-smi on Linux) for About and the compatibility
    // report, read once here rather than on the GUI thread when they ask.
    // Every adapter goes in the log: without it a user's a1edit.log can't
    // say why their machine fails.
    processPool()->start([] {
        const QList<gpuinfo::Adapter> adapters = gpuinfo::adapters();
        if (adapters.isEmpty())
            qInfo("GPU adapters: none reported");
        for (const gpuinfo::Adapter &adapter : adapters)
            qInfo().noquote() << "GPU adapter:" << adapter.describe();
    });
    // Preview folders left by instances that crashed (each has its own).
    QTimer::singleShot(60'000, &app, [] {
        backgroundPool()->start([] {
            becomeBackgroundThread();
            Exporter::sweepStalePreviewFolders();
        });
    });
    engine.addImageProvider("templthumb", new TemplateThumbProvider);
    engine.addImageProvider("stylethumb", new StyleThumbProvider);
    engine.addImageProvider("imageedit", new imageedit::PreviewProvider);
    engine.addImageProvider("audiotap", AudioTap::imageProvider());
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty("translator", &translator);
    context->setContextProperty("theme", &theme);
    context->setContextProperty("interfaceFont", &interfaceFont);
    interfaceFont.setRoots([&engine] { return engine.rootObjects(); });
    context->setContextProperty("desktopAccess", &desktopAccess);
    context->setContextProperty("pointerScrub", &pointerScrub);
    context->setContextProperty("srtStream", &srtStream);
    static TrimCursors trimCursors;
    // Appearance > Follow the desktop: its cursor size reaches the trim cursors.
    auto applyCursorSize = [&] {
        trimCursors.setCursorSize(prefs.get("appearanceFollowDesktop").toBool() ? desktopAccess.cursorSize() : 24);
    };
    prefs.watch(&app, applyCursorSize);
    QObject::connect(&desktopAccess, &DesktopAccess::changed, &app, applyCursorSize);
    context->setContextProperty("trimCursors", &trimCursors);
    static Updater updater(&prefs);
    context->setContextProperty("updater", &updater);
    context->setContextProperty("previews", PreviewCache::instance());
    context->setContextProperty("audioTap", AudioTap::instance());
    context->setContextProperty("voiceOver", &voiceOver);
    context->setContextProperty("voiceSession", &voiceSession);
    context->setContextProperty("klipy", &klipy);
    context->setContextProperty("openverse", &openverse);
    context->setContextProperty("keyWatch", keyWatch);
    context->setContextProperty("mediaPool", &pool);
    context->setContextProperty("timeline", &timeline);
    context->setContextProperty("autoTagger", &autoTagger);
    context->setContextProperty("project", &project);
    context->setContextProperty("program", &program);
    // Owned by the player, so it outlives the engine that reads it.
    context->setContextProperty("hdrOutput", new HdrOutput(&program, &program));
    context->setContextProperty("source", &source);
    context->setContextProperty("exporter", &exporter);
    WatchFolders watchFolders(&exporter);
    // The queue's end action; Shut Down is never kept between sessions.
    exporter.setAfterQueue(prefs.get("exportAfterQueue").toString());
    exporter.setAfterQueueFolder(prefs.get("exportAfterQueueFolder").toString());
    context->setContextProperty("watchFolders", &watchFolders);
    context->setContextProperty("sequencePresets", &sequencePresets);
    context->setContextProperty("picker", picker);
    context->setContextProperty("session", &session);
    context->setContextProperty("prefs", &prefs);
    context->setContextProperty("keymap", &keymap);
    context->setContextProperty("proxies", &proxies);
    context->setContextProperty("ingest", &ingest);
    context->setContextProperty("mediaMeta", &mediaMeta);
    context->setContextProperty("transcriber", &transcriber);
    // Text-based editing by word, and attach mode: agents drive this
    // window over a local socket through the command registry.
    TranscriptTools transcriptTools(&transcriber, &timeline, &project);
    context->setContextProperty("transcriptTools", &transcriptTools);
    agent::Context agentContext;
    agentContext.timeline = &timeline;
    agentContext.pool = &pool;
    agentContext.project = &project;
    agentContext.transcriber = &transcriber;
    agentContext.presets = &library;
    agentContext.player = &program;
    agentContext.objects = {{"timeline", &timeline},   {"mediaPool", &pool},         {"project", &project},
                            {"transcriber", &transcriber}, {"transcriptTools", &transcriptTools}, {"presets", &library},
                            {"program", &program},     {"clipOps", &clipOps},     {"voiceOver", &voiceOver},
                            {"matteTool", &matteTool}, {"motionTools", &motionTools}, {"screenTools", &screenTools}};
    AgentBridge agentBridge(agentContext);
    context->setContextProperty("agentBridge", &agentBridge);
    context->setContextProperty("mediaJobs", MediaJobs::instance());
    context->setContextProperty("library", &library);
    collab.expose(context);
    context->setContextProperty("clipOps", &clipOps);
    context->setContextProperty("motionTools", &motionTools);
    context->setContextProperty("screenTools", &screenTools);
    context->setContextProperty("screenRecorder", &screenRecorder);
    context->setContextProperty("matteTool", &matteTool);
    context->setContextProperty("aiModels", &aiModels);
    context->setContextProperty("objectPicker", &objectPicker);
    engine.addImageProvider("objectmask", new ObjectPickerImages(&objectPicker));
    formats::FormatTemplates formatTemplates(&timeline, &transcriptTools);
    context->setContextProperty("formatTemplates", &formatTemplates);
    context->setContextProperty("imageEditor", &imageEditor);
    context->setContextProperty("platformName", QGuiApplication::platformName());
    context->setContextProperty("softwareInterface", interfacebackend::software());
    context->setContextProperty("interfaceRasterizer", interfacebackend::rasterizer());
    // Why the interface fell back to drawing without the GPU (the crash
    // guard caught it failing), for the notice at startup; empty otherwise.
    context->setContextProperty("gpuFallbackReason", softwareUi && !gpuOff && restartNote.isEmpty() ? uiGpuProblem : QString());
    // After the watchdog restarted A1Edit on another backend: what happened,
    // in one line (the window just vanished and came back otherwise).
    context->setContextProperty("gpuRestartNote", restartNote);
    // A first start: the window comes up with a note while the driver
    // compiles the monitors' pipelines; off when one has drawn, and after
    // 30 s whatever happened (no monitor in the workspace).
    // On Linux Wayland, defer the monitor's first shader pipeline compile past
    // the first two frames so the window paints and answers compositor pings
    // immediately instead of triggering an "unresponsive" dialog (#109).
    if ((coldGpuStart || QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) && !interfacebackend::software()) {
        prefs.setGpuPreparing(true);
        ProgramView::setColdStart(true, [&prefs] { prefs.setGpuPreparing(false); });
        auto *giveUp = new QTimer(&prefs);
        giveUp->setInterval(30'000);
        QObject::connect(giveUp, &QTimer::timeout, &prefs, [&prefs, giveUp] {
            if (GpuRenderer::compiling()) {
                giveUp->setInterval(1000); // still at it: look again shortly
                return;
            }
            giveUp->stop();
            giveUp->deleteLater();
            prefs.setGpuPreparing(false);
            ProgramView::setColdStart(false);
        });
        giveUp->start();
    }
    context->setContextProperty("gpuBlockedSteps", gpuguard::blockedSteps());
    context->setContextProperty("qtVersion", QString::fromLatin1(qVersion()));
    // A scripted run (UI tests) skips the startup dialogs a person would answer.
    context->setContextProperty("scripted", !qEnvironmentVariableIsEmpty("A1EDIT_SCRIPT"));
    // A1EDIT_RUN="edit.selectAll,window.effectControls" runs registered
    // commands once the window is up, for scripted checks and demos.
    context->setContextProperty("startupCommands", qEnvironmentVariable("A1EDIT_RUN").split(',', Qt::SkipEmptyParts));
#ifdef Q_OS_UNIX
    // SIGTERM and SIGINT (kill, Ctrl+C, a logout, a test's timeout) quit
    // the event loop as a normal quit does, so the crash guard and the
    // session lock see a clean exit instead of a death.
    static int quitPipe[2] = {-1, -1};
    if (::pipe(quitPipe) == 0) {
        auto *quitNotifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(quitNotifier, &QSocketNotifier::activated, &app, [] { QCoreApplication::quit(); });
        struct sigaction quitAction = {};
        // A process stuck where the event loop can't run (a blocking call,
        // a hang) must still go: the first signal also sets a 5 s alarm,
        // whose default action ends the process, and a second signal ends
        // it at once, as SIGTERM did before.
        quitAction.sa_handler = [](int sig) {
            static volatile sig_atomic_t asked = 0;
            if (asked) {
                ::signal(sig, SIG_DFL);
                ::raise(sig);
                return;
            }
            asked = 1;
            ::alarm(5);
            const char byte = 1;
            [[maybe_unused]] auto n = ::write(quitPipe[1], &byte, 1);
        };
        sigemptyset(&quitAction.sa_mask);
        quitAction.sa_flags = SA_RESTART;
        sigaction(SIGTERM, &quitAction, nullptr);
        sigaction(SIGINT, &quitAction, nullptr);
    }
#endif
    engine.load(QUrl("qrc:/qml/Main.qml"));
    windowFilters->installOnAll();
    // Updates (packaged builds): Sparkle, WinSparkle or the AppImage's own
    // check start once the window is up; scripted runs never check.
    if (qEnvironmentVariableIsEmpty("A1EDIT_SCRIPT"))
        QTimer::singleShot(5000, &app, [] { updater.start(); });
#ifdef Q_OS_MACOS
    // A1EDIT_BENCH_IMPORT=<folder>: opens Import on that folder and reports
    // how long the panel took to show and how long the main thread was held
    // in the first five seconds (Qt's per-file filter runs there), then
    // quits. With A1EDIT_BENCH_QT=1 it measures Qt's FileDialog instead.
    if (const QString bench = qEnvironmentVariable("A1EDIT_BENCH_IMPORT"); !bench.isEmpty() && !engine.rootObjects().isEmpty()) {
        QObject *root = engine.rootObjects().first();
        QTimer::singleShot(2500, &app, [&prefs, root, bench] {
            prefs.set("lastImportFolder", bench);
            struct Probe { QElapsedTimer clock; qint64 last = 0, worst = 0, held = 0, visible = -1; };
            auto probe = std::make_shared<Probe>();
            auto *poll = new QTimer(qApp);
            poll->setTimerType(Qt::PreciseTimer);
            poll->setInterval(1);
            QObject::connect(poll, &QTimer::timeout, qApp, [probe, poll] {
                const qint64 now = probe->clock.elapsed();
                const qint64 gap = now - probe->last;
                if (gap > 5) {
                    probe->held += gap;
                    probe->worst = std::max(probe->worst, gap);
                }
                probe->last = now;
                if (probe->visible < 0 && macpanels::panelVisible())
                    probe->visible = now;
                if (now > 5000) {
                    poll->stop();
                    std::fprintf(stderr, "BENCH import panel: visible after %lld ms, main thread held %lld ms (longest %lld ms) in 5 s\n",
                                 probe->visible, probe->held, probe->worst);
                    macpanels::cancelPanels();
                    QTimer::singleShot(800, qApp, &QCoreApplication::quit);
                }
            });
            probe->clock.start();
            QMetaObject::invokeMethod(root, "openFiles", Q_ARG(QVariant, QStringLiteral("import")), Q_ARG(QVariant, QStringLiteral("Import")),
                                      Q_ARG(QVariant, true), Q_ARG(QVariant, QStringLiteral("Media")), Q_ARG(QVariant, root->property("mediaPatterns")));
            poll->start();
        });
    }
#endif
    if (engine.rootObjects().isEmpty()) {
        qCritical("The main window's QML didn't load; see the errors above.");
        gpuguard::end(uiStep);
        return 1;
    }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
        // What the log needs to tell a window that never appears from one
        // that appears somewhere out of sight.
        auto shown = std::make_shared<QMetaObject::Connection>();
        *shown = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [shown, window, sinceStart, &applyEditPrefs] {
            // Queued from the render thread: a second swap can be on its
            // way before this disconnects.
            if (!*shown)
                return;
            QObject::disconnect(*shown);
            *shown = QMetaObject::Connection();
            g_fontsReady = true;
            QTimer::singleShot(0, qApp, [&applyEditPrefs] { applyEditPrefs(); });
            // The GUI thread's own CPU time tells startup work apart from a
            // busy machine's waiting.
            const qint64 cpuMs = threadCpuMs();
            qInfo().noquote() << "First frame on screen" << (window->screen() ? window->screen()->name() : QString())
                              << window->geometry() << "graphics API" << int(window->rendererInterface()->graphicsApi())
                              << QString("after %1 ms (GUI thread CPU %2 ms)").arg(sinceStart.elapsed())
                                     .arg(cpuMs);
            // The adapter that draws, which on a laptop with two isn't
            // always the bigger one: the report and the VRAM budgets go by it.
            if (QRhi *rhi = window->rhi()) {
                const QRhiDriverInfo info = rhi->driverInfo();
                const QString name = QString::fromUtf8(info.deviceName);
                gpuinfo::setDrawing(quint32(info.vendorId), quint32(info.deviceId), name);
                qInfo().noquote() << "Drawing on" << name << QString("[%1:%2]").arg(info.vendorId, 4, 16, QLatin1Char('0')).arg(info.deviceId, 4, 16, QLatin1Char('0'))
                                  << "through" << rhi->backendName();
                Settings::setSystemFact("interface", QString::fromLatin1(rhi->backendName()));
                // Small graphics memory: the monitor renders at 1080p at
                // most. Asking the adapter list can take a moment, so not here.
                QThreadPool::globalInstance()->start([] {
                    const gpuinfo::Adapter gpu = gpuinfo::drawing();
                    const qint64 mb = gpu.usableMb();
                    const bool weakShared = gpu.integrated && gpu.vendorId != gpuinfo::kApple && Settings::installedRamGb() < 12;
                    if ((mb > 0 && mb <= 2048) || weakShared) {
                        Player::setPreviewLimit(1920);
                        qInfo().noquote() << "Monitor capped at 1080p outside High Quality:" << gpu.describe();
                    }
                });
            }
        }, Qt::QueuedConnection);
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app, [](QQuickWindow::SceneGraphError, const QString &message) {
            qCritical().noquote() << "Scene graph error:" << message;
        });
        QTimer::singleShot(15000, window, [window, shown] {
            if (*shown)
                qWarning().noquote() << "No frame on screen 15 s after start; window visible" << window->isVisible()
                                     << "geometry" << window->geometry();
        });
    }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()); window && !softwareUi) {
        // The first frame on screen clears the crash guard's mark.
        auto swapped = std::make_shared<QMetaObject::Connection>();
        auto framed = std::make_shared<bool>(false);
        // The mark stays until the window has kept responding for a while
        // after its first frame: on an AMD Vega iGPU (Ryzen 5700G) Direct3D
        // 11 drew the first frames, the startup dialog included, and then
        // the render thread stalled with the GUI thread waiting on it, "Not
        // responding" on every start. Cleared at the first frame, the guard
        // never saw it; now a window closed by force while it hangs there
        // counts, and the watchdog below doesn't wait for anyone.
        constexpr int settleMs = 20'000;
        *swapped = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [swapped, framed, uiStep, window] {
            QObject::disconnect(*swapped);
            *framed = true;
            QTimer::singleShot(settleMs, window, [uiStep] { gpuguard::end(uiStep); });
        }, Qt::QueuedConnection);

        // The hang watchdog: the GUI thread beats every 250 ms; a thread of
        // its own checks the beat from the window's creation until a minute
        // after the first frame. No beat for `hangMs` means the interface's
        // GPU backend hung: that backend is blocked for this version and A1Edit
        // starts again, on Vulkan or else the software renderer (the
        // guard steps above), so each machine falls back at most twice.
        // Later stalls aren't blamed on the GPU. A1EDIT_GPU=on turns it off.
        // A freeze only counts when the GPU had work in hand
        // (gpuguard::hangIsGpu): a Celeron with a hard disk opening a
        // project passed the limit easily, was restarted, opened the same
        // project again, and after two rounds sat on the software renderer.
        if (gpuguard::mode() != gpuguard::Mode::On && gpuRestarts < 4) {
            using Clock = std::chrono::steady_clock;
            const auto msNow = [] { return qint64(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count()); };
            struct Watch {
                std::atomic<qint64> beat{0};
                std::atomic<qint64> until{0}; // 0: no first frame yet
                std::atomic<qint64> frameBegan{0}; // a frame under way since; 0 none
                std::atomic<bool> shown{false};
                std::atomic<bool> stop{false};
            };
            auto watch = std::make_shared<Watch>();
            watch->beat = msNow();
            auto *beat = new QTimer(&app);
            beat->setInterval(250);
            QObject::connect(beat, &QTimer::timeout, &app, [watch, msNow, beat] {
                watch->beat = msNow();
                // (A first start keeps the watch two minutes longer: the
                // monitor's shaders compile after the first frame.)
                if (watch->until > 0 && msNow() > watch->until + (ProgramView::coldStart() || GpuRenderer::compiling() ? 120'000 : 0))
                    beat->stop(); // idle stays idle once the watch is over
            });
            beat->start();
            auto watchFramed = std::make_shared<QMetaObject::Connection>();
            *watchFramed = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [watchFramed, watch, msNow] {
                QObject::disconnect(*watchFramed);
                watch->until = msNow() + 60'000;
            }, Qt::QueuedConnection);
            // On the render thread: when a frame starts drawing and when it
            // is on screen. One that starts and never gets there is the
            // driver's doing.
            QObject::connect(window, &QQuickWindow::beforeRendering, window, [watch, msNow] { watch->frameBegan = msNow(); }, Qt::DirectConnection);
            QObject::connect(window, &QQuickWindow::frameSwapped, window, [watch] {
                watch->frameBegan = 0;
                watch->shown = true;
            }, Qt::DirectConnection);
            QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [watch] { watch->stop = true; });
            const QString appImage = qEnvironmentVariable("APPIMAGE");
            const QString program = !appImage.isEmpty() && QFileInfo::exists(appImage) ? appImage : QCoreApplication::applicationFilePath();
            QStringList arguments = app.arguments().mid(1);
            arguments.removeIf([](const QString &arg) { return arg.startsWith(QLatin1String("--after-gpu-restart=")); });
            arguments.append(QStringLiteral("--after-gpu-restart=%1:%2").arg(uiStep).arg(gpuRestarts + 1));
            const int threads = QThread::idealThreadCount();
            std::thread([watch, msNow, uiStep, program, arguments, threads] {
                while (!watch->stop) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    const qint64 now = msNow(), until = watch->until;
                    if (until > 0 && now > until + (ProgramView::coldStart() || GpuRenderer::compiling() ? 120'000 : 0))
                        return;
                    gpuguard::HangFacts facts;
                    facts.silentMs = now - watch->beat;
                    facts.firstFrameShown = watch->shown;
                    const qint64 began = watch->frameBegan;
                    facts.frameOutstandingMs = began > 0 ? now - began : -1;
                    facts.loading = gpuguard::Busy::any();
                    facts.threads = threads;
                    facts.compiling = ProgramView::coldStart() || GpuRenderer::compiling();
                    if (!gpuguard::hangIsGpu(facts))
                        continue;
                    qCritical().noquote() << "The interface stopped responding for" << facts.silentMs / 1000
                                          << "s while starting on the GPU (" + uiStep + "), frame under way for"
                                          << facts.frameOutstandingMs << "ms; starting again without that renderer";
                    gpuguard::block(uiStep, QStringLiteral("The interface stopped responding while drawing on the GPU"));
                    gpuguard::end(uiStep);
                    QProcess::startDetached(program, arguments);
#ifdef Q_OS_WIN
                    // ExitProcess would wait on the stalled driver thread.
                    TerminateProcess(GetCurrentProcess(), 3);
#else
                    _exit(3);
#endif
                }
            }).detach();
        }
        // Quitting before the first frame counts against the GPU only as a
        // hang: a window that sat there 10 s without painting. A quick quit
        // while starting (the user, a script, the system asking politely)
        // isn't the GPU's fault; counted, two of them put the interface on
        // the software renderer for good.
        auto shownClock = std::make_shared<QElapsedTimer>();
        if (window->isVisible())
            shownClock->start();
        QObject::connect(window, &QWindow::visibleChanged, &app, [shownClock](bool visible) {
            if (visible && !shownClock->isValid())
                shownClock->start();
        });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [framed, shownClock, uiStep] {
            // A clean quit after the first frame drew isn't a crash either.
            if (*framed || !shownClock->isValid() || shownClock->elapsed() < 10'000)
                gpuguard::end(uiStep);
        });
        // No usable GPU device at all: Qt Quick would stop with a fatal
        // error. Start again with the software renderer instead.
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app,
                         [&app, uiStep](QQuickWindow::SceneGraphError, const QString &message) {
            gpuguard::block(uiStep, message);
            gpuguard::end(uiStep);
            // From an AppImage, start the AppImage again: the binary sits
            // in a mount that goes away when this process exits.
            const QString appImage = qEnvironmentVariable("APPIMAGE");
            QProcess::startDetached(!appImage.isEmpty() && QFileInfo::exists(appImage) ? appImage
                                                                                      : QCoreApplication::applicationFilePath(),
                                    app.arguments().mid(1));
            QCoreApplication::exit(3);
        }, Qt::QueuedConnection);
    }

    // Empty Texts made every panel resize walk the whole window
    // (textviewportsweep.h).
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
        new TextViewportSweep(window);
        // A backlog of pointer moves is handled as its last one (movecoalescer.h).
        new MoveCoalescer(window);
        // No whole-tree walk a frame for native child windows we don't
        // have (childwindowstacking.h).
        new ChildWindowStacking(window);
        // No whole-tree walk per resize step for safe areas a desktop
        // window doesn't have (safeareaquiet.h).
        new SafeAreaQuiet(window);
    }

    // A1EDIT_PERF=1 measures stalls and frame times (perfprobe.h); scripts
    // read it as `perf`.
    if (PerfProbe::wanted()) {
        auto *probe = new PerfProbe(qobject_cast<QQuickWindow *>(engine.rootObjects().first()), &program, &app);
        context->setContextProperty("perf", probe);
    }

    // a1edit [open] FILE...: a project opens, media imports.
    QVariantList files;
    // Holding Alt (Alt+Shift for the cache too) while A1Edit starts, or
    // --reset, opens Reset Options before anything else.
    const Qt::KeyboardModifiers held = QGuiApplication::queryKeyboardModifiers();
    int reset = held & Qt::AltModifier ? (held & Qt::ShiftModifier ? 2 : 1) : 0;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "open" && i == 1)
            continue;
        if (arg == "--reset") {
            reset = qMax(reset, 1);
            continue;
        }
        if (arg.startsWith(QLatin1String("--after-gpu-restart=")))
            continue;
        files.append(QFileInfo(arg).absoluteFilePath());
    }
    if (!files.isEmpty()) {
        engine.rootObjects().first()->setProperty("startedWithFile", true);
        project.openOrImport(files);
    }
    if (reset)
        engine.rootObjects().first()->setProperty("resetAtLaunch", reset);

    // A1EDIT_SCRIPT=steps.json replays input for interaction checks.
    if (const QString script = qEnvironmentVariable("A1EDIT_SCRIPT"); !script.isEmpty()) {
        // A script that can't be read fails the run rather than passing
        // with no steps.
        QFile file(script);
        QJsonParseError error{};
        // $SCRIPT_DIR in a step is the script's folder, for fixtures beside it.
        const QByteArray text = file.open(QIODevice::ReadOnly)
                                    ? file.readAll().replace("$SCRIPT_DIR", QFileInfo(script).absolutePath().toUtf8())
                                    : QByteArray();
        const QJsonDocument steps = file.isOpen() ? QJsonDocument::fromJson(text, &error) : QJsonDocument();
        if (!steps.isArray()) {
            qCritical("script: can't read %s (%s at %d)", qPrintable(script),
                      qPrintable(file.isOpen() ? error.errorString() : file.errorString()), int(error.offset));
            return 2;
        }
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        auto *driver = new ScriptDriver(window, &engine, steps.array(), &app);
        // On a first start the steps wait for the monitor's pipelines (up
        // to two minutes): the interface doesn't answer while the driver
        // compiles them, and a timed step would run into that.
        const auto startSteps = [driver] {
            auto *ready = new QTimer(driver);
            auto waited = std::make_shared<QElapsedTimer>();
            waited->start();
            ready->setInterval(100);
            QObject::connect(ready, &QTimer::timeout, driver, [driver, ready, waited] {
                if ((ProgramView::coldStart() || GpuRenderer::compiling()) && waited->elapsed() < 120'000)
                    return;
                ready->stop();
                ready->deleteLater();
                driver->start();
            });
            ready->start();
        };
        // A project named on the command line opens on a worker now: the
        // steps start once it is in place.
        if (project.opening()) {
            auto once = std::make_shared<QMetaObject::Connection>();
            *once = QObject::connect(&project, &Project::openFinished, driver, [once, startSteps] {
                QObject::disconnect(*once);
                startSteps();
            });
        } else {
            startSteps();
        }
    }

    // A1EDIT_SCREENSHOT=out.png saves the window once it has settled and
    // quits; used for the README and for checking layouts offscreen.
    if (const QString shot = qEnvironmentVariable("A1EDIT_SCREENSHOT"); !shot.isEmpty()) {
        QTimer::singleShot(qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") > 0
                               ? qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") : 2500,
                           &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()))
                window->grabWindow().save(shot);
            QCoreApplication::exit(0);
        });
    }

    // The memory gate's check, twice a second: over 85% of the RAM allowed
    // (or under 0.5 GB left on the system) turns pressure on, and it stays on
    // until use falls under 70%, so it doesn't flap.
    QTimer memoryWatch;
    memoryWatch.setInterval(500);
    QObject::connect(&memoryWatch, &QTimer::timeout, &app, [&] {
        const double used = Settings::usedRamGb(), allowed = prefs.availableRamGb(), free = Settings::freeSystemRamGb();
        const bool over = used > allowed * 0.85 || free < 0.5;
        const bool under = used < allowed * 0.70 && free > 1.0;
        if (!memoryPressure && over) {
            memoryPressure = true;
            applyPrefs();
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) {
                window->releaseResources();
                // releaseResources() never reaches the monitors' own pools
                // (up to 448 MB of textures each): they free them at their
                // next frame.
                ProgramView::trimGpuMemory();
                window->update();
            }
            engine.collectGarbage();
            emit project.message(QObject::tr("A1Edit is using %1 GB of the %2 GB it may use; it's keeping fewer frames and pictures in memory.")
                                     .arg(used, 0, 'f', 1).arg(allowed, 0, 'f', 1));
        } else if (memoryPressure && under) {
            memoryPressure = false;
            applyPrefs();
        }
    });
    memoryWatch.start();

    const int code = app.exec();
    // Bounded, cooperative shutdown (#89, #62): flush settings, cancel every
    // background job and wait at most 800 ms total before exiting cleanly.
    QElapsedTimer quitClock;
    quitClock.start();
    requestShutdown();
    program.shutdownAudio();
    source.shutdownAudio();
    exporter.cancel();
    clipOps.cancel();
    // The window and its bindings go first: the objects they read (watch
    // folders, format templates, ...) are declared after the engine, so they
    // die before it, and every binding on them re-ran against null on the way
    // out.
    qDeleteAll(engine.rootObjects());
    gestureWatch->setAfterDrag({}); // the engine goes before the watch
    // Thumbnails still waiting are nobody's now; don't make the way out
    // wait for them (only for the ones being drawn).
    backgroundPool()->clear();
    ioPool()->clear();
    processPool()->clear();
    QThreadPool::globalInstance()->clear();
    // A preview render still going stops before the application it renders
    // with is torn down (it crashed on the way out).
    PreviewCache::instance()->shutdown();
    // The player goes before an analysis that's still running would call it.
    reframe::onAnalyzed({});
    // A session that never decoded a hardware frame didn't crash in one.
    ff::endHardwareGuard();
    MediaInfo::saveProbeCache();
    Exporter::removePreviewFolder();
    // Wait up to 800 ms total across background pools and Qt Multimedia warmup.
    auto remainingMs = [&] { return std::max(0, 800 - int(quitClock.elapsed())); };
    const bool poolsDone = backgroundPool()->waitForDone(remainingMs())
                           && ioPool()->waitForDone(remainingMs())
                           && processPool()->waitForDone(remainingMs());
    while (!mediaWarmup.isFinished() && remainingMs() > 0)
        QThread::msleep(15);
    if (!poolsDone || !mediaWarmup.isFinished()) {
        qWarning("Background workers or audio backend still busy after %lld ms at quit; exiting cleanly", quitClock.elapsed());
        std::fflush(nullptr);
        std::_Exit(code);
    }
    return code;
}

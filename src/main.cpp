#ifndef A1EDIT_VERSION
#define A1EDIT_VERSION "0.0.0-dev"
#endif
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
extern "C" { __declspec(dllexport) DWORD NvOptimusEnablement = 1; __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1; }
#endif
namespace {
qint64 threadCpuMs() {
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    auto ticks = [](const FILETIME &t) { return (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 10000;
#else
    timespec cpu{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu);
    return qint64(cpu.tv_sec) * 1000 + cpu.tv_nsec / 1000000;
#endif
}
}
#include <QElapsedTimer>
#include <QFuture>
#include <QtConcurrent/QtConcurrentRun>
static QtMessageHandler g_previousHandler = nullptr;
static QFile *g_logFile = nullptr;
static void logToFile(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (g_logFile) {
        static QMutex mutex;
        QMutexLocker lock(&mutex);
        static const char *kinds[] = {"debug", "warning", "critical", "fatal", "info"};
        const QByteArray line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz ").toUtf8() + kinds[qBound(0, int(type), 4)]
                                + (context.category && qstrcmp(context.category, "default") ? QByteArray(" ") + context.category : QByteArray())
                                + ": " + message.toUtf8() + "\n";
        g_logFile->write(line); g_logFile->flush();
    }
    if (g_previousHandler) g_previousHandler(type, context, message);
}
#if defined(A1EDIT_PORTAL)
static QString desktopInterfaceFont() {
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                       "org.freedesktop.portal.Settings", "ReadOne");
    call << QStringLiteral("org.gnome.desktop.interface") << QStringLiteral("font-name");
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        QVariant value = reply.arguments().first();
        while (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>()) value = value.value<QDBusVariant>().variant();
        const QString family = value.toString().remove(QRegularExpression("\\s+[0-9.]+$")).trimmed();
        if (!family.isEmpty() && QFontDatabase::hasFamily(family)) return family;
    }
    return QStringLiteral("Noto Sans");
}
#elif !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
static QString desktopInterfaceFont() { return QStringLiteral("Noto Sans"); }
#endif
static void startLog() {
    const QString folder = apppaths::writable(QStandardPaths::GenericDataLocation) + "/a1edit";
    QDir().mkpath(folder);
    if (QFileInfo::exists(folder + "/a1edit.log")) {
        QFile::remove(folder + "/a1edit-previous.log");
        QFile::rename(folder + "/a1edit.log", folder + "/a1edit-previous.log");
    }
    auto *file = new QFile(folder + "/a1edit.log");
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) { delete file; return; }
    g_logFile = file; g_previousHandler = qInstallMessageHandler(logToFile);
}

static bool g_fontsReady = false;
int main(int argc, char *argv[]) {
    QElapsedTimer sinceStart;
    sinceStart.start();
    if (qEnvironmentVariableIntValue("A1EDIT_QML_PROFILE") > 0) QQmlDebuggingEnabler::enableDebugging(true);
#ifdef Q_OS_MACOS
    {
        QByteArray path = qgetenv("PATH");
        const QList<QByteArray> parts = path.split(':');
        for (const QByteArray &dir : {QByteArray("/usr/local/bin"), QByteArray("/opt/homebrew/bin")})
            if (!parts.contains(dir)) path = dir + (path.isEmpty() ? QByteArray() : ":" + path);
        qputenv("PATH", path);
    }
#endif
    const bool command = cli::handles(argc, argv);
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (command && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    for (const char *name : {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"})
        if (!qEnvironmentVariableIsSet(name)) qputenv(name, ",");
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    app.setApplicationName("a1edit"); app.setApplicationVersion(QStringLiteral(A1EDIT_VERSION));
    {
        const QString here = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
        const bool bundled = QFileInfo::exists(here + "/ffmpeg.exe");
#else
        const bool bundled = QFileInfo::exists(here + "/ffmpeg");
#endif
        if (bundled) qputenv("PATH", QDir::toNativeSeparators(here).toLocal8Bit() + QDir::listSeparator().toLatin1() + qgetenv("PATH"));
    }
    ff::quietLogs();
    if (command) {
        const int status = cli::run(argc, argv);
        ff::endHardwareGuard();
        return status;
    }
    QFuture<void> mediaWarmup = QtConcurrent::run([] {
        QMediaDevices::defaultAudioOutput();
        QPlatformMediaIntegration *integration = QPlatformMediaIntegration::instance();
        if (QPlatformAudioDevices *devices = integration->audioDevices(); devices && devices->thread() == QThread::currentThread())
            devices->moveToThread(QCoreApplication::instance()->thread());
        if (integration->thread() == QThread::currentThread()) integration->moveToThread(QCoreApplication::instance()->thread());
    });
    startLog();
    qInfo().noquote() << "A1Edit" << app.applicationVersion() << "on" << QSysInfo::prettyProductName() << QSysInfo::currentCpuArchitecture();
    QString uiGpuProblem;
    const bool gpuOff = gpuguard::mode() == gpuguard::Mode::Off;
    gpuguard::setDriverSignature(gpuinfo::signature());
    QString restartedFrom;
    int gpuRestarts = 0;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg.startsWith(QLatin1String("--after-gpu-restart="))) {
            const QString value = arg.section('=', 1);
            restartedFrom = value.section(':', 0, 0); gpuRestarts = value.section(':', 1, 1).toInt();
        }
    }
    QString uiStep = QStringLiteral("ui");
    bool softwareUi = true;
    struct UiStep {
        QString id;
        QSGRendererInterface::GraphicsApi api;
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
    if (gpuinfo::vulkanBeforeDirect3D11()) chain.move(2, 0);
#elif defined(Q_OS_MACOS)
    chain = {{QStringLiteral("ui"), QSGRendererInterface::Unknown, QStringLiteral("Metal")}};
#else
    chain = {{QStringLiteral("ui"), QSGRendererInterface::Unknown, QStringLiteral("OpenGL")},
             {QStringLiteral("ui-vulkan"), QSGRendererInterface::Vulkan, QStringLiteral("Vulkan")}};
#endif
    const bool backendByHand = !qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") || !qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND");
    if (backendByHand) chain.resize(1);
    QString uiApiName = QStringLiteral("Software");
    for (const UiStep &step : std::as_const(chain)) {
        if (gpuOff) break;
        QString why;
        if (!gpuguard::begin(step.id, &why)) {
            if (uiGpuProblem.isEmpty()) uiGpuProblem = why;
            continue;
        }
        if (step.api == QSGRendererInterface::Vulkan) {
#ifdef A1EDIT_VULKAN_PROBE
            bool real = false;
            if (QVulkanInstance vulkan; vulkan.create()) {
                QVulkanFunctions *f = vulkan.functions();
                uint32_t count = 0; f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, nullptr);
                QVarLengthArray<VkPhysicalDevice, 4> devices(count);
                if (count > 0 && f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, devices.data()) >= 0) {
                    for (uint32_t i = 0; i < count; ++i) {
                        VkPhysicalDeviceProperties properties; f->vkGetPhysicalDeviceProperties(devices[i], &properties);
                        if (gpuguard::mode() == gpuguard::Mode::On || !gpuguard::isUnfitDevice(QString::fromUtf8(properties.deviceName),
                                                        properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU))
                            real = true;
                    }
                }
                vulkan.destroy();
            }
            if (!real) { gpuguard::end(step.id); continue; }
#else
            gpuguard::end(step.id); continue;
#endif
        }
        if (step.api != QSGRendererInterface::Unknown) {
            qWarning().noquote() << "Drawing with" << step.name << "rather than the default:"
                                 << (uiGpuProblem.isEmpty() ? QStringLiteral("this GPU hangs on Direct3D 11") : uiGpuProblem);
            QQuickWindow::setGraphicsApi(step.api);
        }
        uiStep = step.id; uiApiName = step.name; softwareUi = false; break;
    }
    if (softwareUi) {
        if (!uiGpuProblem.isEmpty()) qWarning("Drawing without the GPU: %s", qPrintable(uiGpuProblem));
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }
    QString restartNote;
    if (!restartedFrom.isEmpty()) {
        QString hung = restartedFrom;
        for (const UiStep &step : std::as_const(chain))
            if (step.id == restartedFrom) hung = step.name;
        restartNote = softwareUi ? QObject::tr("Drawing without the GPU because %1 stopped responding.").arg(hung)
                                 : QObject::tr("Drawing with %1 because %2 stopped responding.").arg(uiApiName, hung);
    }
    bool coldGpuStart = false;
    if (!softwareUi && qEnvironmentVariableIsEmpty("QSG_RHI_PIPELINE_CACHE_SAVE") && qEnvironmentVariableIsEmpty("QSG_RHI_PIPELINE_CACHE_LOAD")) {
        const QString folder = apppaths::writable(QStandardPaths::CacheLocation);
        QDir().mkpath(folder);
        QFile::remove(folder + "/pipelines.qtcache");
        const QByteArray machine = QCryptographicHash::hash(gpuinfo::signature().toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
        const QByteArray file = QFile::encodeName(folder + "/pipelines-" + uiStep + "-" + QString::fromLatin1(machine) + ".qtcache");
        coldGpuStart = !QFileInfo::exists(QFile::decodeName(file)); qputenv("QSG_RHI_PIPELINE_CACHE_SAVE", file);
        qputenv("QSG_RHI_PIPELINE_CACHE_LOAD", file);
    }
    app.setDesktopFileName(qEnvironmentVariable("FLATPAK_ID", QStringLiteral("a1edit")));
    app.setWindowIcon(QIcon::fromTheme("a1edit", QIcon(":/icon.svg")));
    QQuickStyle::setStyle("Basic");
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setPixelSize(11);
#if defined(Q_OS_WIN)
    font.setHintingPreference(QFont::PreferVerticalHinting);
#endif
#else
    QFont font(desktopInterfaceFont());
    font.setPixelSize(11);
#endif
    app.setFont(font); Translator translator; app.installTranslator(&translator); Theme theme;
    DesktopAccess desktopAccess; PointerScrub pointerScrub; SrtStream srtStream; backgroundPool(); ioPool(); processPool(); Settings prefs;
    if (const QString wanted = prefs.get("graphicsAdapter").toString(); !wanted.isEmpty() && !softwareUi) {
        const QString name = gpuinfo::prefer(wanted);
        if (name.isEmpty()) {
            qWarning().noquote() << "The GPU chosen in Preferences (" + wanted + ") isn't in this computer; the system picks";
        } else {
            qInfo().noquote() << "GPU chosen in Preferences:" << name;
#ifdef A1EDIT_VULKAN_PROBE
            if (qEnvironmentVariableIsEmpty("QT_VK_PHYSICAL_DEVICE_INDEX") && uiStep == QLatin1String("ui-vulkan")) {
                if (QVulkanInstance vulkan; vulkan.create()) {
                    QVulkanFunctions *f = vulkan.functions();
                    uint32_t count = 0; f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, nullptr);
                    QVarLengthArray<VkPhysicalDevice, 4> devices(count);
                    if (count > 0 && f->vkEnumeratePhysicalDevices(vulkan.vkInstance(), &count, devices.data()) >= 0) {
                        for (uint32_t i = 0; i < count; ++i) {
                            VkPhysicalDeviceProperties properties; f->vkGetPhysicalDeviceProperties(devices[i], &properties);
                            if (QStringLiteral("%1:%2").arg(properties.vendorID, 4, 16, QLatin1Char('0')).arg(properties.deviceID, 4, 16, QLatin1Char('0')) == wanted) {
                                qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", QByteArray::number(int(i))); break;
                            }
                        }
                    }
                    vulkan.destroy();
                }
            }
#endif
        }
    }
    interfacebackend::choose(softwareUi ? QStringLiteral("software") : prefs.get("graphicsInterfaceRenderer").toString(), uiStep == QLatin1String("ui-vulkan"));
    qInfo().noquote() << "Interface renderer:" << (interfacebackend::software() ? QStringLiteral("software") : uiApiName)
                      << "(crash guard:" << (softwareUi ? "GPU ruled out)" : "GPU allowed)");
    Settings::setSystemFact("interface", interfacebackend::software() ? QStringLiteral("Software") : uiApiName);
    if (const QStringList blocked = gpuguard::blockedSteps(); !blocked.isEmpty())
        qInfo().noquote() << "GPU steps turned off:" << blocked.join(QStringLiteral("; "));
    translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    QObject::connect(&prefs, &Settings::changed, &translator, [&](const QString &key) {
        if (key == "generalLanguage") translator.setLanguageOverride(prefs.get("generalLanguage").toString());
    });
    Keymap keymap; ProxyManager proxies; Compositor::setCacheDirectory(prefs.cacheDirectory()); MediaPool pool;
    Timeline timeline(&pool); Project project(&pool, &timeline); Player program; program.setAllowPastEnd(true);
    Player source; Exporter exporter; SequencePresets sequencePresets; VoiceOver voiceOver; Klipy klipy; Openverse openverse;
    QObject::connect(&voiceOver, &VoiceOver::recorded, &app, [&](const QString &path, int track, qint64 frame) {
        if (!voiceOver.recording()) program.pause();
        pool.addLater(path, 0, [&timeline, path, frame, track](bool ok) {
            if (ok) timeline.placeMedia(path, frame, track, false);
        });
    });
    VoiceSession voiceSession(&timeline, &pool);
    QObject::connect(&voiceOver, &VoiceOver::punchRecorded, &app, [&](const QString &path, int track, qint64 frame, qint64 in, qint64 out, double seconds) {
                         program.pause(); timeline.placePunchIn(path, track, frame, in, out, seconds);
                     });
#ifdef A1EDIT_PORTAL
    PortalFilePicker portalPicker; FilePicker *picker = &portalPicker;
#elif defined(Q_OS_MACOS)
    MacFilePicker macPicker;
    FilePicker *picker = QGuiApplication::platformName() == QLatin1String("cocoa") && qEnvironmentVariableIsEmpty("A1EDIT_BENCH_QT")
                             ? static_cast<FilePicker *>(&macPicker) : nullptr;
#else
    FilePicker *picker = nullptr;
#endif
    Session session(&pool, &timeline, &program, &source); PresetLibrary library(&timeline);
    Collab collab(&project, &timeline, &pool, &prefs); ClipOps clipOps(&timeline, &pool);
    MotionTools motionTools(&timeline); ScreenTools screenTools(&timeline);
    Recorder screenRecorder(&timeline, &pool); AudioAutoTagger autoTagger(&timeline);
    QObject::connect(&project, &Project::pathChanged, &autoTagger, &AudioAutoTagger::reset);
    auto applyAudio = [&] {
        AudioOutputOptions audio; audio.deviceClass = prefs.get("audioClass").toString();
        audio.deviceId = prefs.get("audioDevice").toByteArray(); audio.bufferMs = prefs.get("audioBufferMs").toInt();
        audio.extendBuffer = prefs.get("audioExtendBuffer").toBool() || Settings::rotationalMedia();
        audio.sampleRate = prefs.get("audioSampleRate").toInt();
        if (prefs.get("audioForceDocumentRate").toBool() && timeline.state().settings.audioRate > 0)
            audio.sampleRate = timeline.state().settings.audioRate;
        audio.channels = prefs.get("audioOutputChannels").toInt(); audio.mapLeft = prefs.get("audioMapLeft").toInt();
        audio.mapRight = prefs.get("audioMapRight").toInt(); audio.deviceClock = prefs.get("audioClock").toString() == "device";
        audio.shuttlePitch = prefs.get("audioShuttlePitch").toBool(); program.setAudioOutput(audio);
        const MediaInfo *sourceInfo = session.sourcePath().isEmpty() ? nullptr : pool.info(session.sourcePath());
        audio.monoSum = prefs.get("audioSourceMono").toBool() && sourceInfo && sourceInfo->channels > 2; source.setAudioOutput(audio);
    };
    bool memoryPressure = false;
    QSet<QString> enginePrefKeys;
    auto applyPrefsNow = [&] {
        RenderOptions options; options.hardwareDecode = prefs.get("graphicsHardwareDecode").toBool();
        options.fitToFrame = prefs.get("mediaScaling").toString() == "fit";
        const bool lean = prefs.get("memoryOptimize").toString() == "memory" || memoryPressure;
        const double ramGb = prefs.availableRamGb();
        options.maxDecoders = qBound(2, prefs.get("memoryMaxDecoders").toInt(), lean ? 4 : qMax(2, int(ramGb / 0.4)));
        Settings::setMemoryState(prefs.availableRamGb(), memoryPressure);
        VideoDecoder::setScrubBudget(qint64(ramGb * (memoryPressure ? 0.0625 : 0.125) * 1024.0) << 20); options.useProxies = program.useProxies();
        RenderOptions programOptions = options; programOptions.usePreviews = true;
        programOptions.backgroundJobs = true; program.setRenderOptions(programOptions);
        RenderOptions sourceOptions = options; sourceOptions.useProxies = source.useProxies();
        sourceOptions.backgroundJobs = true; source.setRenderOptions(sourceOptions);
        exporter.setRenderOptions(options); exporter.setPreferGpu(prefs.get("graphicsExportGpu").toBool());
        applyAudio(); autoTagger.setEnabled(prefs.get("audioAutoTag").toBool());
        AudioPreviews::instance()->setEnabled(prefs.get("audioRenderWithVideo").toBool());
        autoTagger.setOverride(prefs.get("audioOverrideTags").toBool()); AudioDecoder::setMixdown(prefs.get("audioMixdown").toString());
        voiceOver.setInputDevice(prefs.get("audioInputDevice").toByteArray());
        voiceOver.setMonitorInput(!prefs.get("audioMuteInputRecording").toBool());
        voiceOver.setInputChannel(prefs.get("voiceOverInputChannel").toInt()); voiceOver.setTakeName(prefs.get("voiceOverName").toString());
        voiceOver.setInputGain(prefs.get("voiceOverGain").toDouble()); voiceOver.setLatencyMs(prefs.get("voiceOverLatencyMs").toInt());
        timeline.setAutomationThinning(prefs.get("audioThinLinear").toBool(),
                                       prefs.get("audioThinInterval").toBool() ? prefs.get("audioThinIntervalMs").toInt() : 0);
        program.setPrefetch(lean ? qMin(2, prefs.get("memoryPrefetchFrames").toInt()) : prefs.get("memoryPrefetchFrames").toInt(), ramGb / (lean ? 16 : 8));
        source.setPrefetch(lean ? 2 : 6, ramGb / 16); program.setScrubAudio(prefs.get("audioScrub").toBool());
        source.setScrubAudio(prefs.get("audioScrub").toBool()); project.setAutosaveInterval(prefs.get("autosaveRecoverySeconds").toInt());
        project.setVersions(prefs.get("autosaveEnabled").toBool(), prefs.get("autosaveMinutes").toInt(), prefs.get("autosaveMaxVersions").toInt());
        pool.setProperty("importFolders", prefs.get("mediaImportFolders").toBool());
        pool.setProperty("importImageSequence", prefs.get("mediaImportImageSequence").toBool());
        pool.setProperty("cardFolder", prefs.cacheDirectory() + "/Card Clips"); proxies.setHeight(prefs.get("mediaProxyHeight").toInt());
        proxies.setCodec(prefs.get("mediaProxyCodec").toString()); proxies.setWatermark(prefs.get("mediaProxyWatermark").toBool());
        Compositor::setCacheDirectory(prefs.cacheDirectory());
        ThumbnailProvider::setCacheLimit(memoryPressure ? 200 : qMin(prefs.get("memoryThumbnailCache").toInt(), int(ramGb * 4000)));
        const QString database = prefs.get("mediaCacheDatabase").toString();
        conform::setOptions(prefs.get("mediaCacheNextToMedia").toBool(), prefs.cacheDirectory());
        conform::setMultithreaded(prefs.get("audioMultithreadWaveforms").toBool());
        WaveformStore::instance()->setOptions(prefs.get("audioMultithreadWaveforms").toBool(), prefs.get("mediaCacheNextToMedia").toBool(),
                                              database.isEmpty() ? prefs.cacheDirectory() : database);
        const double still = prefs.get("timelineStillSeconds").toDouble();
        pool.setProperty("stillSeconds", prefs.get("timelineStillUnit").toString() == "frames" ? still / qMax(1.0, timeline.fps()) : still);
        MediaInfo::setIndeterminateRate(std::llround(prefs.get("mediaIndeterminateFps").toDouble() * 1000), 1000);
        project.setBackupFolder(prefs.get("autosaveBackup").toBool() ? prefs.get("autosaveBackupFolder").toString() : QString());
    };
    auto applyPrefs = [&] { prefs.recordReads(&enginePrefKeys, applyPrefsNow); };
    applyPrefs();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (enginePrefKeys.contains(key)) applyPrefs();
    });
    QObject::connect(&session, &Session::sourceChanged, &app, applyAudio);
    auto applyEditPrefs = [&] {
        TimelineState::EditOptions &edits = TimelineState::editOptions(); edits.rippleMarkers = prefs.get("markersRipple").toBool();
        edits.shiftOverlapping = prefs.get("trimShiftOverlapping").toBool(); edits.addEdits = prefs.get("trimAddEdits").toBool();
        edits.videoTransition = prefs.get("transitionVideoDefault").toString();
        edits.audioTransition = prefs.get("transitionAudioDefault").toString(); EditPrefs timelinePrefs;
        timelinePrefs.restoreOpen = prefs.get("timelineRestoreSequences").toBool();
        timelinePrefs.mismatchWarning = prefs.get("timelineMismatchWarning").toBool();
        timelinePrefs.autoTracks = prefs.get("timelineAutoTracks").toBool();
        timelinePrefs.monoAsStereo = prefs.get("timelineMonoMedia").toString() == "stereo";
        timelinePrefs.stereoAsMono = prefs.get("timelineStereoMedia").toString() == "mono";
        timelinePrefs.surroundAsMono = prefs.get("timeline51Media").toString() == "mono";
        timelinePrefs.multiAsMono = prefs.get("timelineMultiMonoMedia").toString() == "mono";
        timelinePrefs.multiAsStereo = prefs.get("timelineMultiMonoMedia").toString() == "stereo";
        timelinePrefs.setToFrame = prefs.get("mediaScaling").toString() == "set"; timeline.setEditPrefs(timelinePrefs);
        program.setReturnToStart(prefs.get("timelineReturnToStart").toBool());
        const bool transmitting = prefs.get("playbackTransmit").toBool() && prefs.get("transmitVideo").toBool();
        for (Player *player : {&program, &source}) {
            player->setAudioOffset(prefs.get("playbackAudioOffsetMs").toInt() + (transmitting && player == &program ? prefs.get("transmitOffsetMs").toInt() : 0));
            player->setBackgroundVideo(prefs.get("playbackBackgroundVideo").toBool());
        }
        project.setAutosaveProject(prefs.get("autosaveSaveProject").toBool()); project.setAutoRelink(prefs.get("mediaAutoRelink").toBool());
        ff::setProresHardware(prefs.get("mediaProresHardware").toBool());
        session.setUseMediaTimecode(prefs.get("mediaTimecode").toString() == "source");
        pool.setGrowingRefresh(prefs.get("mediaGrowingRefresh").toBool(), prefs.get("mediaGrowingSeconds").toInt());
        effects::GraphicsOptions graphics;
        auto join = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "miter" ? 0 : v == "bevel" ? 2 : 1; };
        auto cap = [&](const char *key) { const QString v = prefs.get(key).toString(); return v == "butt" ? 0 : v == "square" ? 2 : 1; };
        graphics.ligatures = prefs.get("graphicsLigatures").toBool(); graphics.hindiDigits = prefs.get("graphicsHindiDigits").toBool();
        graphics.smartQuotes = prefs.get("graphicsSmartQuotes").toBool(); graphics.rightToLeft = prefs.get("graphicsDirection").toString() == "rtl";
        graphics.textJoin = join("graphicsTextJoin"); graphics.miterLimit = qBound(1.0, prefs.get("graphicsMiterLimit").toDouble(), 100.0);
        graphics.textCap = cap("graphicsTextCap"); graphics.backgroundPerLine = prefs.get("graphicsBackgroundFill").toString() == "perLine";
        graphics.shapeJoin = join("graphicsShapeJoin"); graphics.shapeCap = cap("graphicsShapeCap");
        graphics.defaultFont = prefs.get("graphicsDefaultFont").toString();
        if (g_fontsReady && !QFontDatabase::hasFamily(graphics.defaultFont)) {
#if defined(Q_OS_MACOS)
            graphics.defaultFont = QStringLiteral("Helvetica Neue");
#elif defined(Q_OS_WIN)
            graphics.defaultFont = QStringLiteral("Segoe UI");
#else
            graphics.defaultFont = QStringLiteral("Noto Sans");
#endif
        }
        graphics.missingFont = prefs.get("graphicsMissingFont").toString(); graphics.emojiFont = prefs.get("graphicsEmojiFont").toString();
        graphics.captionFont = prefs.get("graphicsCaptionFont").toString(); effects::setGraphicsOptions(graphics);
    };
    prefs.watch(&app, applyEditPrefs); Ingest ingest;
    QObject::connect(&ingest, &Ingest::message, &project, &Project::message);
    QObject::connect(&ingest, &Ingest::ingested, &app, [&](const QString &from, const QString &to) {
        if (from != to) project.relinkFile(from, to);
        if (project.settings().value("ingestMode").toString() == "copyProxy" && project.settings().value("ingestEnabled").toBool()) proxies.create({to});
    });
    MediaMetaService mediaMeta;
    QObject::connect(&pool, &MediaPool::imported, &mediaMeta, [&](const QStringList &paths) {
        mediaMeta.imported(paths, prefs.get("mediaWriteXmpId").toBool(), prefs.get("mediaIncludeCaptions").toBool());
    });
    QObject::connect(&mediaMeta, &MediaMetaService::captionsFound, &project, [&](const QString &path, int count) {
        emit project.message(QObject::tr("%1 has %n caption(s); they come along when it's edited into a sequence.", "", count) .arg(QFileInfo(path).fileName()));
    });
    Timeline::captionSource() = [&](const QString &path) {
        return prefs.get("mediaIncludeCaptions").toBool() ? mediaMeta.captions(path) : QString();
    };
    Timeline::captionKindSource() = [&](const QString &path) {
        if (!mediaMeta.closedCaptions(path)) return QString();
        return prefs.get("captions708Wide").toBool() ? QStringLiteral("cea708") : QStringLiteral("cea608");
    };
    QTimer markerSync;
    markerSync.setSingleShot(true); markerSync.setInterval(1500);
    QObject::connect(&markerSync, &QTimer::timeout, &mediaMeta, [&] {
        if (!prefs.get("mediaWriteMarkersXmp").toBool()) return;
        const TimelineState &state = timeline.state();
        const double fps = qMax(1.0, state.fps());
        QVector<const void *> fingerprint;
        for (const Clip &clip : state.clips)
            if (!clip.markers.isEmpty()) fingerprint.append(clip.markers.constData());
        static QVector<const void *> lastFingerprint;
        static double lastFps = 0;
        static bool synced = false;
        if (synced && fingerprint == lastFingerprint && fps == lastFps) return;
        lastFingerprint = fingerprint; lastFps = fps; synced = true;
        QHash<QString, QVector<mediameta::XmpMarker>> byFile;
        QHash<QString, QSet<QPair<qint64, QString>>> seen;
        for (const Clip &clip : state.clips) {
            if (clip.markers.isEmpty() || clip.path.isEmpty() || clip.path.contains("://"))
                continue;
            auto &list = byFile[clip.path];
            auto &taken = seen[clip.path];
            for (const Marker &m : clip.markers) {
                const mediameta::XmpMarker x{m.frame / fps, m.duration / fps, m.name, m.comment};
                const QPair<qint64, QString> key{std::llround(x.startSeconds * 1000), x.name};
                if (!taken.contains(key)) { taken.insert(key); list.append(x); }
            }
        }
        for (auto &list : byFile) std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.startSeconds < b.startSeconds; });
        mediaMeta.syncMarkers(byFile);
    });
    QObject::connect(&timeline, &Timeline::stateChanged, &markerSync, [&] { markerSync.start(); });
    Transcriber transcriber(&timeline);
    QObject::connect(&transcriber, &Transcriber::message, &project, &Project::message);
    auto applyTranscription = [&] {
        Transcriber::Options o; o.command = prefs.get("transcribeCommand").toString();
        o.model = prefs.get("transcribeModel").toString(); o.language = prefs.get("transcribeLanguage").toString();
        o.autoLanguage = prefs.get("transcribeAutoLanguage").toBool(); o.speakers = prefs.get("transcribeSpeakers").toString() == "auto";
        o.cache = prefs.get("analysisCache").toString(); o.cacheFolder = Compositor::cacheDirectoryPath();
        o.vocabulary = project.settings().value("transcriptVocabulary").toString(); o.skipSilence = prefs.get("transcribeSkipSilence").toBool();
        transcriber.setOptions(o);
    };
    applyTranscription();
    QObject::connect(&project, &Project::settingsChanged, &transcriber, applyTranscription);
    auto applyRawSdks = [&] {
        rawsdk::setLibraryPath(rawsdk::Braw, prefs.get("brawSdkPath").toString());
        rawsdk::setLibraryPath(rawsdk::R3d, prefs.get("r3dSdkPath").toString());
    };
    applyRawSdks();
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key == "brawSdkPath" || key == "r3dSdkPath") applyRawSdks();
    });
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key.startsWith("transcribe") || key == "analysisCache" || key == "mediaCacheLocation") applyTranscription();
    });
    const auto applyAutoTranscribe = [&] {
        transcriber.setAutoScope(prefs.get("transcribeAuto").toBool() ? prefs.get("transcribeScope").toString() : QString());
    };
    applyAutoTranscribe();
    QObject::connect(&prefs, &Settings::changed, &transcriber, [&](const QString &key) {
        if (key == "transcribeAuto" || key == "transcribeScope") applyAutoTranscribe();
    });
    QObject::connect(&pool, &MediaPool::imported, &transcriber, &Transcriber::mediaImported);
    QObject::connect(&pool, &MediaPool::imported, &app, [&](const QStringList &paths) {
        const QVariantMap ps = project.settings();
        if (!ps.value("ingestEnabled").toBool()) return;
        const QString mode = ps.value("ingestMode").toString();
        if (mode == "proxy") { proxies.create(paths); return; }
        ingest.add(paths, mode == "transcode" ? "transcode" : "copy", project.scratchFolder("ingest"), ps.value("ingestPreset").toString());
    });
    auto pauseQueue = [&] {
        setPlaybackActive(program.playing() || source.playing());
        exporter.setQueuePaused(prefs.get("playbackPauseQueue").toBool() && (program.playing() || source.playing()));
    };
    for (Player *player : {&program, &source})
        QObject::connect(player, &Player::decodingTooSlow, &project, [&project] {
            static bool said = false;
            if (said) return;
            said = true;
            emit project.message(QObject::tr("This computer can't decode this media fast enough to play it smoothly. Clip > Create Proxies makes light copies to edit with."));
        });
    QObject::connect(&program, &Player::playingChanged, &app, pauseQueue);
    QObject::connect(&source, &Player::playingChanged, &app, pauseQueue);
    auto applyProxies = [&] {
        const bool on = prefs.get("mediaEnableProxies").toBool();
        if (program.useProxies() != on) program.setUseProxies(on);
        if (source.useProxies() != on) source.setUseProxies(on);
    };
    applyProxies();
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaEnableProxies") applyProxies();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.useProxies() != prefs.get("mediaEnableProxies").toBool()) prefs.set("mediaEnableProxies", program.useProxies());
    });
    auto pruneCache = [&] { prefs.pruneCacheLater(); };
    QTimer::singleShot(60'000, &app, pruneCache);
    QTimer cacheTimer;
    cacheTimer.setInterval(3'600'000);
    QObject::connect(&cacheTimer, &QTimer::timeout, &app, pruneCache);
    cacheTimer.start();
    QTimer pruneSoon;
    pruneSoon.setSingleShot(true); pruneSoon.setInterval(1500);
    QObject::connect(&pruneSoon, &QTimer::timeout, &app, pruneCache);
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key.startsWith("mediaCache")) pruneSoon.start();
    });
    QObject::connect(&program, &Player::optionsChanged, &app, [&] {
        if (program.renderOptions().useProxies != program.useProxies()) applyPrefs();
    });
    QObject::connect(&project, &Project::opened, &prefs, &Settings::addRecent);
    QObject::connect(&pool, &MediaPool::grown, &app, [&](const QString &path, qint64 durationUs) {
        timeline.updateSourceLength(path, durationUs); session.sourceGrew(path, prefs.get("mediaGrowingResume").toBool());
    });
    QObject::connect(&project, &Project::openFinished, &app, [&] {
        const QStringList paths = pool.paths();
        if (!paths.isEmpty() && Settings::noteMediaDisk(paths.first())) applyAudio();
    });
    QObject::connect(&pool, &MediaPool::imported, &proxies, [&](const QStringList &paths) {
        if (!paths.isEmpty() && Settings::noteMediaDisk(paths.first())) applyAudio();
        if (prefs.get("mediaCreateProxies").toBool()) proxies.create(paths);
        if (prefs.get("audioWaveformsOnImport").toBool() && !(paths.isEmpty() ? false : Settings::isRotational(paths.first())))
            for (const QString &path : paths)
                if (const MediaInfo *info = pool.info(path); info && info->hasAudio) WaveformStore::instance()->peaks(path);
    });
    auto syncSequence = [&] {
        const SequenceSet scene = timeline.scene();
        int families = 0;
        auto note = [&](qint64 length, const QString &type, const QVariantMap &settings) {
            if (length <= 0) return;
            const QString drawn = transitions::drawnType(type, settings);
            if (transitions::twoSided(drawn))
                if (const transitions::Info *info = transitions::find(drawn)) families |= 1 << transitions::shaderFamily(info->kind);
        };
        for (auto it = scene.sequences.cbegin(); it != scene.sequences.cend() && families != 7; ++it)
            for (const Clip &clip : it->clips) {
                note(clip.transIn, clip.transInType, clip.transInSettings); note(clip.transOut, clip.transOutType, clip.transOutSettings);
                if (families == 7) break;
            }
        GpuRenderer::setTransitionFamilies(families); program.setScene(scene); exporter.setScene(scene); PreviewCache::instance()->setScene(scene);
        SequenceThumbProvider::setScene(scene);
    };
    QObject::connect(&timeline, &Timeline::stateChanged, &program, syncSequence);
    syncSequence();
    QObject::connect(&pool, &MediaPool::sourceSettingsChanged, &app, [&] {
        Compositor::flushFrames(); syncSequence();
    });
    auto applyProjectSettings = [&] {
        const QVariantMap ps = project.settings();
        const QString count = prefs.get("mediaFrameCount").toString();
        timeline.setDisplayOptions(ps.value("videoDisplayFormat").toString(), count == "timecode" ? -1 : count == "1" ? 1 : 0,
                                   ps.value("audioDisplayFormat").toString());
        colorpipe::Options &color = colorpipe::options();
        const bool tetrahedral = ps.value("lutInterpolation").toString() != "trilinear";
        const SequenceSettings seq = SequenceSettings::fromMap(timeline.sequenceSettings());
        const float white = float(qBound(50.0, seq.effectiveGraphicsWhite(ps.value("hdrGraphicsWhite").toDouble()), 1000.0));
        const bool manageLog = ps.value("colorManageLogRaw").toBool();
        const bool passthrough = ps.value("colorManagementOff").toBool();
        const bool linearEffects = !passthrough && seq.effectiveAwareEffects(ps.value("colorSpaceAwareEffects").toBool());
        const bool colorChanged = color.tetrahedral != tetrahedral || std::abs(color.hdrWhite - white) > 0.01f
                                  || color.manageLog != manageLog || color.linearEffects != linearEffects
                                  || color.passthrough != passthrough;
        color.passthrough = passthrough; color.tetrahedral = tetrahedral; color.hdrWhite = white; color.manageLog = manageLog;
        color.linearEffects = linearEffects;
        if (colorChanged) Compositor::flushFrames();
        PreviewCache::instance()->setFolders(project.scratchFolder("videoPreviews"), project.scratchFolder("audioPreviews"));
        if (colorChanged) syncSequence();
    };
    QObject::connect(&project, &Project::settingsChanged, &app, applyProjectSettings);
    QObject::connect(&timeline, &Timeline::formatChanged, &app, applyProjectSettings);
    QObject::connect(&prefs, &Settings::changed, &app, [&](const QString &key) {
        if (key == "mediaFrameCount") applyProjectSettings();
        if (key == "audioForceDocumentRate") applyAudio();
    });
    int documentRate = timeline.state().settings.audioRate;
    QObject::connect(&timeline, &Timeline::stateChanged, &app, [&] {
        const int rate = timeline.state().settings.audioRate;
        if (rate == documentRate) return;
        documentRate = rate;
        if (prefs.get("audioForceDocumentRate").toBool()) applyAudio();
    });
    applyProjectSettings();
    QTimer syncSoon;
    syncSoon.setSingleShot(true); syncSoon.setInterval(40);
    QObject::connect(&syncSoon, &QTimer::timeout, &program, syncSequence);
    auto resync = [&syncSoon] {
        if (!syncSoon.isActive()) syncSoon.start();
    };
    QObject::connect(MediaJobs::instance(), &MediaJobs::finished, &program, resync);
    QObject::connect(&timeline, &Timeline::stateChanged, &app, [&] {
        if (MediaJobs::instance()->hasOwned()) MediaJobs::instance()->retainOwners(kPixelBlurOwner, pixelBlurOwners(timeline.scene()));
    });
    reframe::onAnalyzed([&program, resync] { QMetaObject::invokeMethod(&program, resync, Qt::QueuedConnection); });
    bgremove::MatteTool matteTool(&timeline);
    QObject::connect(&matteTool, &bgremove::MatteTool::changed, &program, resync);
    aimodels::setUseGpu(prefs.get("aiUseGpu").toBool());
    QObject::connect(&prefs, &Settings::changed, &app, [&prefs](const QString &key) {
        if (key == "aiUseGpu") aimodels::setUseGpu(prefs.get("aiUseGpu").toBool());
    });
    aimodels::AiModels aiModels;
    QObject::connect(&aiModels, &aimodels::AiModels::installed, &program, [resync] {
        bgremove::flush(); resync();
    });
    ObjectPicker objectPicker(&timeline);
    QObject::connect(&objectPicker, &ObjectPicker::message, &timeline, &Timeline::message);
    imageedit::Editor imageEditor(&pool, &program);
    QObject::connect(&imageEditor, &imageedit::Editor::changed, &program, resync);
    qmlRegisterType<ProgramView>("A1Edit", 1, 0, "ProgramView"); qmlRegisterType<ClipStrip>("A1Edit", 1, 0, "ClipStrip");
    qmlRegisterType<WaveformItem>("A1Edit", 1, 0, "Waveform"); qmlRegisterType<SpectrogramItem>("A1Edit", 1, 0, "Spectrogram");
    qmlRegisterType<SampleViewItem>("A1Edit", 1, 0, "SampleView"); qmlRegisterType<ScopeItem>("A1Edit", 1, 0, "Scope");
    qmlRegisterType<KeyedListModel>("A1Edit", 1, 0, "KeyedListModel"); qmlRegisterType<SequenceIndexModel>("A1Edit", 1, 0, "SequenceIndexModel");
    qmlRegisterSingletonInstance("A1Edit", 1, 0, "ScopeSource", ScopeSource::instance());
    qmlRegisterSingletonInstance("A1Edit", 1, 0, "ScreenColor", new ScreenColor(&app));
    qmlRegisterUncreatableType<Player>("A1Edit", 1, 0, "Player", "Players come from C++");
    qmlRegisterUncreatableType<FilePicker>("A1Edit", 1, 0, "FilePicker", "Pickers come from C++");
    auto *windowFilters = new WindowFilters(&app);
    windowFilters->add(new FocusGuard(&app)); windowFilters->add(&keymap);
    auto *keyWatch = new KeyWatch(&app);
    windowFilters->add(keyWatch);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, keyWatch, [keyWatch](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) keyWatch->releaseAll();
    });
    timeline.scanVideoPluginsLater();
    if (const QStringList folders = prefs.get("audioPluginFolders").toStringList(); !folders.isEmpty()) timeline.scanAudioPluginsLater(folders);
    auto *gestureWatch = new GestureWatch(&timeline, &app);
    windowFilters->add(gestureWatch); windowFilters->add(&project); project.setBusyCheck([&] { return program.playing() || source.playing(); });
    QQmlApplicationEngine engine;
    AppNetworkFactory networkFactory; engine.setNetworkAccessManagerFactory(&networkFactory);
    gestureWatch->setAfterDrag([&] {
        if (!program.playing() && !source.playing()) engine.collectGarbage();
    });
    engine.addImageProvider("thumb", new ThumbnailProvider); engine.addImageProvider("lookpreview", new LookPreviewProvider);
    engine.addImageProvider("icon", new IconProvider); engine.addImageProvider("seqthumb", new SequenceThumbProvider);
    engine.addImageProvider("srcfx", new SourceFxThumbProvider); engine.addImageProvider("fxpreview", new FxPreviewProvider);
    processPool()->start([] { ff::warmCapabilities(); });
    processPool()->start([] {
        const QList<gpuinfo::Adapter> adapters = gpuinfo::adapters();
        if (adapters.isEmpty()) qInfo("GPU adapters: none reported");
        for (const gpuinfo::Adapter &adapter : adapters) qInfo().noquote() << "GPU adapter:" << adapter.describe();
    });
    QTimer::singleShot(60'000, &app, [] {
        backgroundPool()->start([] {
            becomeBackgroundThread(); Exporter::sweepStalePreviewFolders();
        });
    });
    engine.addImageProvider("templthumb", new TemplateThumbProvider); engine.addImageProvider("stylethumb", new StyleThumbProvider);
    engine.addImageProvider("imageedit", new imageedit::PreviewProvider); engine.addImageProvider("audiotap", AudioTap::imageProvider());
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty("translator", &translator); context->setContextProperty("theme", &theme);
    context->setContextProperty("desktopAccess", &desktopAccess); context->setContextProperty("pointerScrub", &pointerScrub);
    context->setContextProperty("srtStream", &srtStream);
    static TrimCursors trimCursors;
    auto applyCursorSize = [&] {
        trimCursors.setCursorSize(prefs.get("appearanceFollowDesktop").toBool() ? desktopAccess.cursorSize() : 24);
    };
    prefs.watch(&app, applyCursorSize);
    QObject::connect(&desktopAccess, &DesktopAccess::changed, &app, applyCursorSize);
    context->setContextProperty("trimCursors", &trimCursors);
    static Updater updater(&prefs);
    context->setContextProperty("updater", &updater); context->setContextProperty("previews", PreviewCache::instance());
    context->setContextProperty("audioTap", AudioTap::instance()); context->setContextProperty("voiceOver", &voiceOver);
    context->setContextProperty("voiceSession", &voiceSession); context->setContextProperty("klipy", &klipy);
    context->setContextProperty("openverse", &openverse); context->setContextProperty("keyWatch", keyWatch);
    context->setContextProperty("mediaPool", &pool); context->setContextProperty("timeline", &timeline);
    context->setContextProperty("autoTagger", &autoTagger); context->setContextProperty("project", &project);
    context->setContextProperty("program", &program); context->setContextProperty("hdrOutput", new HdrOutput(&program, &program));
    context->setContextProperty("source", &source); context->setContextProperty("exporter", &exporter);
    WatchFolders watchFolders(&exporter); exporter.setAfterQueue(prefs.get("exportAfterQueue").toString());
    exporter.setAfterQueueFolder(prefs.get("exportAfterQueueFolder").toString()); context->setContextProperty("watchFolders", &watchFolders);
    context->setContextProperty("sequencePresets", &sequencePresets); context->setContextProperty("picker", picker);
    context->setContextProperty("session", &session); context->setContextProperty("prefs", &prefs);
    context->setContextProperty("keymap", &keymap); context->setContextProperty("proxies", &proxies);
    context->setContextProperty("ingest", &ingest); context->setContextProperty("mediaMeta", &mediaMeta);
    context->setContextProperty("transcriber", &transcriber); TranscriptTools transcriptTools(&transcriber, &timeline, &project);
    context->setContextProperty("transcriptTools", &transcriptTools); agent::Context agentContext;
    agentContext.timeline = &timeline; agentContext.pool = &pool; agentContext.project = &project; agentContext.transcriber = &transcriber;
    agentContext.presets = &library;
    agentContext.objects = {{"timeline", &timeline},   {"mediaPool", &pool},         {"project", &project},
                            {"transcriber", &transcriber}, {"transcriptTools", &transcriptTools}, {"presets", &library},
                            {"clipOps", &clipOps},     {"voiceOver", &voiceOver},   {"matteTool", &matteTool},
                            {"motionTools", &motionTools}, {"screenTools", &screenTools}};
    AgentBridge agentBridge(agentContext); context->setContextProperty("agentBridge", &agentBridge);
    context->setContextProperty("mediaJobs", MediaJobs::instance()); context->setContextProperty("library", &library);
    collab.expose(context); context->setContextProperty("clipOps", &clipOps);
    context->setContextProperty("motionTools", &motionTools); context->setContextProperty("screenTools", &screenTools);
    context->setContextProperty("screenRecorder", &screenRecorder); context->setContextProperty("matteTool", &matteTool);
    context->setContextProperty("aiModels", &aiModels); context->setContextProperty("objectPicker", &objectPicker);
    engine.addImageProvider("objectmask", new ObjectPickerImages(&objectPicker));
    formats::FormatTemplates formatTemplates(&timeline, &transcriptTools); context->setContextProperty("formatTemplates", &formatTemplates);
    context->setContextProperty("imageEditor", &imageEditor); context->setContextProperty("platformName", QGuiApplication::platformName());
    context->setContextProperty("softwareInterface", interfacebackend::software());
    context->setContextProperty("interfaceRasterizer", interfacebackend::rasterizer());
    context->setContextProperty("gpuFallbackReason", softwareUi && !gpuOff && restartNote.isEmpty() ? uiGpuProblem : QString());
    context->setContextProperty("gpuRestartNote", restartNote);
    if ((coldGpuStart || QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) && !interfacebackend::software()) {
        prefs.setGpuPreparing(true); ProgramView::setColdStart(true, [&prefs] { prefs.setGpuPreparing(false); });
        auto *giveUp = new QTimer(&prefs);
        giveUp->setInterval(30'000);
        QObject::connect(giveUp, &QTimer::timeout, &prefs, [&prefs, giveUp] {
            if (GpuRenderer::compiling()) { giveUp->setInterval(1000); return; }
            giveUp->stop(); giveUp->deleteLater(); prefs.setGpuPreparing(false); ProgramView::setColdStart(false);
        });
        giveUp->start();
    }
    context->setContextProperty("gpuBlockedSteps", gpuguard::blockedSteps());
    context->setContextProperty("qtVersion", QString::fromLatin1(qVersion()));
    context->setContextProperty("scripted", !qEnvironmentVariableIsEmpty("A1EDIT_SCRIPT"));
    context->setContextProperty("startupCommands", qEnvironmentVariable("A1EDIT_RUN").split(',', Qt::SkipEmptyParts));
#ifdef Q_OS_UNIX
    static int quitPipe[2] = {-1, -1};
    if (::pipe(quitPipe) == 0) {
        auto *quitNotifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(quitNotifier, &QSocketNotifier::activated, &app, [] { QCoreApplication::quit(); });
        struct sigaction quitAction = {};
        quitAction.sa_handler = [](int sig) {
            static volatile sig_atomic_t asked = 0;
            if (asked) { ::signal(sig, SIG_DFL); ::raise(sig); return; }
            asked = 1; ::alarm(5);
            const char byte = 1;
            [[maybe_unused]] auto n = ::write(quitPipe[1], &byte, 1);
        };
        sigemptyset(&quitAction.sa_mask); quitAction.sa_flags = SA_RESTART;
        sigaction(SIGTERM, &quitAction, nullptr); sigaction(SIGINT, &quitAction, nullptr);
    }
#endif
    engine.load(QUrl("qrc:/qml/Main.qml")); windowFilters->installOnAll();
    if (qEnvironmentVariableIsEmpty("A1EDIT_SCRIPT")) QTimer::singleShot(5000, &app, [] { updater.start(); });
#ifdef Q_OS_MACOS
    if (const QString bench = qEnvironmentVariable("A1EDIT_BENCH_IMPORT"); !bench.isEmpty() && !engine.rootObjects().isEmpty()) {
        QObject *root = engine.rootObjects().first();
        QTimer::singleShot(2500, &app, [&prefs, root, bench] {
            prefs.set("lastImportFolder", bench);
            struct Probe { QElapsedTimer clock; qint64 last = 0, worst = 0, held = 0, visible = -1; };
            auto probe = std::make_shared<Probe>();
            auto *poll = new QTimer(qApp);
            poll->setTimerType(Qt::PreciseTimer); poll->setInterval(1);
            QObject::connect(poll, &QTimer::timeout, qApp, [probe, poll] {
                const qint64 now = probe->clock.elapsed();
                const qint64 gap = now - probe->last;
                if (gap > 5) { probe->held += gap; probe->worst = std::max(probe->worst, gap); }
                probe->last = now;
                if (probe->visible < 0 && macpanels::panelVisible()) probe->visible = now;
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
    if (engine.rootObjects().isEmpty()) { qCritical("The main window's QML didn't load; see the errors above."); gpuguard::end(uiStep); return 1; }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
        auto shown = std::make_shared<QMetaObject::Connection>();
        *shown = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [shown, window, sinceStart, &applyEditPrefs] {
            if (!*shown) return;
            QObject::disconnect(*shown);
            *shown = QMetaObject::Connection(); g_fontsReady = true;
            QTimer::singleShot(0, qApp, [&applyEditPrefs] { applyEditPrefs(); });
            const qint64 cpuMs = threadCpuMs();
            qInfo().noquote() << "First frame on screen" << (window->screen() ? window->screen()->name() : QString())
                              << window->geometry() << "graphics API" << int(window->rendererInterface()->graphicsApi())
                              << QString("after %1 ms (GUI thread CPU %2 ms)").arg(sinceStart.elapsed())
                                     .arg(cpuMs);
            if (QRhi *rhi = window->rhi()) {
                const QRhiDriverInfo info = rhi->driverInfo();
                const QString name = QString::fromUtf8(info.deviceName);
                gpuinfo::setDrawing(quint32(info.vendorId), quint32(info.deviceId), name);
                qInfo().noquote() << "Drawing on" << name << QString("[%1:%2]").arg(info.vendorId, 4, 16, QLatin1Char('0')).arg(info.deviceId, 4, 16, QLatin1Char('0'))
                                  << "through" << rhi->backendName();
                Settings::setSystemFact("interface", QString::fromLatin1(rhi->backendName()));
                QThreadPool::globalInstance()->start([] {
                    const gpuinfo::Adapter gpu = gpuinfo::drawing();
                    const qint64 mb = gpu.usableMb();
                    const bool weakShared = gpu.integrated && gpu.vendorId != gpuinfo::kApple && Settings::installedRamGb() < 12;
                    if ((mb > 0 && mb <= 2048) || weakShared) {
                        Player::setPreviewLimit(1920); qInfo().noquote() << "Monitor capped at 1080p outside High Quality:" << gpu.describe();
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
        auto swapped = std::make_shared<QMetaObject::Connection>();
        auto framed = std::make_shared<bool>(false);
        constexpr int settleMs = 20'000;
        *swapped = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [swapped, framed, uiStep, window] {
            QObject::disconnect(*swapped);
            *framed = true;
            QTimer::singleShot(settleMs, window, [uiStep] { gpuguard::end(uiStep); });
        }, Qt::QueuedConnection);
        if (gpuguard::mode() != gpuguard::Mode::On && gpuRestarts < 4) {
            using Clock = std::chrono::steady_clock;
            const auto msNow = [] { return qint64(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count()); };
            struct Watch {
                std::atomic<qint64> beat{0};
                std::atomic<qint64> until{0};
                std::atomic<qint64> frameBegan{0};
                std::atomic<bool> shown{false};
                std::atomic<bool> stop{false};
            };
            auto watch = std::make_shared<Watch>();
            watch->beat = msNow();
            auto *beat = new QTimer(&app);
            beat->setInterval(250);
            QObject::connect(beat, &QTimer::timeout, &app, [watch, msNow, beat] {
                watch->beat = msNow();
                if (watch->until > 0 && msNow() > watch->until + (ProgramView::coldStart() || GpuRenderer::compiling() ? 120'000 : 0)) beat->stop();
            });
            beat->start();
            auto watchFramed = std::make_shared<QMetaObject::Connection>();
            *watchFramed = QObject::connect(window, &QQuickWindow::frameSwapped, &app, [watchFramed, watch, msNow] {
                QObject::disconnect(*watchFramed);
                watch->until = msNow() + 60'000;
            }, Qt::QueuedConnection);
            QObject::connect(window, &QQuickWindow::beforeRendering, window, [watch, msNow] { watch->frameBegan = msNow(); }, Qt::DirectConnection);
            QObject::connect(window, &QQuickWindow::frameSwapped, window, [watch] {
                watch->frameBegan = 0; watch->shown = true;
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
                    if (until > 0 && now > until + (ProgramView::coldStart() || GpuRenderer::compiling() ? 120'000 : 0)) return;
                    gpuguard::HangFacts facts; facts.silentMs = now - watch->beat; facts.firstFrameShown = watch->shown;
                    const qint64 began = watch->frameBegan;
                    facts.frameOutstandingMs = began > 0 ? now - began : -1; facts.loading = gpuguard::Busy::any();
                    facts.threads = threads; facts.compiling = ProgramView::coldStart() || GpuRenderer::compiling();
                    if (!gpuguard::hangIsGpu(facts)) continue;
                    qCritical().noquote() << "The interface stopped responding for" << facts.silentMs / 1000
                                          << "s while starting on the GPU (" + uiStep + "), frame under way for"
                                          << facts.frameOutstandingMs << "ms; starting again without that renderer";
                    gpuguard::block(uiStep, QStringLiteral("The interface stopped responding while drawing on the GPU")); gpuguard::end(uiStep);
                    QProcess::startDetached(program, arguments);
#ifdef Q_OS_WIN
                    TerminateProcess(GetCurrentProcess(), 3);
#else
                    _exit(3);
#endif
                }
            }).detach();
        }
        auto shownClock = std::make_shared<QElapsedTimer>();
        if (window->isVisible()) shownClock->start();
        QObject::connect(window, &QWindow::visibleChanged, &app, [shownClock](bool visible) {
            if (visible && !shownClock->isValid()) shownClock->start();
        });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [framed, shownClock, uiStep] {
            if (*framed || !shownClock->isValid() || shownClock->elapsed() < 10'000) gpuguard::end(uiStep);
        });
        QObject::connect(window, &QQuickWindow::sceneGraphError, &app, [&app, uiStep](QQuickWindow::SceneGraphError, const QString &message) {
            gpuguard::block(uiStep, message); gpuguard::end(uiStep);
            const QString appImage = qEnvironmentVariable("APPIMAGE");
            QProcess::startDetached(!appImage.isEmpty() && QFileInfo::exists(appImage) ? appImage : QCoreApplication::applicationFilePath(), app.arguments().mid(1));
            QCoreApplication::exit(3);
        }, Qt::QueuedConnection);
    }
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) { new TextViewportSweep(window); new MoveCoalescer(window); }
    if (PerfProbe::wanted()) {
        auto *probe = new PerfProbe(qobject_cast<QQuickWindow *>(engine.rootObjects().first()), &program, &app);
        context->setContextProperty("perf", probe);
    }
    QVariantList files;
    const Qt::KeyboardModifiers held = QGuiApplication::queryKeyboardModifiers();
    int reset = held & Qt::AltModifier ? (held & Qt::ShiftModifier ? 2 : 1) : 0;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "open" && i == 1) continue;
        if (arg == "--reset") { reset = qMax(reset, 1); continue; }
        if (arg.startsWith(QLatin1String("--after-gpu-restart="))) continue;
        files.append(QFileInfo(arg).absoluteFilePath());
    }
    if (!files.isEmpty()) { engine.rootObjects().first()->setProperty("startedWithFile", true); project.openOrImport(files); }
    if (reset) engine.rootObjects().first()->setProperty("resetAtLaunch", reset);
    if (const QString script = qEnvironmentVariable("A1EDIT_SCRIPT"); !script.isEmpty()) {
        QFile file(script);
        QJsonParseError error{};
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
        const auto startSteps = [driver] {
            auto *ready = new QTimer(driver);
            auto waited = std::make_shared<QElapsedTimer>();
            waited->start(); ready->setInterval(100);
            QObject::connect(ready, &QTimer::timeout, driver, [driver, ready, waited] {
                if ((ProgramView::coldStart() || GpuRenderer::compiling()) && waited->elapsed() < 120'000) return;
                ready->stop(); ready->deleteLater(); driver->start();
            });
            ready->start();
        };
        if (project.opening()) {
            auto once = std::make_shared<QMetaObject::Connection>();
            *once = QObject::connect(&project, &Project::openFinished, driver, [once, startSteps] {
                QObject::disconnect(*once);
                startSteps();
            });
        } else { startSteps(); }
    }
    if (const QString shot = qEnvironmentVariable("A1EDIT_SCREENSHOT"); !shot.isEmpty()) {
        QTimer::singleShot(qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") > 0 ? qEnvironmentVariableIntValue("A1EDIT_SCREENSHOT_DELAY") : 2500,
                           &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) window->grabWindow().save(shot);
            QCoreApplication::exit(0);
        });
    }
    QTimer memoryWatch;
    memoryWatch.setInterval(500);
    QObject::connect(&memoryWatch, &QTimer::timeout, &app, [&] {
        const double used = Settings::usedRamGb(), allowed = prefs.availableRamGb(), free = Settings::freeSystemRamGb();
        const bool over = used > allowed * 0.85 || free < 0.5;
        const bool under = used < allowed * 0.70 && free > 1.0;
        if (!memoryPressure && over) {
            memoryPressure = true; applyPrefs();
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) {
                window->releaseResources(); ProgramView::trimGpuMemory(); window->update();
            }
            engine.collectGarbage();
            emit project.message(QObject::tr("A1Edit is using %1 GB of the %2 GB it may use; it's keeping fewer frames and pictures in memory.")
                                     .arg(used, 0, 'f', 1).arg(allowed, 0, 'f', 1));
        } else if (memoryPressure && under) { memoryPressure = false; applyPrefs(); }
    });
    memoryWatch.start();
    const int code = app.exec();
    QElapsedTimer quitClock;
    quitClock.start(); requestShutdown(); program.shutdownAudio(); source.shutdownAudio();
    exporter.cancel(); clipOps.cancel(); qDeleteAll(engine.rootObjects()); gestureWatch->setAfterDrag({});
    backgroundPool()->clear(); ioPool()->clear(); processPool()->clear();
    QThreadPool::globalInstance()->clear();
    PreviewCache::instance()->shutdown(); reframe::onAnalyzed({}); ff::endHardwareGuard(); Exporter::removePreviewFolder();
    auto remainingMs = [&] { return std::max(0, 800 - int(quitClock.elapsed())); };
    const bool poolsDone = backgroundPool()->waitForDone(remainingMs())
                           && ioPool()->waitForDone(remainingMs())
                           && processPool()->waitForDone(remainingMs());
    while (!mediaWarmup.isFinished() && remainingMs() > 0) QThread::msleep(15);
    if (!poolsDone || !mediaWarmup.isFinished()) {
        qWarning("Background workers or audio backend still busy after %lld ms at quit; exiting cleanly", quitClock.elapsed());
        std::fflush(nullptr);
        std::_Exit(code);
    }
    return code;
}

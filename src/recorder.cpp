#include "recorder.h"

#include <QtConcurrent/QtConcurrentRun>
#include "globalshortcut.h"
#include "loopback.h"
#include "recorderinput.h"

#include "effects.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QPermissions>
#include <QScreen>
#include <qpa/qplatformscreen.h>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QKeySequence>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTemporaryFile>

#ifdef A1EDIT_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#endif

#ifdef Q_OS_UNIX
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef Q_OS_MACOS
#include <CoreGraphics/CoreGraphics.h>
#endif
#ifdef Q_OS_LINUX
#include <linux/input.h>
#endif

namespace {

#ifdef A1EDIT_PORTAL
// One portal request: the reply comes as a Response signal on the
// request's own object, which this catches and hands on.
class PortalRequest : public QObject {
    Q_OBJECT
public:
    PortalRequest(const QString &handle, std::function<void(uint, const QVariantMap &)> done, QObject *parent)
        : QObject(parent), m_handle(handle), m_done(std::move(done))
    {
        QDBusConnection::sessionBus().connect("org.freedesktop.portal.Desktop", handle, "org.freedesktop.portal.Request",
                                              "Response", this, SLOT(onResponse(uint, QVariantMap)));
    }
    ~PortalRequest() override
    {
        QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request",
                                                 "Response", this, SLOT(onResponse(uint, QVariantMap)));
    }
public slots:
    void onResponse(uint response, const QVariantMap &results)
    {
        auto done = m_done;
        deleteLater();
        if (done)
            done(response, results);
    }
private:
    QString m_handle;
    std::function<void(uint, const QVariantMap &)> m_done;
};
#endif

QString pulseMonitor() { return QStringLiteral("@DEFAULT_MONITOR@"); }

}

QStringList Recorder::Files::all() const
{
    QStringList list;
    for (const QString &f : {screen, webcam, microphone, system})
        if (!f.isEmpty())
            list.append(f);
    return list;
}

Recorder::Recorder(Timeline *timeline, MediaPool *pool, QObject *parent)
    : QObject(parent), m_timeline(timeline), m_pool(pool)
{
    // ffmpeg's version is asked once, on a worker now, so start() doesn't
    // wait on it later on the GUI thread.
    (void)QtConcurrent::run([] { inputQueueOption(); });
    m_countdownTimer.setInterval(1000);
    connect(&m_countdownTimer, &QTimer::timeout, this, [this] {
        if (--m_countdown > 0) {
            emit tick();
            return;
        }
        m_countdownTimer.stop();
        emit tick();
        startSegment();
    });
    m_tickTimer.setInterval(200);
    connect(&m_tickTimer, &QTimer::timeout, this, &Recorder::tick);
    // 30 times a second: the cursor overlay eases between points, and 60
    // woke the GUI thread for nothing on a still pointer.
    m_cursorTimer.setInterval(33);
    connect(&m_cursorTimer, &QTimer::timeout, this, &Recorder::pollCursor);
    m_shortcut = new GlobalShortcut("stop-recording", tr("Stop screen recording"), this);
    connect(m_shortcut, &GlobalShortcut::activated, this, &Recorder::stopFromShortcut);
}

Recorder::~Recorder()
{
    // Quitting while recording: let ffmpeg finish its files (q writes the
    // index; GStreamer's -e turns an interrupt into end of stream) for a
    // bounded time, so the takes on disk stay playable, then tear down.
    if (m_gst && m_gst->state() != QProcess::NotRunning) {
#ifdef Q_OS_UNIX
        ::kill(pid_t(m_gst->processId()), SIGINT);
#endif
        m_gst->waitForFinished(5000);
    }
    if (m_ffmpeg && m_ffmpeg->state() != QProcess::NotRunning) {
        m_ffmpeg->write("q");
        m_ffmpeg->waitForFinished(10000);
    }
    cancel();
    if (m_warm && m_warm->state() != QProcess::NotRunning) {
        m_warm->kill();
        m_warm->waitForFinished(1000);
    }
}

// Worked out once (a PATH search each time it was read).
bool Recorder::available() const
{
    if (m_availableKnown)
        return m_available;
    m_availableKnown = true;
    m_available = [] {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            return false;
        if (defaultBackend() != "portal")
            return true;
#ifdef A1EDIT_PORTAL
        return !QStandardPaths::findExecutable("gst-launch-1.0").isEmpty();
#else
        return false;
#endif
    }();
    return m_available;
}

bool Recorder::systemAudioAvailable() const
{
    const QString b = defaultBackend();
    if (b == "windows" || b == "macos") {
        // WASAPI loopback on the default output (asked once: a COM call);
        // ScreenCaptureKit's audio on macOS 13 and later.
        static const bool output = Loopback::available();
        return output;
    }
    return b == "portal" || b == "x11";
}

QStringList Recorder::screenNames() const
{
    QStringList names;
    for (const QScreen *screen : QGuiApplication::screens())
        names.append(QString("%1 (%2×%3)").arg(screen->name()).arg(screen->size().width()).arg(screen->size().height()));
    return names;
}

bool Recorder::inputEvents() const
{
#ifdef Q_OS_LINUX
    for (const QFileInfo &info : QDir("/dev/input").entryInfoList({"event*"}, QDir::System))
        if (::access(info.filePath().toLocal8Bit().constData(), R_OK) == 0)
            return true;
#endif
    return false;
}

bool Recorder::webcamPresent() const
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return true; // found when a take starts
#else
    return QFileInfo::exists(m_options.webcamDevice);
#endif
}

double Recorder::elapsed() const { return recordingSeconds(); }

double Recorder::recordingSeconds() const
{
    return m_doneSeconds + (m_state == "recording" && m_segmentClock.isValid() ? m_segmentClock.elapsed() / 1000.0 : 0);
}

void Recorder::setState(const QString &state)
{
    if (state == m_state)
        return;
    m_state = state;
    // The stop key belongs to the take: held from the countdown until it
    // ends, so it never steals Ctrl+Shift+F10 from other apps otherwise.
    const bool live = state == "countdown" || state == "recording" || state == "paused";
    if (live && !m_shortcut->enabled())
        m_shortcut->enable();
    else if (!live && m_shortcut->enabled())
        m_shortcut->disable();
    emit stateChanged();
}

QString Recorder::stopShortcut() const { return m_shortcut->text(); }

QString Recorder::stopKey() const { return m_shortcut->key().sequence; }

bool Recorder::setStopKey(const QString &sequence)
{
    const QString before = stopKey();
    if (!m_shortcut->setKey(sequence))
        return false;
    if (stopKey() != before)
        emit stopKeyChanged();
    return true;
}

QString Recorder::keySequence(int key, int modifiers) const
{
    // Modifier keys alone aren't a sequence yet.
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta || key == 0)
        return {};
    return QKeySequence(QKeyCombination(Qt::KeyboardModifiers(modifiers & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier
                                                                           | Qt::MetaModifier)),
                                        Qt::Key(key)))
        .toString(QKeySequence::PortableText);
}

bool Recorder::stopKeyValid(const QString &sequence) const { return GlobalShortcut::parse(sequence).valid; }

QString Recorder::keyLabel(const QString &sequence) const { return GlobalShortcut::text(sequence); }

bool Recorder::keystrokeAccess() const { return recinput::canPollKeys(); }

QVariantList Recorder::windows() const
{
    QVariantList out;
    const QString backend = defaultBackend();
    if (backend != "x11" && backend != "windows")
        return out;
    for (const recinput::WindowInfo &w : recinput::windows())
        out.append(QVariantMap{{"id", w.id}, {"title", w.title}, {"width", w.rect.width()}, {"height", w.rect.height()}});
    return out;
}

QString Recorder::stopShortcutMethod() const
{
    if (m_shortcut->enabled())
        return m_shortcut->method();
    return m_inputs.isEmpty() ? QString() : QStringLiteral("input");
}

void Recorder::stopFromShortcut()
{
    if (m_state == "countdown")
        cancel();
    else if (m_state == "recording" || m_state == "paused")
        stop();
}

void Recorder::fail(const QString &message)
{
    m_error = message;
    cancel();
    emit failed(message);
}

// ---- Command lines --------------------------------------------------------------

Recorder::Files Recorder::segmentFiles(const Options &options, const QString &base, int segment)
{
    const QString suffix = segment >= 0 ? QString("-%1").arg(segment) : QString();
    Files files;
    files.screen = base + "-screen" + suffix + ".mp4";
    if (options.webcam)
        files.webcam = base + "-webcam" + suffix + ".mp4";
    if (options.microphone)
        files.microphone = base + "-mic" + suffix + ".m4a";
    // Windows and macOS record it themselves (WASAPI loopback,
    // ScreenCaptureKit) as WAV.
    if (options.systemAudio)
        files.system = base + "-system" + suffix
                     + ((options.backend == "windows" || options.backend == "macos") && !options.testSource && !options.testAudio
                            ? ".wav" : ".m4a");
    return files;
}

QStringList Recorder::gstArguments(const Options &o, unsigned node, const Files &files)
{
    // One Matroska stream on stdout: raw video, so nothing is lost before
    // ffmpeg encodes it, and every source on the pipeline's one clock.
    const QString rate = QString("framerate=%1/1").arg(qMax(1, o.fps));
    const QString video = " ! videoconvert ! videorate ! video/x-raw,format=I420," + rate
                          + " ! queue max-size-time=3000000000 max-size-buffers=0 max-size-bytes=0 ! mux.";
    const QString audio = " ! audioconvert ! audioresample ! audio/x-raw,rate=48000,channels=2 ! queue max-size-time=3000000000 ! mux.";
    QString line = "matroskamux name=mux streamable=true ! fdsink fd=1 ";
    line += o.testSource ? "videotestsrc is-live=true pattern=ball ! video/x-raw,width=640,height=360"
                         : QString("pipewiresrc fd=3 path=%1 do-timestamp=true keepalive-time=1000 always-copy=true").arg(node);
    line += video;
    if (!files.webcam.isEmpty())
        line += (o.testSource ? QString(" videotestsrc is-live=true pattern=smpte ! video/x-raw,width=320,height=240")
                              : QString(" v4l2src device=%1").arg(o.webcamDevice)) + video;
    if (!files.microphone.isEmpty())
        line += (o.testSource ? QString(" audiotestsrc is-live=true freq=440") : QString(" pulsesrc")) + audio;
    if (!files.system.isEmpty())
        line += (o.testSource ? QString(" audiotestsrc is-live=true freq=660") : QString(" pulsesrc device=") + pulseMonitor()) + audio;
    return QStringList{"-e", "-q"} + QProcess::splitCommand(line);
}

namespace {

// The crop to an area given in fractions of the picture, as an ffmpeg
// filter (empty for all of it).
QString cropFilter(const QRectF &f)
{
    if (f.isEmpty() || f == QRectF(0, 0, 1, 1))
        return {};
    return QString("crop=trunc(iw*%1/2)*2:trunc(ih*%2/2)*2:trunc(iw*%3):trunc(ih*%4),")
        .arg(f.width(), 0, 'g', 6).arg(f.height(), 0, 'g', 6).arg(f.x(), 0, 'g', 6).arg(f.y(), 0, 'g', 6);
}

// H.264 wants even sizes; a window can be any size.
QStringList videoOutput(const QString &crop)
{
    return {"-vf", crop + "scale=trunc(iw/2)*2:trunc(ih/2)*2", "-c:v", "libx264", "-preset", "veryfast", "-crf", "18",
            "-pix_fmt", "yuv420p"};
    // No +faststart: after `q` it rewrites the whole file to move the index
    // up front, which for a long or 4K take outlasts any stop timeout and
    // left the recording without an index. Players and A1Edit read the
    // index at the end just as well.
}

}

QStringList Recorder::ffmpegArguments(const Options &o, const Files &files)
{
    QStringList args{"-y", "-hide_banner", "-loglevel", "error", "-f", "matroska", "-i", "pipe:0"};
    const QStringList video = videoOutput({});
    const QStringList audio{"-c:a", "aac", "-b:a", "192k"};
    args << "-map" << "0:v:0" << videoOutput(cropFilter(o.area)) << files.screen;
    if (!files.webcam.isEmpty())
        args << "-map" << "0:v:1" << video << files.webcam;
    int a = 0;
    if (!files.microphone.isEmpty())
        args << "-map" << QString("0:a:%1").arg(a++) << audio << files.microphone;
    if (!files.system.isEmpty())
        args << "-map" << QString("0:a:%1").arg(a++) << audio << files.system;
    return args;
}

QStringList Recorder::nativeArguments(const Options &o, const Files &files)
{
    // stdin stays open: a "q" on it ends the take with every file finished.
    QStringList args{"-y", "-hide_banner", "-loglevel", "error"};
    const QString fps = QString::number(qMax(1, o.fps));
    const QRect r = o.captureRect;
    const QString size = QString("%1x%2").arg(r.width()).arg(r.height());
    const QString cursor = o.hideCursor ? "0" : "1";
    int inputs = 0;
    // Live inputs get room to queue while the encoder catches up.
    auto input = [&](const QStringList &in) {
        // Test sources (lavfi) run at their own rate, as devices do, not as
        // fast as they can be made.
        if (in.size() > 3 && in.at(1) == "lavfi" && !in.at(3).startsWith("ddagrab"))
            args << "-re";
        if (inputQueueOption())
            args << "-thread_queue_size" << "1024";
        args << in;
        return inputs++;
    };
    QString crop; // where the grabber can't read just the area
    int screen = -1, cam = -1, mic = -1, sys = -1;
    if (o.testSource) {
        screen = input({"-f", "lavfi", "-i", QString("testsrc2=size=%1:rate=%2").arg(size, fps)});
    } else if (o.backend == "x11" && !o.window.isEmpty()) {
        // The window wherever it goes, at its own size.
        screen = input({"-f", "x11grab", "-framerate", fps, "-draw_mouse", cursor, "-window_id",
                        QString::number(o.window.toULongLong(nullptr, 16)), "-i",
                        o.display.isEmpty() ? QString(":0") : o.display});
    } else if (o.backend == "windows" && !o.window.isEmpty()) {
        screen = input({"-f", "gdigrab", "-framerate", fps, "-draw_mouse", cursor, "-i", "title=" + o.windowTitle});
    } else if (o.backend == "x11") {
        screen = input({"-f", "x11grab", "-framerate", fps, "-draw_mouse", cursor, "-video_size", size, "-i",
                        QString("%1+%2,%3").arg(o.display.isEmpty() ? QString(":0") : o.display).arg(r.x()).arg(r.y())});
    } else if (o.backend == "windows" && o.ddaOutput >= 0 && o.monitor.contains(r)) {
        // Desktop Duplication: the GPU hands over changed frames, a few
        // percent of a core where gdigrab copies the whole desktop through
        // GDI each frame. Offsets are within its monitor.
        screen = input({"-f", "lavfi", "-i",
                        QString("ddagrab=output_idx=%1:framerate=%2:draw_mouse=%3:video_size=%4:offset_x=%5:offset_y=%6")
                            .arg(o.ddaOutput).arg(fps, cursor == "1" ? "1" : "0", size)
                            .arg(r.x() - o.monitor.x()).arg(r.y() - o.monitor.y())});
        crop = "hwdownload,format=bgra,";
    } else if (o.backend == "windows") {
        screen = input({"-f", "gdigrab", "-framerate", fps, "-draw_mouse", cursor, "-offset_x", QString::number(r.x()),
                        "-offset_y", QString::number(r.y()), "-video_size", size, "-i", "desktop"});
    } else if (o.backend == "macos") {
        // avfoundation reads whole screens.
        screen = input({"-f", "avfoundation", "-capture_cursor", cursor, "-capture_mouse_clicks", "0", "-framerate", fps,
                        "-pixel_format", "uyvy422", "-i", QString("Capture screen %1:none").arg(qMax(0, o.screen))});
        crop = cropFilter(o.area);
    }
    if (!files.webcam.isEmpty()) {
        if (o.testSource)
            cam = input({"-f", "lavfi", "-i", QString("testsrc=size=320x240:rate=%1").arg(fps)});
        else if (o.backend == "x11")
            cam = input({"-f", "v4l2", "-i", o.webcamDevice});
        else if (o.backend == "windows")
            cam = input({"-f", "dshow", "-i", "video=" + o.videoDevice});
        else if (o.backend == "macos")
            cam = input({"-f", "avfoundation", "-framerate", "30", "-i", "0:none"});
    }
    const bool tones = o.testSource || o.testAudio;
    if (!files.microphone.isEmpty()) {
        if (tones)
            mic = input({"-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000"});
        else if (o.backend == "x11")
            mic = input({"-f", "pulse", "-i", "default"});
        else if (o.backend == "windows")
            mic = input({"-f", "dshow", "-i", "audio=" + o.audioDevice});
        else if (o.backend == "macos")
            mic = input({"-f", "avfoundation", "-i", "none:0"});
    }
    if (!files.system.isEmpty()) {
        if (tones)
            sys = input({"-f", "lavfi", "-i", "sine=frequency=660:sample_rate=48000"});
        else if (o.backend == "x11")
            sys = input({"-f", "pulse", "-i", pulseMonitor()});
    }
    const QStringList audio{"-c:a", "aac", "-b:a", "192k", "-ac", "2"};
    if (screen >= 0)
        args << "-map" << QString("%1:v").arg(screen) << videoOutput(crop) << files.screen;
    if (cam >= 0)
        args << "-map" << QString("%1:v").arg(cam) << videoOutput({}) << files.webcam;
    if (mic >= 0)
        args << "-map" << QString("%1:a").arg(mic) << audio << files.microphone;
    if (sys >= 0)
        args << "-map" << QString("%1:a").arg(sys) << audio << files.system;
    return args;
}

int Recorder::ffmpegMajor(const QString &versionText)
{
    // "ffmpeg version 8.0.1 ...", "ffmpeg version n7.1 ...", or a git
    // build ("N-12345-g...") taken as the newest.
    const QRegularExpressionMatch m = QRegularExpression(QStringLiteral("ffmpeg version n?(\\d+)\\.")).match(versionText);
    if (m.hasMatch())
        return m.captured(1).toInt();
    return versionText.contains(QLatin1String("ffmpeg version N-")) ? 99 : 0;
}

bool Recorder::inputQueueOption()
{
    // ffmpeg 8 dropped -thread_queue_size as an input option (it's a
    // muxer one there, and ffmpeg refuses it before an -i); older ones
    // want it for live inputs. Asked once per run.
    static const bool wanted = [] {
        QProcess version;
        version.start(QStringLiteral("ffmpeg"), {QStringLiteral("-hide_banner"), QStringLiteral("-version")});
        if (!version.waitForFinished(3000))
            return true;
        const int major = ffmpegMajor(QString::fromLocal8Bit(version.readAllStandardOutput()));
        return major == 0 || major < 8;
    }();
    return wanted;
}

bool Recorder::hasDdagrab(const QString &help)
{
    return help.contains("output_idx") && !help.contains("Unknown filter");
}

QString Recorder::defaultBackend(const QString &platform)
{
#if defined(Q_OS_WIN)
    Q_UNUSED(platform);
    return "windows";
#elif defined(Q_OS_MACOS)
    Q_UNUSED(platform);
    return "macos";
#else
    const QString name = platform.isEmpty() ? QGuiApplication::platformName() : platform;
    return name == "xcb" ? "x11" : "portal";
#endif
}

QRect Recorder::areaPixels(const QRect &screen, const QRectF &f)
{
    const QRectF part = f.isEmpty() ? QRectF(0, 0, 1, 1) : f.intersected(QRectF(0, 0, 1, 1));
    int w = qMax(16, int(std::lround(part.width() * screen.width())) & ~1);
    int h = qMax(16, int(std::lround(part.height() * screen.height())) & ~1);
    w = qMin(w, screen.width() & ~1);
    h = qMin(h, screen.height() & ~1);
    const int x = qBound(0, int(std::lround(part.x() * screen.width())), screen.width() - w);
    const int y = qBound(0, int(std::lround(part.y() * screen.height())), screen.height() - h);
    return QRect(screen.x() + x, screen.y() + y, w, h);
}

void Recorder::parseDshowDevices(const QString &listing, QString *video, QString *audio)
{
    // [dshow @ 0x..] "Integrated Camera" (video)
    // [dshow @ 0x..]   Alternative name "@device_pnp_..."
    static const QRegularExpression line(R"re("([^"]+)"\s*\((video|audio)\))re");
    for (const QString &l : listing.split('\n')) {
        const QRegularExpressionMatch m = line.match(l);
        if (!m.hasMatch() || l.contains("Alternative name"))
            continue;
        QString *out = m.captured(2) == "video" ? video : audio;
        if (out && out->isEmpty())
            *out = m.captured(1);
    }
}

QString Recorder::keyName(int code)
{
    static const QHash<int, QString> names = [] {
        QHash<int, QString> n;
        const char *row1 = "QWERTYUIOP", *row2 = "ASDFGHJKL", *row3 = "ZXCVBNM";
        for (int i = 0; row1[i]; ++i)
            n.insert(16 + i, QString(QChar(row1[i])));
        for (int i = 0; row2[i]; ++i)
            n.insert(30 + i, QString(QChar(row2[i])));
        for (int i = 0; row3[i]; ++i)
            n.insert(44 + i, QString(QChar(row3[i])));
        for (int i = 1; i <= 9; ++i)
            n.insert(1 + i, QString::number(i));
        n.insert(11, "0");
        for (int i = 0; i < 10; ++i)
            n.insert(59 + i, QString("F%1").arg(i + 1));
        n.insert(87, "F11");
        n.insert(88, "F12");
        const QList<QPair<int, QString>> named{{1, "Esc"}, {12, "-"}, {13, "="}, {14, "Backspace"}, {15, "Tab"}, {26, "["}, {27, "]"},
                                               {28, "Enter"}, {39, ";"}, {40, "'"}, {41, "`"}, {43, "\\"}, {51, ","}, {52, "."},
                                               {53, "/"}, {57, "Space"}, {102, "Home"}, {103, "Up"}, {104, "Page Up"}, {105, "Left"},
                                               {106, "Right"}, {107, "End"}, {108, "Down"}, {109, "Page Down"}, {110, "Insert"},
                                               {111, "Delete"}, {96, "Enter"}};
        for (const auto &p : named)
            n.insert(p.first, p.second);
        return n;
    }();
    return names.value(code);
}

bool Recorder::join(const QStringList &segments, const QString &out)
{
    if (segments.isEmpty())
        return false;
    QFile::remove(out);
    if (segments.size() == 1)
        return QFile::rename(segments.first(), out);
    QTemporaryFile list(QDir::tempPath() + "/a1edit-join-XXXXXX.txt");
    if (!list.open())
        return false;
    for (const QString &s : segments)
        list.write(QString("file '%1'\n").arg(QString(s).replace("'", "'\\''")).toUtf8());
    list.flush();
    QProcess ffmpeg;
    ffmpeg.start("ffmpeg", {"-y", "-hide_banner", "-loglevel", "error", "-f", "concat", "-safe", "0", "-i", list.fileName(), "-c", "copy", out});
    // A crash or a timeout is a failure too, and its half-written output
    // goes (the segments stay, so nothing recorded is lost).
    const bool finished = ffmpeg.waitForFinished(10 * 60 * 1000);
    if (!finished) {
        ffmpeg.kill();
        ffmpeg.waitForFinished(2000);
    }
    if (!finished || ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
        QFile::remove(out);
        return false;
    }
    for (const QString &s : segments)
        QFile::remove(s);
    return true;
}

// ---- Start, pause, stop ------------------------------------------------------------

bool Recorder::start(const QVariantMap &map)
{
    if (m_state != "idle")
        return false;
    Options o;
    o.microphone = map.value("microphone", o.microphone).toBool();
    o.systemAudio = map.value("systemAudio", o.systemAudio).toBool();
    o.webcam = map.value("webcam", o.webcam).toBool();
    o.sidecar = map.value("sidecar", o.sidecar).toBool();
    o.hideCursor = map.value("hideCursor", o.hideCursor).toBool() && o.sidecar;
    o.countdown = qBound(0, map.value("countdown", o.countdown).toInt(), 10);
    o.testSource = map.value("testSource", false).toBool();
    o.testAudio = map.value("testAudio", false).toBool();
    o.backend = map.value("backend").toString();
    if (o.backend.isEmpty())
        o.backend = defaultBackend();
    o.area = map.value("area").toRectF();
    o.pickArea = map.value("pickArea", false).toBool() && o.area.isEmpty();
    o.screen = map.value("screen", -1).toInt();
    o.display = map.value("display", qEnvironmentVariable("DISPLAY")).toString();
    if ((o.backend == "windows" || o.backend == "macos") && !o.testSource && !o.testAudio && !systemAudioAvailable())
        o.systemAudio = false; // no loopback here
    o.window = map.value("window").toString();
    if (!o.window.isEmpty()) {
        if (o.backend != "x11" && o.backend != "windows") {
            fail(tr("Recording one window needs X11 or Windows; pick the window from the desktop's picker instead"));
            return false;
        }
        o.area = {};
        o.pickArea = false;
    }
    if (map.contains("stopKey"))
        setStopKey(map.value("stopKey").toString());
    // macOS reads keystrokes only with Input Monitoring: ask (the system's
    // prompt, shown once; the take still records without them).
    if (o.sidecar && o.backend == "macos" && !o.testSource)
        recinput::requestKeyAccess();
    o.folder = map.value("folder").toString();
    if (o.folder.isEmpty()) {
        const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        o.folder = (movies.isEmpty() ? QDir::homePath() : movies) + "/A1Edit Recordings";
    }
    if (!QDir().mkpath(o.folder)) {
        fail(tr("Can't write recordings to %1").arg(o.folder));
        return false;
    }
    m_options = o;
    m_error.clear();
    m_segments.clear();
    m_doneSeconds = 0;
    m_sidecar = {};
    m_streamRect = {};
    m_screenLogical = m_screenNative = {};
    m_captureRect = {};
    m_areaScreen = -1;
    m_base = o.folder + "/" + tr("Recording %1").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd 'at' HH.mm.ss"));
    if (native()) {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty()) {
            fail(tr("Recording needs ffmpeg"));
            return false;
        }
        // The screen: its rectangle as Qt places it and in the pixels the
        // grabber reads.
        const QList<QScreen *> screens = QGuiApplication::screens();
        QScreen *screen = o.screen >= 0 && o.screen < screens.size() ? screens.at(o.screen) : QGuiApplication::primaryScreen();
        m_areaScreen = screen ? int(screens.indexOf(screen)) : -1;
        m_options.screen = qMax(0, m_areaScreen);
        const QRect given = map.value("screenRect").toRect();
        if (!given.isEmpty()) {
            m_screenLogical = m_screenNative = given;
        } else if (screen) {
            m_screenLogical = screen->geometry();
            const double dpr = screen->devicePixelRatio();
            if (o.backend == "macos")
                m_screenNative = QRect(QPoint(0, 0), (QSizeF(m_screenLogical.size()) * dpr).toSize());
            else if (screen->handle())
                m_screenNative = screen->handle()->geometry();
            else
                m_screenNative = QRect((QPointF(m_screenLogical.topLeft()) * dpr).toPoint(), (QSizeF(m_screenLogical.size()) * dpr).toSize());
        }
        if (m_screenNative.isEmpty()) {
            fail(tr("There is no screen to record"));
            return false;
        }
        withPermissions([this] { startNative(); });
        return true;
    }
    if (o.testSource) {
        m_streamRect = QRectF(0, 0, 640, 360);
        m_screenLogical = m_screenNative = m_streamRect.toRect();
        if (m_options.pickArea) {
            askArea();
            return true;
        }
        afterArea();
        return true;
    }
    if (!available()) {
        fail(tr("Recording needs GStreamer (gst-launch-1.0) and ffmpeg"));
        return false;
    }
    withPermissions([this] { openPortal(); });
    return true;
}

void Recorder::withPermissions(const std::function<void()> &then)
{
    // macOS asks before anything may read the screen, microphone or camera
    // (and Windows has the last two as privacy settings). The answer comes
    // later the first time, so this goes on from there.
    QPointer<Recorder> self(this);
    auto again = [self, then](const QPermission &) {
        if (self)
            self->withPermissions(then);
    };
#ifdef Q_OS_MACOS
    if (!m_options.testSource && !CGPreflightScreenCaptureAccess()) {
        CGRequestScreenCaptureAccess();
        fail(tr("Allow A1Edit to record the screen in System Settings, Privacy & Security, Screen & System Audio "
                "Recording, then record again"));
        return;
    }
#endif
#if QT_CONFIG(permissions)
    if (qApp && !m_options.testSource) {
        if (m_options.microphone && !m_options.testAudio) {
            QMicrophonePermission mic;
            switch (qApp->checkPermission(mic)) {
            case Qt::PermissionStatus::Undetermined:
                qApp->requestPermission(mic, this, again);
                return;
            case Qt::PermissionStatus::Denied:
                fail(tr("A1Edit may not use the microphone: allow it in the system's privacy settings, or record "
                        "without it"));
                return;
            case Qt::PermissionStatus::Granted:
                break;
            }
        }
        if (m_options.webcam) {
            QCameraPermission camera;
            switch (qApp->checkPermission(camera)) {
            case Qt::PermissionStatus::Undetermined:
                qApp->requestPermission(camera, this, again);
                return;
            case Qt::PermissionStatus::Denied:
                fail(tr("A1Edit may not use the camera: allow it in the system's privacy settings, or record without "
                        "the webcam"));
                return;
            case Qt::PermissionStatus::Granted:
                break;
            }
        }
    }
#else
    Q_UNUSED(again);
#endif
    then();
}

void Recorder::startNative()
{
    if (!m_options.window.isEmpty()) {
        // One window: the grabber follows it, the sidecar maps into it.
        if (m_options.backend == "x11")
            recinput::useDisplay(m_options.display);
        const recinput::WindowInfo w = recinput::window(m_options.window);
        if (w.id.isEmpty() || w.rect.isEmpty()) {
            fail(tr("That window has closed"));
            return;
        }
        m_options.windowTitle = w.title;
        m_options.captureRect = w.rect;
        m_captureRect = QRectF(w.rect);
        prepare();
        beginCountdown();
        return;
    }
    if (m_options.pickArea && m_options.area.isEmpty()) {
        askArea();
        return;
    }
    afterArea();
}

void Recorder::askArea()
{
    setState("area");
    emit areaRequested();
}

void Recorder::setArea(const QRectF &area)
{
    if (m_state != "area")
        return;
    if (!area.isEmpty() && !m_screenLogical.isEmpty()) {
        const QRectF s(m_screenLogical);
        m_options.area = QRectF((area.x() - s.x()) / s.width(), (area.y() - s.y()) / s.height(), area.width() / s.width(),
                                area.height() / s.height())
                             .intersected(QRectF(0, 0, 1, 1));
    }
    afterArea();
}

void Recorder::afterArea()
{
    // The rectangle recorded, in the capture's pixels: what the grabber
    // reads natively, the part of the monitor the portal's stream is
    // cropped to otherwise. The sidecar's positions are in it.
    if (m_screenNative.isEmpty()) {
        // A window from the portal: no place on the desktop, so no area
        // and no cursor path.
        m_options.area = {};
        m_captureRect = {};
        openRemote();
        return;
    }
    const QRect pixels = areaPixels(m_screenNative, m_options.area);
    m_options.captureRect = pixels;
    m_captureRect = native() ? QRectF(pixels)
                   : m_options.area.isEmpty() ? QRectF(m_screenNative)
                   : QRectF(m_screenNative.x() + m_options.area.x() * m_screenNative.width(),
                            m_screenNative.y() + m_options.area.y() * m_screenNative.height(),
                            m_options.area.width() * m_screenNative.width(), m_options.area.height() * m_screenNative.height());
    if (!native() && !m_options.testSource) {
        openRemote();
        return;
    }
    prepare();
    beginCountdown();
}

void Recorder::prepare()
{
    if (m_warm)
        return;
    if (defaultBackend() == "windows") {
        // The DirectShow webcam and microphone, by name (half a second).
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            return;
        m_warm = new QProcess(this);
        m_warm->setProcessChannelMode(QProcess::MergedChannels);
        // Then whether this ffmpeg has Desktop Duplication (ddagrab, 6.0
        // and later, with D3D11). The same process object runs both, so a
        // countdown waiting on it waits for both.
        connect(m_warm, &QProcess::finished, this, [this] {
            const QString out = QString::fromLocal8Bit(m_warm->readAll());
            if (!m_ddaChecked) {
                m_ddaChecked = true;
                parseDshowDevices(out, &m_dshowVideo, &m_dshowAudio);
                m_warm->start("ffmpeg", {"-hide_banner", "-h", "filter=ddagrab"});
            } else {
                m_ddagrab = hasDdagrab(out);
            }
        });
        m_warm->start("ffmpeg", {"-hide_banner", "-list_devices", "true", "-f", "dshow", "-i", "dummy"});
        return;
    }
    if (defaultBackend() != "portal" || QStandardPaths::findExecutable("gst-inspect-1.0").isEmpty())
        return;
    m_warm = new QProcess(this);
    m_warm->setProcessChannelMode(QProcess::MergedChannels);
    m_warm->start("gst-inspect-1.0", {"matroskamux"});
}

void Recorder::beginCountdown()
{
    if (m_warm && m_warm->state() != QProcess::NotRunning && m_state != "countdown") {
        m_countdown = qMax(1, m_options.countdown);
        setState("countdown");
        emit tick();
        connect(m_warm, &QProcess::finished, this, [this] {
            if (m_state == "countdown")
                beginCountdown();
        });
        return;
    }
    m_countdown = m_options.countdown;
    if (m_countdown <= 0) {
        startSegment();
        return;
    }
    setState("countdown");
    emit tick();
    m_countdownTimer.start();
}

void Recorder::startSegment()
{
    if (native()) {
        startNativeSegment();
        return;
    }
    const Files files = segmentFiles(m_options, m_base, m_segments.size());
    auto *gst = new QProcess(this);
    auto *ffmpeg = new QProcess(this);
    gst->setStandardOutputProcess(ffmpeg);
    gst->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
    // The PipeWire remote goes to the child as fd 3, where pipewiresrc
    // looks for it.
    if (m_fd >= 0) {
        const int fd = m_fd;
        gst->setChildProcessModifier([fd] {
            if (fd == 3)
                ::fcntl(3, F_SETFD, 0);
            else
                ::dup2(fd, 3);
        });
    }
#endif
    connect(gst, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (m_state != "recording")
            return;
        // Never started: nothing to keep. A crash or error mid-take ends
        // the segment cleanly and keeps what was recorded.
        if (error == QProcess::FailedToStart) {
            fail(tr("The screen capture stopped: %1").arg(m_gst ? m_gst->errorString() : QString()));
            return;
        }
        m_error = tr("The screen capture stopped: %1").arg(m_gst ? m_gst->errorString() : QString());
        stop();
    });
    connect(gst, &QProcess::finished, this, [this, gst](int code) {
        // Ending on its own while recording (the portal stream closed, a
        // device went away): keep what was recorded.
        if (m_state == "recording" && gst == m_gst) {
            if (code != 0)
                m_error = QString::fromLocal8Bit(gst->readAllStandardError()).trimmed();
            stop();
        }
    });
    m_gst = gst;
    m_ffmpeg = ffmpeg;
    ffmpeg->start("ffmpeg", ffmpegArguments(m_options, files));
    gst->start("gst-launch-1.0", gstArguments(m_options, m_node, files));
    m_segments.append(files);
    beginSegment();
}

void Recorder::beginSegment()
{
    m_segmentClock.start();
    setState("recording");
    m_tickTimer.start();
    if (m_options.sidecar) {
        startInput();
        if (native() && m_inputs.isEmpty()) {
            // No /dev/input: the platform's own key and button state.
            m_keys = std::make_unique<recinput::KeyPoller>();
            const GlobalShortcut::Key &key = m_shortcut->key();
            m_keys->setStop(key.x11Keysym, key.windowsKey, key.macKey, key.inputMods);
            m_buttons = recinput::buttons();
        }
        if (!native() && !m_captureRect.isEmpty() && qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
            && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE", Qt::CaseInsensitive)) {
            // KDE on Wayland: KWin tells the pointer through a script.
            m_kwin = new recinput::KWinCursor(this);
            connect(m_kwin, &recinput::KWinCursor::moved, this, [this](QPointF p) { cursorAt(toCapture(p)); });
            if (!m_kwin->start()) {
                m_kwin->deleteLater();
                m_kwin = nullptr;
            }
        }
        m_cursorTimer.start();
    }
}

void Recorder::startNativeSegment()
{
    if (m_segments.isEmpty() && m_options.backend == "windows" && !m_options.testSource) {
        // The screen through Desktop Duplication where it can be.
        m_options.ddaOutput = m_ddagrab && !m_ddaFailed && m_options.window.isEmpty() && qEnvironmentVariableIsEmpty("A1EDIT_GDIGRAB")
                                  ? recinput::dxgiOutput(m_screenNative, &m_options.monitor)
                                  : -1;
        // Devices that aren't there are left out of the take.
        m_options.videoDevice = m_dshowVideo;
        m_options.audioDevice = m_dshowAudio;
        if (m_dshowVideo.isEmpty())
            m_options.webcam = false;
        if (m_dshowAudio.isEmpty() && !m_options.testAudio)
            m_options.microphone = false;
    }
    if (m_options.backend == "x11")
        recinput::useDisplay(m_options.display);
    if (!m_options.window.isEmpty() && !m_segments.isEmpty()) {
        // Moved while paused: the sidecar follows (the size is the take's).
        const recinput::WindowInfo w = recinput::window(m_options.window);
        if (w.id.isEmpty()) {
            fail(tr("That window has closed"));
            return;
        }
        m_captureRect.moveTopLeft(w.rect.topLeft());
    }
    const Files files = segmentFiles(m_options, m_base, m_segments.size());
    auto *ffmpeg = new QProcess(this);
    ffmpeg->setProcessChannelMode(QProcess::SeparateChannels);
    connect(ffmpeg, &QProcess::errorOccurred, this, [this, ffmpeg](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && ffmpeg == m_ffmpeg && m_state == "recording")
            fail(tr("The screen capture didn't start: %1").arg(ffmpeg->errorString()));
    });
    connect(ffmpeg, &QProcess::finished, this, [this, ffmpeg](int code) {
        // Ending on its own (a device went away, the grab failed): keep
        // what was recorded and say why.
        if (m_state == "recording" && ffmpeg == m_ffmpeg) {
            // Desktop Duplication refused at the start (a remote session,
            // a GPU without it): the take starts over with GDI, for good.
            if (code != 0 && m_options.ddaOutput >= 0 && m_segments.size() == 1 && m_segmentClock.isValid()
                && m_segmentClock.elapsed() < 5000) {
                qWarning("ddagrab failed, recording with gdigrab: %s", ffmpeg->readAllStandardError().constData());
                m_ddaFailed = true;
                m_options.ddaOutput = -1;
                if (m_loopback)
                    m_loopback->stop();
                const Files dropped = m_segments.takeLast();
                for (const QString &f : {dropped.screen, dropped.webcam, dropped.microphone, dropped.system})
                    if (!f.isEmpty())
                        QFile::remove(f);
                m_cursorTimer.stop();
                stopInput();
                m_keys.reset();
                m_segmentClock.invalidate();
                m_sidecar = {};
                m_ffmpeg = nullptr;
                ffmpeg->deleteLater();
                startNativeSegment();
                return;
            }
            if (code != 0)
                m_error = QString::fromLocal8Bit(ffmpeg->readAllStandardError()).trimmed();
            stop();
        }
    });
    m_gst = nullptr;
    m_ffmpeg = ffmpeg;
    ffmpeg->start("ffmpeg", nativeArguments(m_options, files));
    Files kept = files;
    if (!files.system.isEmpty() && files.system.endsWith(".wav")) {
        // What the computer plays, from WASAPI; a take goes on without it
        // if the output can't be opened.
        if (!m_loopback)
            m_loopback = std::make_unique<Loopback>();
        if (!m_loopback->start(files.system)) {
            qWarning("System audio: the output device couldn't be recorded");
            kept.system.clear();
        }
    }
    m_segments.append(kept);
    beginSegment();
}

void Recorder::endSegment(const std::function<void()> &then)
{
    if (m_loopback)
        m_loopback->stop();
    m_cursorTimer.stop();
    stopInput();
    m_doneSeconds += m_segmentClock.isValid() ? m_segmentClock.elapsed() / 1000.0 : 0;
    m_segmentClock.invalidate();
    QPointer<QProcess> gst = m_gst, ffmpeg = m_ffmpeg;
    m_gst = nullptr;
    m_ffmpeg = nullptr;
    if (!gst && ffmpeg && ffmpeg->state() != QProcess::NotRunning) {
        // Native: q finishes every file; one that won't stop is ended.
        ffmpeg->disconnect(this);
        connect(ffmpeg, &QProcess::finished, this, [ffmpeg, then] {
            then();
            if (ffmpeg)
                ffmpeg->deleteLater();
        });
        ffmpeg->write("q");
        // Only a last resort: finishing writes the index, which takes a
        // while on a long take, and a kill mid-write ruins the file.
        QTimer::singleShot(120000, ffmpeg, [ffmpeg] {
            if (ffmpeg && ffmpeg->state() != QProcess::NotRunning)
                ffmpeg->kill();
        });
        return;
    }
    if (!gst) {
        if (ffmpeg)
            ffmpeg->deleteLater();
        then();
        return;
    }
    // Ends the stream cleanly (gst-launch -e sends EOS on SIGINT), so the
    // last frames reach ffmpeg and both files are finished.
    auto done = [gst, ffmpeg, then] {
        if (ffmpeg && ffmpeg->state() != QProcess::NotRunning) {
            QObject::connect(ffmpeg, &QProcess::finished, ffmpeg, [ffmpeg, gst, then] {
                then();
                ffmpeg->deleteLater();
                if (gst)
                    gst->deleteLater();
            });
            return;
        }
        then();
        if (ffmpeg)
            ffmpeg->deleteLater();
        if (gst)
            gst->deleteLater();
    };
    gst->disconnect(this);
    if (gst->state() == QProcess::NotRunning) {
        done();
        return;
    }
    connect(gst, &QProcess::finished, this, [done] { done(); });
#ifdef Q_OS_UNIX
    // Never pid 0: that would signal this whole process group, the editor
    // included.
    if (const qint64 pid = gst->processId(); pid > 0)
        ::kill(pid_t(pid), SIGINT);
    else
        gst->terminate();
#else
    gst->terminate();
#endif
    // A pipeline that won't stop in time is ended.
    QTimer::singleShot(8000, gst, [gst] {
        if (gst && gst->state() != QProcess::NotRunning)
            gst->kill();
    });
}

void Recorder::pause()
{
    if (m_state != "recording")
        return;
    setState("finishing");
    endSegment([this] {
        setState("paused");
        emit tick();
    });
}

void Recorder::resume()
{
    if (m_state != "paused")
        return;
#ifdef Q_OS_UNIX
    if (m_fd >= 0) {
        // pipewiresrc closed its connection with the last segment: ask for
        // a fresh one on the same session.
        ::close(m_fd);
        m_fd = -1;
    }
#endif
    if (m_options.testSource || m_session.isEmpty()) {
        startSegment();
        return;
    }
    setState("finishing");
    openRemote();
}

void Recorder::stop()
{
    if (m_state == "countdown") {
        m_countdownTimer.stop();
        cancel();
        return;
    }
    if (m_state != "recording" && m_state != "paused")
        return;
    setState("finishing");
    endSegment([this] { finish(); });
}

void Recorder::cancel()
{
    m_countdownTimer.stop();
    m_tickTimer.stop();
    m_cursorTimer.stop();
    stopInput();
    // Killed without waiting on the GUI thread (up to two seconds each);
    // each process goes once it has ended.
    for (QProcess *p : {m_gst.data(), m_ffmpeg.data()})
        if (p) {
            p->disconnect(this);
            if (p->state() == QProcess::NotRunning) {
                p->deleteLater();
                continue;
            }
            connect(p, &QProcess::finished, p, &QObject::deleteLater);
            p->kill();
        }
    m_gst = nullptr;
    m_ffmpeg = nullptr;
#ifdef A1EDIT_PORTAL
    if (!m_session.isEmpty()) {
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", m_session,
                                                                               "org.freedesktop.portal.Session", "Close"));
        m_session.clear();
    }
#endif
#ifdef Q_OS_UNIX
    if (m_fd >= 0)
        ::close(m_fd);
#endif
    m_fd = -1;
    if (m_hypr) {
        m_hypr->deleteLater();
        m_hypr = nullptr;
    }
    setState("idle");
}

void Recorder::finish()
{
    m_tickTimer.stop();
    // Join each source's segments into one file. Probing the segments and
    // ffmpeg's concat take seconds to minutes, so they run on a worker and
    // the rest comes back here.
    const Files final = segmentFiles(m_options, m_base, -1);
    const QVector<Files> segments = m_segments;
    QPointer<Recorder> self(this);
    (void)QtConcurrent::run([self, final, segments] {
        auto collect = [&](QString Files::*member) {
            QStringList list;
            // A segment stopped before anything reached it is left out.
            for (const Files &f : segments)
                if (!(f.*member).isEmpty() && QFileInfo(f.*member).size() > 0 && MediaInfo::probe(f.*member).durationUs > 0)
                    list.append(f.*member);
            return list;
        };
        Files joined;
        // Tracks that had something recorded but couldn't be joined: the
        // take is placed without them, so the user is told (the segments
        // stay on disk).
        QStringList lost;
        auto joinTrack = [&](QString Files::*member, const QString &label) {
            if ((final.*member).isEmpty())
                return;
            const QStringList parts = collect(member);
            if (join(parts, final.*member))
                joined.*member = final.*member;
            else if (!parts.isEmpty())
                lost.append(label + " (" + QFileInfo(parts.first()).absolutePath() + ")");
        };
        joinTrack(&Files::screen, QStringLiteral("screen"));
        joinTrack(&Files::webcam, QObject::tr("webcam"));
        joinTrack(&Files::microphone, QObject::tr("microphone"));
        joinTrack(&Files::system, QObject::tr("system audio"));
        QMetaObject::invokeMethod(qApp, [self, joined, lost] {
            if (self && self->m_state == "finishing")
                self->finishJoined(joined, lost);
        }, Qt::QueuedConnection);
    });
}

void Recorder::finishJoined(const Files &joined, const QStringList &lost)
{
    if (joined.screen.isEmpty()) {
        const QString error = m_error;
        cancel();
        m_error = error.isEmpty() ? tr("Nothing was recorded") : error;
        emit stateChanged();
        emit failed(m_error);
        return;
    }
    if (m_options.sidecar && !m_sidecar.moves.isEmpty() && !m_captureRect.isEmpty()) {
        m_sidecar.width = m_captureRect.width();
        m_sidecar.height = m_captureRect.height();
        screenfx::writeSidecar(joined.screen, m_sidecar);
    }
    cancel();
    const int sequence = place(m_timeline, m_pool, joined, QFileInfo(m_base).fileName());
    emit finished(sequence, joined.screen);
    if (!lost.isEmpty())
        emit warning(tr("Placed without: %1. Its recorded pieces are still on disk.").arg(lost.join(", ")));
}

int Recorder::place(Timeline *timeline, MediaPool *pool, const Files &files, const QString &name)
{
    if (!timeline || !pool || files.screen.isEmpty())
        return 0;
    for (const QString &f : files.all())
        pool->addNow(f);
    const MediaInfo info = MediaInfo::probe(files.screen);
    if (info.width <= 0 || info.height <= 0)
        return 0;
    const double fps = info.fps() > 1 ? info.fps() : 30;
    const int sequence = timeline->newSequence(name, info.width, info.height, int(std::lround(fps * 1000)), 1000, 3, 3);
    const QVariantList screen = timeline->placeMedia(files.screen, 0, 0, false, -1, -1, 0, 1);
    const int screenId = screen.isEmpty() ? 0 : screen.first().toInt();
    if (!files.webcam.isEmpty()) {
        const QVariantList cam = timeline->placeMedia(files.webcam, 0, 1, false, -1, -1, 0, 1);
        if (!cam.isEmpty())
            timeline->addEffect({cam.first()}, "webcamBubble");
    }
    // Audio tracks come after the three video ones.
    if (!files.microphone.isEmpty())
        timeline->placeMedia(files.microphone, 0, 3, false, -1, -1, 0, 2);
    if (!files.system.isEmpty())
        timeline->placeMedia(files.system, 0, 4, false, -1, -1, 0, 2);
    if (screenId) {
        const screenfx::Sidecar &data = screenfx::sidecar(files.screen);
        timeline->editWith(QObject::tr("Screen Recording Look"), [&](TimelineState &state) {
            Clip *clip = state.find(screenId);
            if (!clip)
                return;
            state.addEffect(screenId, "screenCanvas");
            if (!data.valid())
                return;
            state.addEffect(screenId, "cursorFx");
            if (!data.keys.isEmpty())
                state.addEffect(screenId, "keystrokes");
            const QVector<screenfx::ZoomBlock> blocks = screenfx::autoZoomFromEvents(data, state.fps(), 2);
            if (!blocks.isEmpty() && state.addEffect(screenId, "smartZoom"))
                screenfx::setZoomBlocks(*state.find(screenId)->effect("smartZoom"), blocks);
        });
    }
    return sequence;
}

// ---- The portal ----------------------------------------------------------------------

void Recorder::portalCall(const QString &method, const QVariantList &arguments, const std::function<void(const QVariantMap &)> &next)
{
#ifdef A1EDIT_PORTAL
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString token = QString("a1rec%1_%2").arg(++m_requests).arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    const QString handle = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    QPointer<Recorder> self(this);
    new PortalRequest(handle, [self, next, method](uint response, const QVariantMap &results) {
        if (!self || self->m_state == "idle")
            return;
        if (response == 1) {
            self->cancel(); // the picker was closed
            return;
        }
        if (response != 0) {
            self->fail(tr("The screen sharing request failed (%1)").arg(method));
            return;
        }
        next(results);
    }, this);
    QVariantList args = arguments;
    QVariantMap options = args.takeLast().toMap();
    options.insert("handle_token", token);
    args.append(options);
    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.ScreenCast", method);
    message.setArguments(args);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 10 * 60 * 1000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, method] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError())
            fail(tr("Screen recording isn't available here (%1: %2)").arg(method, reply.error().message()));
    });
#else
    Q_UNUSED(method);
    Q_UNUSED(arguments);
    Q_UNUSED(next);
    fail(tr("Screen recording isn't available on this system yet"));
#endif
}

void Recorder::openPortal()
{
#ifdef A1EDIT_PORTAL
    if (!QDBusConnection::sessionBus().isConnected()) {
        fail(tr("No D-Bus session, so no screen recording"));
        return;
    }
    setState("selecting");
    const QString sessionToken = QString("a1session%1").arg(QRandomGenerator::global()->generate());
    portalCall("CreateSession", {QVariantMap{{"session_handle_token", sessionToken}}}, [this](const QVariantMap &results) {
        m_session = results.value("session_handle").toString();
        // Monitors and windows (the portal's picker may offer an area too);
        // the cursor hidden when the sidecar will redraw it.
        const uint cursor = m_options.hideCursor ? 1u : 2u;
        portalCall("SelectSources", {QVariant::fromValue(QDBusObjectPath(m_session)),
                                     QVariantMap{{"types", 1u | 2u}, {"multiple", false}, {"cursor_mode", cursor}}},
                   [this](const QVariantMap &) {
            portalCall("Start", {QVariant::fromValue(QDBusObjectPath(m_session)), QString(), QVariantMap{}}, [this](const QVariantMap &results) {
                // streams: a(ua{sv}), the node and its position and size.
                const QDBusArgument streams = results.value("streams").value<QDBusArgument>();
                streams.beginArray();
                while (!streams.atEnd()) {
                    uint node = 0;
                    QVariantMap properties;
                    streams.beginStructure();
                    streams >> node >> properties;
                    streams.endStructure();
                    if (!m_node) {
                        m_node = node;
                        int x = 0, y = 0, w = 0, h = 0;
                        if (properties.contains("position")) {
                            const QDBusArgument p = properties.value("position").value<QDBusArgument>();
                            p.beginStructure();
                            p >> x >> y;
                            p.endStructure();
                        }
                        if (properties.contains("size")) {
                            const QDBusArgument s = properties.value("size").value<QDBusArgument>();
                            s.beginStructure();
                            s >> w >> h;
                            s.endStructure();
                        }
                        // A window has no position: its cursor can't be placed.
                        if (w > 0 && h > 0 && properties.contains("position"))
                            m_streamRect = QRectF(x, y, w, h);
                    }
                }
                streams.endArray();
                if (!m_node) {
                    fail(tr("Nothing was picked to record"));
                    return;
                }
                // The portal's pixels are the desktop's logical ones.
                m_screenLogical = m_screenNative = m_streamRect.toRect();
                if (m_options.pickArea && !m_streamRect.isEmpty()) {
                    const QList<QScreen *> screens = QGuiApplication::screens();
                    for (int i = 0; i < screens.size(); ++i)
                        if (screens.at(i)->geometry() == m_screenLogical)
                            m_areaScreen = i;
                    askArea();
                    return;
                }
                afterArea();
            });
        });
    });
#endif
}

void Recorder::openRemote()
{
#ifdef A1EDIT_PORTAL
    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.ScreenCast", "OpenPipeWireRemote");
    message << QVariant::fromValue(QDBusObjectPath(m_session)) << QVariantMap{};
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
        if (reply.isError() || !reply.value().isValid()) {
            fail(tr("Couldn't open the screen stream: %1").arg(reply.error().message()));
            return;
        }
#ifdef Q_OS_UNIX
        m_fd = ::dup(reply.value().fileDescriptor());
#endif
        if (m_state == "finishing")
            startSegment(); // resuming
        else
            beginCountdown();
    });
#endif
}

// ---- The sidecar ---------------------------------------------------------------------

QPointF Recorder::toCapture(const QPointF &logical) const
{
    // Logical desktop pixels to the capture's (the same for the portal).
    if (m_screenLogical.isEmpty() || m_screenLogical == m_screenNative)
        return logical;
    const double sx = double(m_screenNative.width()) / m_screenLogical.width();
    const double sy = double(m_screenNative.height()) / m_screenLogical.height();
    return QPointF(m_screenNative.x() + (logical.x() - m_screenLogical.x()) * sx,
                   m_screenNative.y() + (logical.y() - m_screenLogical.y()) * sy);
}

void Recorder::cursorAt(const QPointF &position)
{
    const QPointF p = position - m_captureRect.topLeft();
    if (p == m_cursor && !m_sidecar.moves.isEmpty())
        return;
    m_cursor = p;
    if (p.x() < 0 || p.y() < 0 || p.x() > m_captureRect.width() || p.y() > m_captureRect.height())
        return;
    m_sidecar.moves.append({recordingSeconds(), p.x(), p.y(), 0, {}});
}

void Recorder::pollCursor()
{
    if (m_captureRect.isEmpty())
        return;
    if (native()) {
        // A recorded window that moves takes the cursor's frame with it
        // (checked twice a second: a few X round trips).
        if (!m_options.window.isEmpty() && ++m_windowTicks % 15 == 0) {
            const recinput::WindowInfo w = recinput::window(m_options.window);
            if (!w.rect.isEmpty())
                m_captureRect.moveTopLeft(w.rect.topLeft());
        }
        // The pointer, which every desktop but Wayland tells anyone.
        QPoint pixels;
        if (m_options.backend == "x11" && recinput::x11Pointer(&pixels))
            cursorAt(pixels);
        else if (m_options.backend != "x11")
            cursorAt(toCapture(QCursor::pos()));
        if (!m_keys)
            return;
        // Without /dev/input: clicks from the button state, keys from the
        // key state.
        const double t = recordingSeconds();
        const unsigned buttons = recinput::buttons();
        if (buttons != m_buttons && m_cursor.x() >= 0) {
            const bool down = (buttons & ~m_buttons) != 0;
            m_sidecar.moves.append({t, m_cursor.x(), m_cursor.y(), down ? 1 : 2, {}});
        }
        m_buttons = buttons;
        for (const QString &key : m_keys->poll())
            m_sidecar.keys.append({t, 0, 0, 3, key});
        if (m_keys->stopPressed() && !m_shortcut->enabled())
            QMetaObject::invokeMethod(this, &Recorder::stopFromShortcut, Qt::QueuedConnection);
        return;
    }
    if (m_kwin)
        return; // KWin calls back as it moves
    // Wayland keeps the pointer to itself; Hyprland tells it over its
    // socket, in the same logical pixels the portal gave the monitor in.
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty())
        return;
    if (!m_hypr) {
        m_hypr = new QLocalSocket(this);
        connect(m_hypr, &QLocalSocket::readyRead, this, [this] {
            const QJsonObject o = QJsonDocument::fromJson(m_hypr->readAll()).object();
            if (o.contains("x"))
                cursorAt(toCapture(QPointF(o.value("x").toDouble(), o.value("y").toDouble())));
        });
        connect(m_hypr, &QLocalSocket::disconnected, this, [this] {
            if (m_hypr)
                m_hypr->deleteLater();
            m_hypr = nullptr;
        });
    }
    if (m_hypr->state() == QLocalSocket::UnconnectedState) {
        // Hyprland answers one request per connection.
        const QString dir = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature;
        m_hypr->connectToServer(dir + "/.socket.sock");
        if (m_hypr->waitForConnected(50))
            m_hypr->write("j/cursorpos");
    }
}

void Recorder::startInput()
{
#ifdef Q_OS_LINUX
    // Clicks and keys come from the input devices themselves, when this
    // user may read them (the input group); otherwise only the path.
    for (const QFileInfo &info : QDir("/dev/input").entryInfoList({"event*"}, QDir::System)) {
        const int fd = ::open(info.filePath().toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        auto *notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this, fd] { readInput(fd); });
        m_inputs.append(notifier);
    }
#endif
}

void Recorder::stopInput()
{
    for (QSocketNotifier *n : std::as_const(m_inputs)) {
        // Off before the fd closes: the event loop kept polling the number,
        // which the next segment's pipe could reuse.
        n->setEnabled(false);
#ifdef Q_OS_UNIX
        ::close(int(n->socket()));
#endif
        n->deleteLater();
    }
    m_inputs.clear();
    m_modifiers = 0;
    m_keys.reset();
    m_buttons = 0;
    if (m_kwin) {
        m_kwin->stop();
        m_kwin->deleteLater();
        m_kwin = nullptr;
    }
}

void Recorder::readInput(int fd)
{
#ifdef Q_OS_LINUX
    input_event events[64];
    for (;;) {
        const ssize_t got = ::read(fd, events, sizeof(events));
        if (got <= 0)
            return;
        for (size_t i = 0; i < size_t(got) / sizeof(input_event); ++i) {
            const input_event &e = events[i];
            if (e.type != EV_KEY)
                continue;
            const double t = recordingSeconds();
            if (e.code == BTN_LEFT || e.code == BTN_RIGHT || e.code == BTN_MIDDLE) {
                if (e.value == 2 || m_cursor.x() < 0)
                    continue;
                m_sidecar.moves.append({t, m_cursor.x(), m_cursor.y(), e.value == 1 ? 1 : 2, {}});
                continue;
            }
            unsigned bit = 0;
            switch (e.code) {
            case KEY_LEFTCTRL: case KEY_RIGHTCTRL: bit = 1; break;
            case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: bit = 2; break;
            case KEY_LEFTALT: case KEY_RIGHTALT: bit = 4; break;
            case KEY_LEFTMETA: case KEY_RIGHTMETA: bit = 8; break;
            default: break;
            }
            if (bit) {
                m_modifiers = e.value ? (m_modifiers | bit) : (m_modifiers & ~bit);
                continue;
            }
            if (e.value != 1)
                continue;
            // The stop key, seen here where no global shortcut could be
            // registered (and kept out of the keystrokes either way).
            if (m_shortcut->inputMatches(e.code, m_modifiers)) {
                if (!m_shortcut->enabled())
                    QMetaObject::invokeMethod(this, &Recorder::stopFromShortcut, Qt::QueuedConnection);
                continue;
            }
            const QString name = keyName(e.code);
            if (name.isEmpty())
                continue;
            QString combo;
            if (m_modifiers & 1) combo += "Ctrl+";
            if (m_modifiers & 4) combo += "Alt+";
            if (m_modifiers & 2) combo += "Shift+";
            if (m_modifiers & 8) combo += "Super+";
            m_sidecar.keys.append({t, 0, 0, 3, combo + name});
        }
    }
#else
    Q_UNUSED(fd);
#endif
}

#include "recorder.moc"

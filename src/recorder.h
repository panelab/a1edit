#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QRect>
#include <QRectF>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QVector>
#include <memory>

#include "screenfx.h"

class MediaPool;
class Timeline;
class QSocketNotifier;
class QLocalSocket;
class GlobalShortcut;
class Loopback;
namespace recinput {
class KeyPoller;
class KWinCursor;
}

// The built-in screen recorder. On Wayland it asks the desktop portal
// (org.freedesktop.portal.ScreenCast over D-Bus) for a monitor, window or
// area, which the portal's own picker offers, and records the PipeWire
// stream it hands back. GStreamer reads the screen, microphone, system
// audio and webcam into one Matroska stream on one clock, and ffmpeg splits
// it into a file per source as it arrives, so the tracks stay in sync.
// Pausing ends a segment; stopping joins the segments. While recording,
// the cursor's path (and, where /dev/input can be read, clicks and keys) go
// to a sidecar next to the recording for Cursor and Clicks, Keystrokes and
// auto zoom.
//
// On X11, Windows and macOS it records natively instead (A1 43): one
// ffmpeg reads the screen (x11grab, gdigrab, avfoundation), webcam and
// microphone into a file per source, and a press of q ends it cleanly.
// Either way a part of the screen can be recorded (A1 44): the screen
// grabbers read just that rectangle, the others crop to it.
class Recorder : public QObject {
    Q_OBJECT
    // idle, selecting (the portal's picker is up), area (the area picker
    // is up: setArea or cancel), countdown, recording, paused, finishing
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(double elapsed READ elapsed NOTIFY tick)
    Q_PROPERTY(int countdown READ countdown NOTIFY tick)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    // Whether clicks and keys can be read (/dev/input), for the dialog.
    Q_PROPERTY(bool inputEvents READ inputEvents CONSTANT)
    Q_PROPERTY(bool webcamPresent READ webcamPresent CONSTANT)
    // The system-wide stop key ("Ctrl+Shift+F10") and how it is caught
    // while recording: "portal", "x11", "windows", "macos", "input" (only
    // the /dev/input watch) or "" (not caught outside the app).
    Q_PROPERTY(QString stopShortcut READ stopShortcut NOTIFY stopKeyChanged)
    // The stop key as a portable key sequence ("Ctrl+Shift+F10").
    Q_PROPERTY(QString stopKey READ stopKey WRITE setStopKey NOTIFY stopKeyChanged)
    Q_PROPERTY(QString stopShortcutMethod READ stopShortcutMethod NOTIFY stateChanged)
    // "portal", "x11", "windows" or "macos": how this platform records.
    Q_PROPERTY(QString backend READ backend CONSTANT)
    // Whether system audio can be recorded (not natively on Windows or
    // macOS, which need a loopback device for it).
    Q_PROPERTY(bool systemAudioAvailable READ systemAudioAvailable CONSTANT)
    // While picking an area: the screen it is on, in the desktop's logical
    // pixels, and its index in Qt.application.screens.
    Q_PROPERTY(QRectF areaScreen READ areaScreen NOTIFY stateChanged)
    Q_PROPERTY(int areaScreenIndex READ areaScreenIndex NOTIFY stateChanged)

public:
    struct Options {
        bool microphone = true;
        bool systemAudio = false;
        bool webcam = false;
        bool sidecar = true;        // cursor, clicks and keys
        bool hideCursor = true;     // the sidecar redraws it
        int countdown = 3;          // seconds
        int fps = 30;
        QString folder;             // where the files go
        QString webcamDevice = "/dev/video0";
        // Records a test pattern and tone instead of the portal's stream,
        // for tests and for checking the encoders.
        bool testSource = false;

        // How it records: "portal" (Wayland), "x11", "windows", "macos".
        QString backend;
        // The part of the screen to record, in fractions of it; empty for
        // all of it. pickArea asks with the area picker first.
        QRectF area;
        bool pickArea = false;
        // Native capture: the screen (QGuiApplication::screens index) and
        // the rectangle the grabber reads, in the display's pixels.
        int screen = 0;
        QRect captureRect;
        QString display;            // X11, ":0"
        // A1 139: one window instead of the screen (X11 and Windows): its
        // id from windows(), the title gdigrab finds it by, where it is.
        QString window, windowTitle;
        // A1 138: Windows' Desktop Duplication (ddagrab) on this DXGI
        // output, whose desktop rectangle is monitor; -1 for gdigrab.
        int ddaOutput = -1;
        QRect monitor;
        // Tones instead of the microphone and system audio (tests).
        bool testAudio = false;
        // Windows: the DirectShow devices for webcam and microphone.
        QString videoDevice, audioDevice;
    };
    // What one segment writes, by source.
    struct Files {
        QString screen, webcam, microphone, system;
        QStringList all() const;
    };

    Recorder(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);
    ~Recorder() override;

    QString state() const { return m_state; }
    double elapsed() const;
    int countdown() const { return m_countdown; }
    bool available() const;
    mutable bool m_availableKnown = false, m_available = false;
    QString lastError() const { return m_error; }
    bool inputEvents() const;
    bool webcamPresent() const;
    QString stopShortcut() const;
    QString stopShortcutMethod() const;
    QString stopKey() const;
    // False, keeping the old key, for one that can't be global.
    Q_INVOKABLE bool setStopKey(const QString &sequence);
    // For the dialog's key field: a pressed key as a portable sequence,
    // whether one can be the stop key, and how it's shown here.
    Q_INVOKABLE QString keySequence(int key, int modifiers) const;
    Q_INVOKABLE bool stopKeyValid(const QString &sequence) const;
    Q_INVOKABLE QString keyLabel(const QString &sequence) const;
    // Whether the sidecar can read keystrokes without /dev/input (macOS:
    // Input Monitoring granted).
    Q_INVOKABLE bool keystrokeAccess() const;
    // The windows a take can follow natively ({id, title, width, height});
    // empty on Wayland and macOS, which pick through the desktop instead.
    Q_INVOKABLE QVariantList windows() const;
    QString backend() const { return defaultBackend(); }
    bool systemAudioAvailable() const;
    QRectF areaScreen() const { return m_state == "area" ? QRectF(m_screenLogical) : QRectF(); }
    int areaScreenIndex() const { return m_areaScreen; }

    // Starts: the portal's picker, the countdown, then recording. `options`
    // carries microphone, systemAudio, webcam, sidecar, hideCursor,
    // countdown, folder, testSource; and backend, screen, area (a rect
    // in fractions of the screen), pickArea, display, screenRect (the
    // screen in pixels, instead of the QScreen's), testAudio.
    Q_INVOKABLE bool start(const QVariantMap &options);
    // The area picker's answer, in the desktop's logical pixels; an empty
    // rect means the whole screen. Then the countdown starts.
    Q_INVOKABLE void setArea(const QRectF &area);
    // The screens native capture can record, by name, in screens order.
    Q_INVOKABLE QStringList screenNames() const;
    // Loads GStreamer's plugin list ahead of the first take (seconds, the
    // first time on a system), so a take starts when asked.
    Q_INVOKABLE void prepare();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    // Stops, joins the segments and puts the recording on a new sequence.
    Q_INVOKABLE void stop();
    Q_INVOKABLE void cancel();
    // What the global stop key does: stops a take, cancels a countdown.
    Q_INVOKABLE void stopFromShortcut();

    // The command lines for one segment, for the tests: GStreamer's (reading
    // the PipeWire stream on fd 3, node `node`) and ffmpeg's.
    static QStringList gstArguments(const Options &options, unsigned node, const Files &files);
    static QStringList ffmpegArguments(const Options &options, const Files &files);
    // The one ffmpeg command line of a native segment.
    static QStringList nativeArguments(const Options &options, const Files &files);
    // Whether `ffmpeg -h filter=ddagrab` describes the filter.
    // The installed ffmpeg's major version from `ffmpeg -version` (0 unknown),
    // and whether it takes -thread_queue_size on inputs (before 8).
    static int ffmpegMajor(const QString &versionText);
    static bool inputQueueOption();
    static bool hasDdagrab(const QString &help);
    // The backend for a Qt platform ("xcb", "wayland", "windows", "cocoa").
    static QString defaultBackend(const QString &platform = QString());
    // `fraction` of `screen` in its pixels, with an even size (H.264), at
    // least 16 pixels and inside the screen; all of it for an empty one.
    static QRect areaPixels(const QRect &screen, const QRectF &fraction);
    // The first video and audio device in ffmpeg's DirectShow listing.
    static void parseDshowDevices(const QString &listing, QString *video, QString *audio);
    static Files segmentFiles(const Options &options, const QString &base, int segment);
    // A Linux key code (linux/input-event-codes.h) as a name, empty for
    // the modifiers themselves.
    static QString keyName(int code);
    // Joins segments of one source into `out` (or renames a single one).
    static bool join(const QStringList &segments, const QString &out);
    // Imports the files, makes a sequence the recording's size and lays
    // them out: screen on V1, webcam on V2 as a bubble, microphone on A1,
    // system audio on A2; then Background Canvas, Cursor and Clicks and
    // auto zoom on the screen. Returns the new sequence's id, or 0.
    static int place(Timeline *timeline, MediaPool *pool, const Files &files, const QString &name);

signals:
    void stateChanged();
    void stopKeyChanged();
    void tick();
    // The recording is on its sequence.
    void finished(int sequenceId, const QString &screenFile);
    void failed(const QString &message);
    // Placed, but with something missing (a track that couldn't be joined).
    void warning(const QString &message);
    // The area picker should show (state "area").
    void areaRequested();

private:
    void setState(const QString &state);
    void fail(const QString &message);
    void openPortal();
    void portalCall(const QString &method, const QVariantList &arguments, const std::function<void(const QVariantMap &)> &next);
    void openRemote();
    void startNative();
    void startNativeSegment();
    void beginSegment();
    void askArea();
    void afterArea();
    void withPermissions(const std::function<void()> &then);
    void cursorAt(const QPointF &position);
    QPointF toCapture(const QPointF &logical) const;
    bool native() const { return m_options.backend != "portal"; }
    void beginCountdown();
    void startSegment();
    void endSegment(const std::function<void()> &then);
    void finish();
    void finishJoined(const Files &joined, const QStringList &lost = {}); // back on the GUI thread
    void pollCursor();
    void startInput();
    void stopInput();
    void readInput(int fd);
    double recordingSeconds() const;

    Timeline *m_timeline;
    MediaPool *m_pool;
    Options m_options;
    QString m_state = "idle";
    QString m_error;
    QString m_base;
    int m_countdown = 0;
    QTimer m_countdownTimer;
    QTimer m_tickTimer;
    QTimer m_cursorTimer;

    // Portal
    QString m_session;
    unsigned m_node = 0;
    int m_fd = -1;
    QRectF m_streamRect; // the recorded monitor in the desktop's logical pixels
    // The screen being recorded, in logical pixels and in the pixels the
    // capture reads (the same for the portal), and the part recorded, in
    // the capture's pixels: the sidecar's space.
    QRect m_screenLogical, m_screenNative;
    QRectF m_captureRect;
    int m_windowTicks = 0;
    int m_areaScreen = -1;
    int m_requests = 0;

    // Segments
    QVector<Files> m_segments;
    QPointer<QProcess> m_gst, m_ffmpeg;
    QPointer<QProcess> m_warm;
    double m_doneSeconds = 0;   // in finished segments
    QElapsedTimer m_segmentClock;

    // Sidecar
    screenfx::Sidecar m_sidecar;
    QLocalSocket *m_hypr = nullptr;
    QPointF m_cursor{-1, -1};
    QVector<QSocketNotifier *> m_inputs;
    unsigned m_modifiers = 0;

    // Stop from anywhere (A1 47), held while a take is under way.
    GlobalShortcut *m_shortcut = nullptr;

    // Native capture's pointer, clicks and keys (A1 46).
    std::unique_ptr<recinput::KeyPoller> m_keys;
    recinput::KWinCursor *m_kwin = nullptr;
    unsigned m_buttons = 0;
    QString m_dshowVideo, m_dshowAudio;
    bool m_ddaChecked = false, m_ddagrab = false, m_ddaFailed = false;
    std::unique_ptr<Loopback> m_loopback; // Windows' system audio

};

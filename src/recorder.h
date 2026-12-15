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

class Recorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(double elapsed READ elapsed NOTIFY tick)
    Q_PROPERTY(int countdown READ countdown NOTIFY tick)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(bool inputEvents READ inputEvents CONSTANT)
    Q_PROPERTY(bool webcamPresent READ webcamPresent CONSTANT)
    Q_PROPERTY(QString stopShortcut READ stopShortcut NOTIFY stopKeyChanged)
    Q_PROPERTY(QString stopKey READ stopKey WRITE setStopKey NOTIFY stopKeyChanged)
    Q_PROPERTY(QString stopShortcutMethod READ stopShortcutMethod NOTIFY stateChanged)
    Q_PROPERTY(QString backend READ backend CONSTANT)
    Q_PROPERTY(bool systemAudioAvailable READ systemAudioAvailable CONSTANT)
    Q_PROPERTY(QRectF areaScreen READ areaScreen NOTIFY stateChanged)
    Q_PROPERTY(int areaScreenIndex READ areaScreenIndex NOTIFY stateChanged)
public:
    struct Options {
        bool microphone = true;
        bool systemAudio = false;
        bool webcam = false;
        bool sidecar = true;
        bool hideCursor = true;
        int countdown = 3;
        int fps = 30;
        QString folder;
        QString webcamDevice = "/dev/video0";
        bool testSource = false;
        QString backend;
        QRectF area;
        bool pickArea = false;
        int screen = 0;
        QRect captureRect;
        QString display;
        QString window, windowTitle;
        int ddaOutput = -1;
        QRect monitor;
        bool testAudio = false;
        QString videoDevice, audioDevice;
    };
    struct Files {
        QString screen, webcam, microphone, system;
        QStringList all() const;
    };
    Recorder(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr); ~Recorder() override;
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
    Q_INVOKABLE bool setStopKey(const QString &sequence);
    Q_INVOKABLE QString keySequence(int key, int modifiers) const;
    Q_INVOKABLE bool stopKeyValid(const QString &sequence) const;
    Q_INVOKABLE QString keyLabel(const QString &sequence) const;
    Q_INVOKABLE bool keystrokeAccess() const;
    Q_INVOKABLE QVariantList windows() const;
    QString backend() const { return defaultBackend(); }
    bool systemAudioAvailable() const;
    QRectF areaScreen() const { return m_state == "area" ? QRectF(m_screenLogical) : QRectF(); }
    int areaScreenIndex() const { return m_areaScreen; }
    Q_INVOKABLE bool start(const QVariantMap &options);
    Q_INVOKABLE void setArea(const QRectF &area);
    Q_INVOKABLE QStringList screenNames() const;
    Q_INVOKABLE void prepare();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void stopFromShortcut();
    static QStringList gstArguments(const Options &options, unsigned node, const Files &files);
    static QStringList ffmpegArguments(const Options &options, const Files &files);
    static QStringList nativeArguments(const Options &options, const Files &files);
    static int ffmpegMajor(const QString &versionText);
    static bool inputQueueOption();
    static bool hasDdagrab(const QString &help);
    static QString defaultBackend(const QString &platform = QString());
    static QRect areaPixels(const QRect &screen, const QRectF &fraction);
    static void parseDshowDevices(const QString &listing, QString *video, QString *audio);
    static Files segmentFiles(const Options &options, const QString &base, int segment);
    static QString keyName(int code);
    static bool join(const QStringList &segments, const QString &out);
    static int place(Timeline *timeline, MediaPool *pool, const Files &files, const QString &name);
signals:
    void stateChanged(); void stopKeyChanged(); void tick(); void finished(int sequenceId, const QString &screenFile);
    void failed(const QString &message); void warning(const QString &message); void areaRequested();
private:
    void setState(const QString &state); void fail(const QString &message);
    void openPortal(); void portalCall(const QString &method, const QVariantList &arguments, const std::function<void(const QVariantMap &)> &next);
    void openRemote(); void startNative(); void startNativeSegment(); void beginSegment();
    void askArea(); void afterArea(); void withPermissions(const std::function<void()> &then); void cursorAt(const QPointF &position);
    QPointF toCapture(const QPointF &logical) const;
    bool native() const { return m_options.backend != "portal"; }
    void beginCountdown(); void startSegment(); void endSegment(const std::function<void()> &then); void finish();
    void finishJoined(const Files &joined, const QStringList &lost = {}); void pollCursor(); void startInput(); void stopInput();
    void readInput(int fd);
    double recordingSeconds() const;
    Timeline *m_timeline; MediaPool *m_pool; Options m_options;
    QString m_state = "idle";
    QString m_error;
    QString m_base;
    int m_countdown = 0;
    QTimer m_countdownTimer;
    QTimer m_tickTimer;
    QTimer m_cursorTimer;
    QString m_session;
    unsigned m_node = 0;
    int m_fd = -1;
    QRectF m_streamRect;
    QRect m_screenLogical, m_screenNative;
    QRectF m_captureRect;
    int m_windowTicks = 0;
    int m_areaScreen = -1;
    int m_requests = 0;
    QVector<Files> m_segments;
    QPointer<QProcess> m_gst, m_ffmpeg;
    QPointer<QProcess> m_warm;
    double m_doneSeconds = 0;
    QElapsedTimer m_segmentClock;
    screenfx::Sidecar m_sidecar;
    QLocalSocket *m_hypr = nullptr;
    QPointF m_cursor{-1, -1};
    QVector<QSocketNotifier *> m_inputs;
    unsigned m_modifiers = 0; GlobalShortcut *m_shortcut = nullptr;
    std::unique_ptr<recinput::KeyPoller> m_keys;
    recinput::KWinCursor *m_kwin = nullptr; unsigned m_buttons = 0;
    QString m_dshowVideo, m_dshowAudio;
    bool m_ddaChecked = false, m_ddagrab = false, m_ddaFailed = false;
    std::unique_ptr<Loopback> m_loopback;
};

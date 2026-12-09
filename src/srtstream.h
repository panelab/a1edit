#pragma once

#include <QImage>
#include <QObject>
#include <QProcess>
#include <QSize>
#include <QStringList>
#include <QVariantMap>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class Player;
struct FrameLayers;

// Premiere's Adobe SRT transmit device: the Program (or Source) Monitor's
// picture and the mix sent over Secure Reliable Transport, through ffmpeg's
// libsrt output (H.264 + AAC in MPEG-TS).
//
// While it runs, each new monitor frame is flattened at the stream's size on
// the streamer's own thread (the newest one wins when it falls behind); a
// clock thread writes a picture every frame period and the sound in 20 ms
// steps, padding silence and repeating the last picture while playback is
// paused, so receivers see a steady live stream. Off, it does nothing at
// all: no connection to the player, no threads.
class SrtStream : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged) // off, waiting, streaming, error
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(QObject *player READ player NOTIFY stateChanged) // the monitor being sent

public:
    struct Settings {
        QString mode = "listener";  // listener, caller, rendezvous
        QString address;            // empty listens on every address
        int port = 9000;
        QString streamId;           // caller mode only
        QString passphrase;         // 10 to 79 characters; empty: not encrypted
        int latencyMs = 120;
        QString quality = "medium"; // low (720p, 2.5 Mb/s), medium (1080p, 6), high (1080p, 12)
        bool video = true;
        bool audio = true;
        static Settings fromMap(const QVariantMap &map);
    };

    explicit SrtStream(QObject *parent = nullptr);
    ~SrtStream() override;

    QString state() const { return m_state; }
    QString message() const { return m_message; }
    bool running() const { return m_state == "waiting" || m_state == "streaming"; }
    QObject *player() const;

    // The srt:// address ffmpeg writes to, and the whole ffmpeg command, for
    // display and tests. An empty URL means the settings can't work (the
    // reason in `error`).
    static QString url(const Settings &settings, QString *error = nullptr);
    static QStringList arguments(const Settings &settings, QSize size, double fps, const QString &videoInput,
                                 const QString &audioInput);
    // Pictures written to ffmpeg so far (the clock's count).
    qint64 written() const { return m_written; }
    static QSize streamSize(const QString &quality, QSize sequence);
    static int videoKbps(const QString &quality);

    // Starts streaming `player`'s frames (and the mix) with these settings.
    Q_INVOKABLE bool start(QObject *player, const QVariantMap &settings);
    Q_INVOKABLE void stop();
    // Feeds a picture directly, for tests and sources other than a Player.
    bool startWithFrames(QSize sequence, double fps, const Settings &settings);
    void pushImage(const QImage &image);

    // The audio thread's mix, from AudioFeed: copied into a lock-free ring.
    static void pushAudio(const float *stereo, int frames, int rate);

signals:
    void stateChanged();

private:
    void setState(const QString &state, const QString &message = {});
    void frameReady();
    void flattenLoop();
    void clockLoop();
    void stopThreads();

    QString m_state = "off";
    QString m_message;
    QProcess m_ffmpeg;
    QString m_fifo, m_videoFifo;
    // Windows: the named pipes' server ends (HANDLEs) behind those paths,
    // made before ffmpeg starts so it can open them; the clock closes them.
    void *m_videoPipe = nullptr, *m_audioPipe = nullptr;
    void closePipes();
    Player *m_player = nullptr;
    QMetaObject::Connection m_frameConnection;
    Settings m_settings;
    QSize m_sequence, m_size;
    double m_fps = 30;
    bool m_audio = true;
    bool m_video = true;

    std::atomic<bool> m_stop{false};

    quint64 m_streamSerial = 0; // bumped by stop(): a pending listener restart checks it
    std::thread m_flattener, m_clock;
    std::mutex m_mutex;
    std::condition_variable m_wake;  // the flattener: a frame is waiting
    std::mutex m_tickMutex;
    std::condition_variable m_tick;  // the clock: only a stop wakes it early
    std::shared_ptr<FrameLayers> m_pending; // newest frame waiting to be flattened
    QImage m_latest;                        // the picture the clock writes
    std::atomic<qint64> m_written{0};
};

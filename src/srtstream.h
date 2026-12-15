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
class SrtStream : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(QObject *player READ player NOTIFY stateChanged)
public:
    struct Settings {
        QString mode = "listener";
        QString address;
        int port = 9000;
        QString streamId;
        QString passphrase;
        int latencyMs = 120;
        QString quality = "medium";
        bool video = true;
        bool audio = true;
        static Settings fromMap(const QVariantMap &map);
    };
    explicit SrtStream(QObject *parent = nullptr); ~SrtStream() override;
    QString state() const { return m_state; }
    QString message() const { return m_message; }
    bool running() const { return m_state == "waiting" || m_state == "streaming"; }
    QObject *player() const;
    static QString url(const Settings &settings, QString *error = nullptr);
    static QStringList arguments(const Settings &settings, QSize size, double fps, const QString &videoInput, const QString &audioInput);
    qint64 written() const { return m_written; }
    static QSize streamSize(const QString &quality, QSize sequence);
    static int videoKbps(const QString &quality);
    Q_INVOKABLE bool start(QObject *player, const QVariantMap &settings);
    Q_INVOKABLE void stop();
    bool startWithFrames(QSize sequence, double fps, const Settings &settings);
    void pushImage(const QImage &image);
    static void pushAudio(const float *stereo, int frames, int rate);
signals:
    void stateChanged();
private:
    void setState(const QString &state, const QString &message = {}); void frameReady(); void flattenLoop(); void clockLoop(); void stopThreads();
    QString m_state = "off";
    QString m_message;
    QProcess m_ffmpeg;
    QString m_fifo, m_videoFifo;
    void *m_videoPipe = nullptr, *m_audioPipe = nullptr; void closePipes(); Player *m_player = nullptr;
    QMetaObject::Connection m_frameConnection;
    Settings m_settings;
    QSize m_sequence, m_size;
    double m_fps = 30;
    bool m_audio = true;
    bool m_video = true;
    std::atomic<bool> m_stop{false};
    quint64 m_streamSerial = 0;
    std::thread m_flattener, m_clock;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::mutex m_tickMutex;
    std::condition_variable m_tick;
    std::shared_ptr<FrameLayers> m_pending;
    QImage m_latest;
    std::atomic<qint64> m_written{0};
};

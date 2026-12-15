#pragma once
#include <QAudioFormat>
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <vector>
#include <QPointer>
#include <QVector>
#include <QtGlobal>
#include <cmath>
#include <functional>
#include <memory>
class QAudioSink;
class QTimer;
class QBuffer;
class QAudioSource;
class QFile;
class QIODevice;
class VoiceOver : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(int track READ track NOTIFY recordingChanged)
    Q_PROPERTY(qint64 startFrame READ startFrame NOTIFY recordingChanged)
    Q_PROPERTY(qint64 punchOut READ punchOut NOTIFY recordingChanged)
    Q_PROPERTY(QString livePath READ livePath NOTIFY recordingChanged)
    Q_PROPERTY(qint64 fileFrame READ fileFrame NOTIFY recordingChanged)
    Q_PROPERTY(QString takeName READ takeName NOTIFY recordingChanged)
    Q_PROPERTY(bool fakeInput READ fakeInput WRITE setFakeInput NOTIFY recordingChanged)
    Q_PROPERTY(double level READ level NOTIFY levelChanged)
    Q_PROPERTY(bool metering READ metering WRITE setMetering NOTIFY meteringChanged)
    Q_PROPERTY(int armedTrack READ armedTrack WRITE setArmedTrack NOTIFY armedTrackChanged)
    Q_PROPERTY(bool askingMicrophone READ askingMicrophone NOTIFY askingMicrophoneChanged)
public:
    explicit VoiceOver(QObject *parent = nullptr); ~VoiceOver() override;
    bool recording() const { return m_recording; }
    int track() const { return m_track; }
    qint64 startFrame() const { return m_punchIn >= 0 ? m_punchIn : m_frame; }
    qint64 punchOut() const { return m_punchOut; }
    QString livePath() const { return m_recording ? m_path : QString(); }
    qint64 fileFrame() const { return m_frame; }
    QString takeName() const { return m_path.section(QLatin1Char('/'), -1); }
    bool fakeInput() const { return m_fake; }
    void setFakeInput(bool on);
    double level() const { return m_level; }
    bool metering() const { return m_metering; }
    void setMetering(bool on);
    int armedTrack() const { return m_armed; }
    bool askingMicrophone() const { return m_asking; }
    Q_INVOKABLE int microphoneAccess() const;
    Q_INVOKABLE void requestMicrophone();
    void setArmedTrack(int track); void setInputDevice(const QByteArray &id);
    void setMonitorInput(bool on) { m_monitor = on; }
    void setInputChannel(int channel) { m_channel = qMax(-1, channel); }
    void setInputGain(double db) { m_gain = std::pow(10.0, qBound(-48.0, db, 24.0) / 20.0); }
    void setLatencyMs(int ms) { m_latencyMs = qBound(0, ms, 2000); }
    void setTakeName(const QString &name) { m_takeName = name.trimmed(); }
    Q_INVOKABLE void cue(bool last);
    Q_INVOKABLE bool start(int track, qint64 frame, const QString &folder);
    Q_INVOKABLE bool startPunch(int track, qint64 frame, qint64 in, qint64 out, const QString &folder);
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool nextTake(qint64 frame);
    Q_INVOKABLE bool redoTake(qint64 frame);
    Q_INVOKABLE void discard();
    static QByteArray wavHeader(const QAudioFormat &format, qint64 dataBytes);
    static QByteArray toMono(const QByteArray &data, const QAudioFormat &format, int channel);
    static QString takePath(const QString &folder, const QString &name);
    static void applyGain(QByteArray &data, const QAudioFormat &format, double gain);
signals:
    void recordingChanged(); void levelChanged(); void meteringChanged(); void armedTrackChanged();
    void askingMicrophoneChanged(); void microphoneAnswered(bool allowed); void recorded(const QString &path, int track, qint64 frame);
    void punchRecorded(const QString &path, int track, qint64 frame, qint64 in, qint64 out, double seconds); void message(const QString &text);
private:
    void updateMeter(); void withMicrophone(const std::function<void()> &then);
    bool openSource();
    void closeSource(); void finishFile(); void writeTake(const QByteArray &data); void consume(const QByteArray &data);
    void fakeTick(); void playThrough(const QByteArray &data);
    bool begin(int track, qint64 frame, const QString &folder);
    bool openTake();
    QString m_folder;
    bool sourceOpen() const { return m_source || m_fakeTimer; }
    std::unique_ptr<QAudioSource> m_source;
    QIODevice *m_sourceDevice = nullptr;
    QByteArray m_activeInputId;
    class QMediaDevices *m_mediaDevices = nullptr;
    void handleAudioInputsChanged();
    std::unique_ptr<QAudioSink> m_playThrough;
    QIODevice *m_playThroughDevice = nullptr;
    QAudioFormat m_playThroughFormat;
    double m_playThroughPos = 0;
    float m_playThroughLast = 0;
    std::unique_ptr<QAudioSink> m_cue;
    QBuffer *m_cueBuffer = nullptr;
    QAudioFormat m_outFormat;
    std::unique_ptr<QFile> m_file;
    qint64 m_dataBytes = 0;
    bool m_asking = false;
    QByteArray m_inputId;
    bool m_recording = false;
    bool m_metering = false;
    bool m_monitor = false;
    int m_channel = -1;
    double m_gain = 1;
    int m_latencyMs = 0;
    qint64 m_skipBytes = 0;
    QString m_takeName;
    int m_track = -1;
    int m_armed = -1;
    qint64 m_frame = 0;
    qint64 m_punchIn = -1, m_punchOut = -1;
    bool m_fake = false;
    QTimer *m_fakeTimer = nullptr;
    qint64 m_fakeSamples = 0;
    QElapsedTimer m_fakeClock;
    QString m_path;
    double m_level = 0;
    QElapsedTimer m_levelClock;
    std::vector<float> m_playThroughIn;
    QByteArray m_playThroughOut;
    void livePeaks(const char *data, qint64 bytes);
    QVector<float> m_live;
    qsizetype m_liveSent = 0;
    float m_bucketPeak = 0;
    qint64 m_bucketFill = 0;
    QElapsedTimer m_livePushed;
};

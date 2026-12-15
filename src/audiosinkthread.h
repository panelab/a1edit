#pragma once
#include <QAudio>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QThread>
#include <atomic>
class QAudioSink;
class QIODevice;
class AudioSinkThread {
public:
    AudioSinkThread(const QAudioDevice &device, const QAudioFormat &format, qsizetype bufferBytes, QIODevice *feed); ~AudioSinkThread();
    AudioSinkThread(const AudioSinkThread &) = delete; AudioSinkThread &operator=(const AudioSinkThread &) = delete; void start(); void stop();
    void suspend(); void resume();
    QAudio::State state() const { return m_state.load(); }
    QAudio::Error error() const { return m_error.load(); }
    QAudioFormat format() const { return m_format; }
    qsizetype bufferSize() const;
    qint64 processedUSecs() const;
    void clock(qint64 *processedUs, qsizetype *queuedBytes) const;
private:
    template <typename F>
    void onAudioThread(F &&f) const; void note() const;
    QThread m_thread;
    QObject *m_context = nullptr;
    QAudioSink *m_sink = nullptr;
    QIODevice *m_feed = nullptr;
    QThread *m_home = nullptr;
    const QAudioFormat m_format;
    mutable std::atomic<QAudio::State> m_state{QAudio::StoppedState}; mutable std::atomic<QAudio::Error> m_error{QAudio::NoError};
};

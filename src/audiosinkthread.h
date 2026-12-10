#pragma once

#include <QAudio>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QThread>
#include <atomic>

class QAudioSink;
class QIODevice;

// A Qt Multimedia sink on a thread of its own, with the feed it pulls from.
// In pull mode the sink reads its QIODevice (AudioFeed::readData: the copy
// out of the mix, the meters' sums, loudness and the channel map) on the
// thread it lives on; on the GUI thread that was a tenth of a scrub's
// time there. The calls mirror QAudioSink's and are made from the GUI
// thread: the ones that change the stream wait for the audio thread to
// make them, state() and error() read what it last saw.
class AudioSinkThread {
public:
    // Opens nothing yet: the sink is made on the audio thread, `feed`
    // (open, with no parent) moves there and back to the caller's thread
    // when this is deleted.
    AudioSinkThread(const QAudioDevice &device, const QAudioFormat &format, qsizetype bufferBytes, QIODevice *feed);
    ~AudioSinkThread();
    AudioSinkThread(const AudioSinkThread &) = delete;
    AudioSinkThread &operator=(const AudioSinkThread &) = delete;

    void start(); // pulls from the feed
    void stop();
    void suspend();
    void resume();
    QAudio::State state() const { return m_state.load(); }
    QAudio::Error error() const { return m_error.load(); }
    QAudioFormat format() const { return m_format; }
    qsizetype bufferSize() const;
    qint64 processedUSecs() const;
    // What the device has played and what still waits in its buffer, in
    // one trip to the audio thread (the device clock, on every tick).
    void clock(qint64 *processedUs, qsizetype *queuedBytes) const;

private:
    template <typename F>
    void onAudioThread(F &&f) const;
    void note() const; // state and error as the sink has them (audio thread)

    QThread m_thread;
    QObject *m_context = nullptr; // lives on m_thread: queued calls land there
    QAudioSink *m_sink = nullptr; // audio thread only
    QIODevice *m_feed = nullptr;
    QThread *m_home = nullptr;    // the feed's thread before it moved
    const QAudioFormat m_format;
    mutable std::atomic<QAudio::State> m_state{QAudio::StoppedState};
    mutable std::atomic<QAudio::Error> m_error{QAudio::NoError};
};

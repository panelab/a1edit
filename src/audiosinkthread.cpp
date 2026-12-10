#include "audiosinkthread.h"

#include <QAudioSink>
#include <QIODevice>

AudioSinkThread::AudioSinkThread(const QAudioDevice &device, const QAudioFormat &format, qsizetype bufferBytes, QIODevice *feed)
    : m_feed(feed), m_format(format)
{
    m_thread.setObjectName(QStringLiteral("a1edit audio out"));
    m_thread.start(QThread::TimeCriticalPriority);
    m_context = new QObject;
    m_context->moveToThread(&m_thread);
    m_home = feed->thread();
    feed->moveToThread(&m_thread);
    onAudioThread([&] {
        m_sink = new QAudioSink(device, format);
        m_sink->setBufferSize(bufferBytes);
        // A device that goes away or a stream that underruns changes the
        // state on its own; state() reads it from here.
        QObject::connect(m_sink, &QAudioSink::stateChanged, m_context, [this] { note(); }, Qt::DirectConnection);
        note();
    });
}

AudioSinkThread::~AudioSinkThread()
{
    onAudioThread([&] {
        m_sink->stop();
        delete m_sink;
        m_sink = nullptr;
        // Back to where it came from, to be deleted there once the
        // stream that read it is gone.
        m_feed->moveToThread(m_home);
    });
    m_thread.quit();
    m_thread.wait();
    delete m_context;
}

// Runs `f` on the audio thread and waits for it: the stream's calls
// (opening it, resuming it) stay in order with the reads that follow.
template <typename F>
void AudioSinkThread::onAudioThread(F &&f) const
{
    QMetaObject::invokeMethod(m_context, std::forward<F>(f), Qt::BlockingQueuedConnection);
}

void AudioSinkThread::note() const
{
    m_state = m_sink->state();
    m_error = m_sink->error();
}

void AudioSinkThread::start()
{
    onAudioThread([this] {
        m_sink->start(m_feed);
        note();
    });
}

void AudioSinkThread::stop()
{
    onAudioThread([this] {
        m_sink->stop();
        note();
    });
}

void AudioSinkThread::suspend()
{
    onAudioThread([this] {
        m_sink->suspend();
        note();
    });
}

void AudioSinkThread::resume()
{
    onAudioThread([this] {
        m_sink->resume();
        note();
    });
}

qsizetype AudioSinkThread::bufferSize() const
{
    qsizetype size = 0;
    onAudioThread([&] { size = m_sink->bufferSize(); });
    return size;
}

qint64 AudioSinkThread::processedUSecs() const
{
    qint64 us = 0;
    onAudioThread([&] { us = m_sink->processedUSecs(); });
    return us;
}

void AudioSinkThread::clock(qint64 *processedUs, qsizetype *queuedBytes) const
{
    onAudioThread([&] {
        *processedUs = m_sink->processedUSecs();
        *queuedBytes = m_sink->bufferSize() - m_sink->bytesFree();
    });
}

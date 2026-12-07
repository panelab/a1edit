#pragma once

#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QQuickImageProvider>
#include <QThreadPool>
#include <atomic>
#include <memory>

// A QQuickImageResponse whose picture is made by a pool job.
//
// The response lives in the QML pixmap reader's thread, which deletes it
// (deleteLater) as soon as finished() arrives. So:
//  - finished() is emitted exactly once: by the job when it is done, or by
//    cancel() when the request goes away first, never both;
//  - the job never touches the response directly: it reaches it through a
//    shared state whose pointer the destructor clears under the same lock
//    the job holds while posting, so a deleted response is never used;
//  - finished() is emitted on the response's own (reader) thread, never on
//    the worker. QQuickPixmapReader connects to finished() and then checks
//    whether the response already finished; a job emitting from the worker
//    between those two steps (a quick one: a cached thumbnail while the
//    timeline scrolls during playback) had its finish delivered twice, and
//    the second delivery called deleteLater() on a deleted response
//    (SIGSEGV in QQuickPixmapReader::asyncResponseFinished). Posted to the
//    reader thread, the finish can only arrive after the reader has wired
//    the response up, and is dropped if the response is gone by then.
class AsyncImageResponse : public QQuickImageResponse {
public:
    ~AsyncImageResponse() override
    {
        QMutexLocker lock(&m_state->mutex);
        m_state->response = nullptr;
    }

    QQuickTextureFactory *textureFactory() const override
    {
        QMutexLocker lock(&m_state->mutex);
        return QQuickTextureFactory::textureFactoryForImage(m_state->image);
    }

    void cancel() override
    {
        m_state->cancelled.store(true);
        QMutexLocker lock(&m_state->mutex);
        if (m_state->done)
            return;
        m_state->done = true;
        emit finished();
    }

protected:
    // job: QImage(), run on pool. A job cancelled before its turn is skipped.
    template<class Job>
    void start(QThreadPool *pool, Job job, int priority = 0)
    {
        pool->start([state = m_state, job = std::move(job)]() mutable {
            if (state->cancelled.load())
                return;
            QImage image = job();
            QMutexLocker lock(&state->mutex);
            if (!state->response || state->done)
                return;
            state->done = true;
            state->image = std::move(image);
            AsyncImageResponse *response = state->response;
            QMetaObject::invokeMethod(response, [response] { emit response->finished(); }, Qt::QueuedConnection);
        }, priority);
    }

private:
    struct State {
        QMutex mutex;
        AsyncImageResponse *response = nullptr;
        bool done = false;
        std::atomic_bool cancelled{false};
        QImage image;
    };
    std::shared_ptr<State> m_state = [this] {
        auto s = std::make_shared<State>();
        s->response = this;
        return s;
    }();
};

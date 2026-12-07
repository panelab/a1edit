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
//    the job holds while emitting, so a deleted response is never used.
// Emitting from the worker thread is what Qt's own AsyncImageResponse example
// does: the reader's connection is queued.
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
            emit state->response->finished();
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

#pragma once
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QQuickImageProvider>
#include <QThreadPool>
#include <atomic>
#include <memory>
class AsyncImageResponse : public QQuickImageResponse {
public:
    ~AsyncImageResponse() override { QMutexLocker lock(&m_state->mutex); m_state->response = nullptr; }
    QQuickTextureFactory *textureFactory() const override {
        QMutexLocker lock(&m_state->mutex);
        return QQuickTextureFactory::textureFactoryForImage(m_state->image);
    }
    void cancel() override {
        m_state->cancelled.store(true);
        QMutexLocker lock(&m_state->mutex);
        if (m_state->done) return;
        m_state->done = true; emit finished();
    }
protected:
    template<class Job>
    void start(QThreadPool *pool, Job job, int priority = 0) {
        pool->start([state = m_state, job = std::move(job)]() mutable {
            if (state->cancelled.load()) return;
            QImage image = job();
            QMutexLocker lock(&state->mutex);
            if (!state->response || state->done) return;
            state->done = true; state->image = std::move(image); AsyncImageResponse *response = state->response;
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

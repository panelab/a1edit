#pragma once
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <QtGlobal>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <memory>
#include <functional>
#include <condition_variable>
#include <thread>
#include <vector>
inline QThreadPool *pixelPool() {
    static QThreadPool *pool = [] {
        auto *created = new QThreadPool;
        created->setMaxThreadCount(std::max(1, std::min(16, QThread::idealThreadCount()) - 1)); created->setExpiryTimeout(30000);
        return created;
    }();
    return pool;
}

template <typename F>
void parallelFor(int count, qint64 work, F &&f) {
    const int cores = std::max(1, QThread::idealThreadCount());
    const int threads = work < 200000 ? 1 : std::min({cores, count, 16});
    if (threads <= 1) { f(0, count); return; }
    struct Shared {
        std::mutex mutex;
        std::condition_variable idle;
        bool closed = false;
        int active = 0;
        std::function<void()> *work = nullptr;
    };
    std::atomic<int> next{0};
    const int chunk = std::max(1, count / (threads * 4));
    std::function<void()> run = [&] {
        for (;;) {
            const int begin = next.fetch_add(chunk);
            if (begin >= count) return;
            f(begin, std::min(count, begin + chunk));
        }
    };
    auto shared = std::make_shared<Shared>();
    shared->work = &run;
    QThreadPool *pool = pixelPool();
    for (int i = 1; i < threads; ++i)
        pool->start([shared] {
            {
                std::lock_guard lock(shared->mutex);
                if (shared->closed) return;
                ++shared->active;
            }
            (*shared->work)();
            std::lock_guard lock(shared->mutex);
            if (--shared->active == 0) shared->idle.notify_all();
        });
    run();
    std::unique_lock lock(shared->mutex);
    shared->closed = true; shared->idle.wait(lock, [&] { return shared->active == 0; });
}

inline std::atomic<bool> &shutdownFlag() { static std::atomic<bool> flag{false}; return flag; }
inline void requestShutdown() { shutdownFlag().store(true, std::memory_order_release); }
inline void resetShutdown() { shutdownFlag().store(false, std::memory_order_release); }
inline bool shuttingDown() { return shutdownFlag().load(std::memory_order_acquire); }
inline thread_local bool t_backgroundThread = false;
void lowerThisThreadPriority();
inline void becomeBackgroundThread() {
    if (t_backgroundThread) return;
    t_backgroundThread = true; lowerThisThreadPriority();
}
inline bool isBackgroundThread() { return t_backgroundThread; }

inline std::atomic<bool> g_playbackActive{false};
inline void setPlaybackActive(bool active) { g_playbackActive.store(active, std::memory_order_relaxed); }
inline bool playbackActive() { return g_playbackActive.load(std::memory_order_relaxed); }
inline void yieldToPlayback(int mostMs = 60000) {
    if (QThread::idealThreadCount() > 4) return;
    for (int waited = 0; playbackActive() && waited < mostMs; waited += 50) QThread::msleep(50);
}

void raiseThreadPriority();
inline QThreadPool *backgroundPool() {
    static QThreadPool *pool = [] {
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(std::max(1, QThread::idealThreadCount() / 2)); created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return pool;
}

inline constexpr int kIoThreads = 6, kIoThreadsRotational = 2;
inline QThreadPool *ioPool() {
    static QThreadPool *pool = [] {
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(kIoThreads);
        return created;
    }();
    return pool;
}

inline QThreadPool *processPool() {
    static QThreadPool *pool = [] {
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(2); created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return pool;
}

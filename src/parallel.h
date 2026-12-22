#pragma once

#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <QtGlobal>
#include <algorithm>
// The system headers for thread priorities stay in parallel.cpp: this header
// is included almost everywhere, and windows.h defines `small`, `near`,
// `far`, min and max, which broke every file using those as names.
#include <atomic>
#include <mutex>
#include <memory>
#include <functional>
#include <condition_variable>
#include <thread>
#include <vector>

// Threads for parallelFor: made once and kept (starting and joining up to
// 16 std::threads per call cost tens of microseconds each, per pass, per
// frame). Not owned by the application: its idle threads simply end with
// the process.
inline QThreadPool *pixelPool()
{
    static QThreadPool *pool = [] {
        auto *created = new QThreadPool;
        created->setMaxThreadCount(std::max(1, std::min(16, QThread::idealThreadCount()) - 1));
        created->setExpiryTimeout(30000);
        return created;
    }();
    return pool;
}

// Set on a thread that paints a picture someone may stop wanting (a canceled
// export): once the flag it points at is true, what's left of the picture's
// layers and effects is skipped, and what comes back is thrown away.
inline const std::atomic<bool> *&paintStop()
{
    thread_local const std::atomic<bool> *stop = nullptr;
    return stop;
}
inline bool paintStopped()
{
    const std::atomic<bool> *stop = paintStop();
    return stop && stop->load(std::memory_order_relaxed);
}

// Runs f(begin, end) over [0, count) split across the cores, for pixel
// loops whose rows (or columns) don't depend on each other. `work` is about
// how many pixels it touches: small jobs stay on the calling thread, where
// handing them out would cost more than they save. The caller works too,
// taking chunks until none are left, so a call made from a pool thread (or
// while the pool is busy) still finishes; helpers that never got going are
// taken back from the queue before it returns.
template <typename F>
void parallelFor(int count, qint64 work, F &&f)
{
    const int cores = std::max(1, QThread::idealThreadCount());
    const int threads = work < 200000 ? 1 : std::min({cores, count, 16});
    if (threads <= 1) {
        f(0, count);
        return;
    }
    // What the helpers share. They outlive the call only as far as seeing
    // `closed` and leaving: `work` points at this call's loop until then.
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
            if (begin >= count)
                return;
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
                if (shared->closed)
                    return; // started after the work was done
                ++shared->active;
            }
            (*shared->work)();
            std::lock_guard lock(shared->mutex);
            if (--shared->active == 0)
                shared->idle.notify_all();
        });
    run();
    std::unique_lock lock(shared->mutex);
    shared->closed = true;
    shared->idle.wait(lock, [&] { return shared->active == 0; });
}

// Set once the app starts quitting, so long-running background workers
// return early and quitting stays under a second (#62, #89).
inline std::atomic<bool> &shutdownFlag()
{
    static std::atomic<bool> flag{false};
    return flag;
}
inline void requestShutdown() { shutdownFlag().store(true, std::memory_order_release); }
inline void resetShutdown() { shutdownFlag().store(false, std::memory_order_release); }
inline bool shuttingDown() { return shutdownFlag().load(std::memory_order_acquire); }

// Background work (thumbnails, waveforms, conforming audio): it runs at a
// lower priority so that on a two-core machine playback and the interface
// come first. Not idle priority, which a busy machine never gets around
// to; a job holding a lock the interface wants would then hang it. On
// Linux, where Qt's thread priorities do nothing for ordinary threads,
// the thread gets a nice value instead (inherited by the threads it
// starts, such as a decoder's). Call first thing in each job; it's cheap
// after the first time on a thread.
inline thread_local bool t_backgroundThread = false;
void lowerThisThreadPriority(); // parallel.cpp
inline void becomeBackgroundThread()
{
    if (t_backgroundThread)
        return;
    t_backgroundThread = true;
    lowerThisThreadPriority();
}
inline bool isBackgroundThread()
{
    return t_backgroundThread;
}

// Whether a monitor is playing, kept by main() from the players. On a
// machine with four threads or fewer, playback needs all of them: jobs
// nobody is waiting on (thumbnails, waveform peaks, spectrograms) call
// yieldToPlayback() first thing and start when it stops. With more cores
// the low priority above is enough and nothing waits. A job is held a
// minute at most, so a sequence left looping still gets its thumbnails.
inline std::atomic<bool> g_playbackActive{false};
inline void setPlaybackActive(bool active) { g_playbackActive.store(active, std::memory_order_relaxed); }
inline bool playbackActive() { return g_playbackActive.load(std::memory_order_relaxed); }
inline void yieldToPlayback(int mostMs = 60000)
{
    if (QThread::idealThreadCount() > 4)
        return;
    for (int waited = 0; playbackActive() && waited < mostMs; waited += 50)
        QThread::msleep(50);
}

// For the one thread that must not be late (the audio mix): above the
// interface, below the device's own callback. Linux lets an ordinary user
// lower a nice value only within RLIMIT_NICE; refused, it stays as it was.
void raiseThreadPriority(); // parallel.cpp

// A pool for such work: half the cores at most, so one of two stays for
// playback. Decoders opened there decode with one thread (VideoDecoder)
// rather than starting as many again as there are cores.
inline QThreadPool *backgroundPool()
{
    static QThreadPool *pool = [] {
        // Owned by the application (which waits for it at exit) when made on
        // its thread; main() asks for it first thing so that it is.
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(std::max(1, QThread::idealThreadCount() / 2));
        created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return pool;
}

// Six readers suit an SSD. A hard disk has one set of heads: six probes at
// once on it take longer than two, and everything else on the disk waits.
// Settings::noteMediaDisk drops the pool to two when media is on one.
inline constexpr int kIoThreads = 6, kIoThreadsRotational = 2;

// File and media I/O that may block (probing, walking folders, the media
// cache): its own few threads, so a probe never queues behind minutes-long
// jobs in the global pool, and those jobs never wait for a slow disk.
inline QThreadPool *ioPool()
{
    static QThreadPool *pool = [] {
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(kIoThreads);
        return created;
    }();
    return pool;
}

// Jobs that mostly wait on another program (ffmpeg joins, caption
// extraction, encoder trials): two at a time, so a card of 200 clips
// doesn't start 200 programs at once or starve the other pools.
inline QThreadPool *processPool()
{
    static QThreadPool *pool = [] {
        QCoreApplication *app = QCoreApplication::instance();
        auto *created = new QThreadPool(app && app->thread() == QThread::currentThread() ? app : nullptr);
        created->setMaxThreadCount(2);
        created->setThreadPriority(QThread::LowPriority);
        return created;
    }();
    return pool;
}

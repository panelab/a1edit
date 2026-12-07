#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

struct Effect;

// A render the compositor plays in place of a clip's own media once it
// exists in the cache: Warp Stabilizer's stabilized file (vid.stab's
// analysis, then its transform), Optical Flow's retimed file
// (minterpolate), a Morph Cut's in-between frames (minterpolate from the
// last outgoing frame to the first incoming one, face-aligned when both
// show a face) or Pixel Motion Blur's blurred footage (pixelblur.cpp, which
// pipes frames through the ffmpeg binary like the rest).
struct MediaJob {
    enum Kind { Stabilize, OpticalFlow, MorphCut, PixelBlur };
    Kind kind = Stabilize;
    QString source; // the file read
    QString output; // the finished file in the cache
    // Who asked, for renders a setting changes while it is dragged (Pixel
    // Motion Blur): a newer request from the same owner replaces a queued
    // or running one, and starts only after the setting rests a moment.
    QString owner;

    // Warp Stabilizer
    QString analysis;       // vid.stab's motion file from step 1
    int smoothing = 15;     // frames each side the camera path is averaged over
    bool tripod = false;    // No Motion
    int framing = 1;        // 0 stabilize only, 1 crop and auto-scale, 2 synthesize edges
    double zoom = 0;        // Additional Scale over 100%, in percent

    // Optical Flow
    double factor = 1;      // source seconds per second of the output
    int fpsNum = 30, fpsDen = 1;
    bool deep = false;      // encode 10-bit, for 10-bit sources (runNow() finds out)

    // Morph Cut: `source` at `fromSeconds` into `incoming` at `toSeconds`, in
    // `frames` steps (frames + 1 pictures, the first and last the two
    // ends), each `width` x `height`, the k-th at k / frames seconds.
    QString incoming;
    double fromSeconds = 0, toSeconds = 0;
    int frames = 0, width = 0, height = 0;
    // Set by runNow(): the two pictures as stills, and when a face shows in
    // both, the incoming one moved so its face sits on the outgoing face
    // (stillB), with how: the incoming face is `faceScale` times the
    // outgoing one, centered at faceB where the outgoing one is at faceA.
    QString stillA, stillB;
    bool faceAligned = false;
    double faceScale = 1;
    double faceAx = 0, faceAy = 0, faceBx = 0, faceBy = 0;

    // Pixel Motion Blur: the shutter's length in source frames, Shutter
    // Samples (0 Draft, 1 Full) and Vector Detail (0 Low, 1 Medium, 2 High).
    double exposure = 0;
    int quality = 1, detail = 1;

    QString label() const;
    int steps() const { return kind == Stabilize ? 2 : 1; }
    // ffmpeg's arguments for `step` (0-based), writing `target`, run in the
    // cache folder so the motion file needs no escaping in the filter.
    QStringList arguments(int step, const QString &target) const;

    static MediaJob stabilize(const QString &source, const Effect &warp);
    static MediaJob opticalFlow(const QString &source, double factor, int fpsNum, int fpsDen);
    static MediaJob pixelBlur(const QString &source, double exposure, int quality, int detail);
    static MediaJob morphCut(const QString &from, double fromSeconds, const QString &to, double toSeconds, int frames,
                             int width, int height);
};

// Runs MediaJobs one at a time on a worker thread. The render threads ask
// for them as they meet clips that need one; the Progress panel and the
// monitors' banners read the state back.
class MediaJobs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)

public:
    static MediaJobs *instance();

    // Thread safe. Queues the job unless its output exists or it is
    // already queued or running. Returns at once. A job with an owner goes
    // to the front, replaces (and stops) that owner's other job, and waits
    // kSettleMs first, so dragging a slider starts one render on release;
    // `now` skips the wait and forgets an earlier failure (Render Now).
    void request(const MediaJob &job, bool now = false);
    static constexpr int kSettleMs = 600;
    // Thread safe. Drops queued and running jobs whose owner starts with
    // `prefix` but isn't in `owners` (the effect that wanted them is gone).
    void retainOwners(const QString &prefix, const QSet<QString> &owners);
    // Thread safe. Whether any job with an owner is queued or running.
    bool hasOwned() const;
    // Thread safe. Whether this output failed or was stopped this session.
    bool failed(const QString &output) const;
    // Thread safe. For a job's output: -1 not known, 0 queued, else the
    // step running (1 or 2), with its progress.
    int state(const QString &output, double *progress = nullptr) const;
    // Runs a job to the end on the calling thread (export, tests). The
    // result is written beside its final name and renamed into place.
    static bool runNow(const MediaJob &job, const std::function<bool(double)> &progress, QString *error);

    bool busy() const;
    double progress() const;
    QString current() const;
    int queued() const;
    Q_INVOKABLE void cancelAll();

signals:
    void changed();
    void finished(const QString &output);
    void message(const QString &text);

private:
    MediaJobs();
    void work();
    void shutdown();
    void notify();

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    QVector<MediaJob> m_queue;
    // When each queued output may start (owned jobs wait for the setting
    // to rest); missing means at once.
    QHash<QString, std::chrono::steady_clock::time_point> m_notBefore;
    QSet<QString> m_skip; // failed or stopped this session
    MediaJob m_running;
    bool m_hasRunning = false;
    int m_step = 0;
    double m_progress = 0;
    bool m_quit = false;
    std::atomic<bool> m_cancel{false};
    // The running job was replaced by a newer one from its owner: stopped,
    // but neither failed nor to be skipped.
    std::atomic<bool> m_superseded{false};
};

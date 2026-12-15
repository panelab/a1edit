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
struct MediaJob {
    enum Kind { Stabilize, OpticalFlow, MorphCut, PixelBlur };
    Kind kind = Stabilize;
    QString source;
    QString output;
    QString owner;
    QString analysis;
    int smoothing = 15;
    bool tripod = false;
    int framing = 1;
    double zoom = 0;
    double factor = 1;
    int fpsNum = 30, fpsDen = 1;
    bool deep = false;
    QString incoming;
    double fromSeconds = 0, toSeconds = 0;
    int frames = 0, width = 0, height = 0;
    QString stillA, stillB;
    bool faceAligned = false;
    double faceScale = 1;
    double faceAx = 0, faceAy = 0, faceBx = 0, faceBy = 0;
    double exposure = 0;
    int quality = 1, detail = 1;
    QString label() const;
    int steps() const { return kind == Stabilize ? 2 : 1; }
    QStringList arguments(int step, const QString &target) const;
    static MediaJob stabilize(const QString &source, const Effect &warp);
    static MediaJob opticalFlow(const QString &source, double factor, int fpsNum, int fpsDen);
    static MediaJob pixelBlur(const QString &source, double exposure, int quality, int detail);
    static MediaJob morphCut(const QString &from, double fromSeconds, const QString &to, double toSeconds, int frames, int width, int height);
};
class MediaJobs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
public:
    static MediaJobs *instance();
    void request(const MediaJob &job, bool now = false);
    static constexpr int kSettleMs = 600;
    void retainOwners(const QString &prefix, const QSet<QString> &owners);
    bool hasOwned() const;
    bool failed(const QString &output) const;
    int state(const QString &output, double *progress = nullptr) const;
    static bool runNow(const MediaJob &job, const std::function<bool(double)> &progress, QString *error);
    bool busy() const;
    double progress() const;
    QString current() const;
    int queued() const;
    Q_INVOKABLE void cancelAll();
signals:
    void changed(); void finished(const QString &output); void message(const QString &text);
private:
    MediaJobs(); void work(); void shutdown(); void notify(); mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    QVector<MediaJob> m_queue;
    QHash<QString, std::chrono::steady_clock::time_point> m_notBefore;
    QSet<QString> m_skip;
    MediaJob m_running;
    bool m_hasRunning = false;
    int m_step = 0;
    double m_progress = 0;
    bool m_quit = false;
    std::atomic<bool> m_cancel{false};
    std::atomic<bool> m_superseded{false};
};

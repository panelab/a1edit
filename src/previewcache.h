#pragma once

#include "timelinestate.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <atomic>

class QThread;
class QThreadPool;
class QTimer;

// Render previews, as Premiere's Render In to Out: a stretch of the sequence
// rendered once to a file, then played from that file while nothing in the
// stretch changes. Each preview is keyed by a signature of everything that
// shapes its frames, so any edit inside it (and only inside it) puts it out
// of date. Also computes the render bar: red where playback is likely to
// drop frames, yellow where effects run live, green where previews cover it.
class PreviewCache : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList renderBar READ renderBar NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)

public:
    static PreviewCache *instance();
    ~PreviewCache() override;
    // Stops a render still running and waits for its thread: at quit, before
    // the application it draws with goes away.
    void shutdown();

    // The current scene, from the main thread on every edit.
    void setScene(const SequenceSet &scene);
    QVariantList renderBar() const; // [{from, to, state: "rendered" | "heavy" | "live" | "smart"}]
    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }

    // Renders [from, to) of the open sequence in the background; only the
    // parts not already covered and not plain media get rendered. minCost 2
    // renders red stretches only (Render Effects In to Out).
    Q_INVOKABLE void render(qint64 from, qint64 to, int minCost = 1);
    // Sequence > Render Audio: the mix of [from, to) alone, to an audio
    // preview the program monitor plays instead of mixing live.
    Q_INVOKABLE void renderAudio(qint64 from, qint64 to);
    Q_INVOKABLE int audioPreviewCount() const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    Q_INVOKABLE void deleteAll();
    Q_INVOKABLE void deleteRange(qint64 from, qint64 to);

    // Any thread: the preview file showing `frame` of sequence `root`, and
    // the microsecond to read from it.
    bool lookup(int root, qint64 frame, QString *path, qint64 *us) const;
    // Any thread: a preview that covers all of [from, to) of `scene`'s root
    // and was rendered from exactly what `scene` has there (an export of an
    // older or newer state gets none), with where in it `from` starts.
    bool previewFor(const SequenceSet &scene, qint64 from, qint64 to, QString *path, double *startSeconds) const;

    // `mtimes` (optional) remembers each media file's modification time
    // across calls, so checking many previews stats each file once.
    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to, QHash<QString, qint64> *mtimes = nullptr);
    // Indexed batch signing (#123): computes byte-for-byte identical signatures
    // for many ranges in O(C log C + R (log C + K)) by reusing scene-wide JSON
    // and binary-searching overlapping clips/captions.
    static QVector<QByteArray> signatures(const SequenceSet &scene, const QVector<QPair<qint64, qint64>> &ranges, QHash<QString, qint64> *mtimes = nullptr);
    // Compact JSON of a nested sequence's TimelineState, cached across
    // revalidation passes keyed by TimelineState::operator== (bounded, thread-safe).
    static QByteArray nestedSequenceJson(int id, const TimelineState &state);
    // 2 heavy, 1 live effects, 0 plain media, for one frame of the root.
    static int cost(const SequenceSet &scene, qint64 frame);
    // cost() at each of a sorted list of frames, in one pass.
    static QVector<int> costs(const SequenceSet &scene, const QVector<qint64> &points);

    // Scratch Disks > Video Previews and Audio Previews: empty keeps them
    // in the media cache's previews folder. Previews already rendered
    // elsewhere stay there and are found again if the folder comes back.
    void setFolders(const QString &video, const QString &audio);
    QString audioDirectory() const;

signals:
    void changed();
    void busyChanged();
    void progressChanged();
    void message(const QString &text);

private:
    struct Segment {
        qint64 from = 0;
        qint64 to = 0;
        QByteArray signature;
        QString path;
    };
    // Sorted interval index for O(log N) lookup() preserving original m_valid precedence (#122).
    struct IndexedSegment {
        Segment segment;
        int order = 0;
        qint64 maxTo = 0;
    };
    void rebuildValidIndexLocked();
    explicit PreviewCache(QObject *parent = nullptr);
    void revalidate();
    void revalidateAsync();
    void sweepMissing(); // preview files gone from disk, looked for on an I/O thread
    // Runs a revalidate the last setScene put off, now.
    void flushPending();
    // The render bar from the scene and valid previews; emits changed()
    // when `announce` and it moved.
    void updateBar(bool announce);
    // Which stretches a ProRes or DNxHR preview render would smart render
    // (copy from the source), worked out on m_smartPool for the bar.
    void startSmartForecast();
    QString directory() const;
    void loadIndex();
    void saveIndex() const;
    bool m_indexLoaded = false;
    QString m_videoFolder;
    QString m_audioFolder;

    SequenceSet m_scene;
    QVector<Segment> m_all;            // every preview on disk (main thread)
    mutable QMutex m_mutex;
    QVector<Segment> m_valid;          // the ones the current scene can use
    QVector<IndexedSegment> m_validIndex; // sorted by from with prefix maxTo (#122)
    int m_validFpsNum = 30;
    int m_validFpsDen = 1;
    int m_validRoot = -1;
    // setScene re-signs the previews a moment after the edits stop (it
    // was a stat and a hash of every clip per preview, on every drag step);
    // until then none is used, so a stale one never plays.
    bool m_validFresh = true;
    QTimer *m_revalidateTimer = nullptr;
    QElapsedTimer m_pendingSince;
    QVariantList m_bar;
    // updateBar()'s intervals and costs, and the root they were made for.
    QVector<qint64> m_barPoints;
    QVector<int> m_barLevels;
    // previewFor()'s segments already re-signed against a scene (m_mutex).
    struct Verified { SequenceSet scene; QString path; QByteArray signature; qint64 at = 0; };
    mutable QVector<Verified> m_verified;
    SequenceSet m_barScene;
    bool m_barSceneValid = false;
    // The bar is rebuilt at most every 120 ms, not on each edit: rebuilding
    // it was 1.2 ms of every drag step at 500 clips. Read early, it's made
    // then.
    bool m_barDirty = false;
    bool m_sweeping = false;
    QElapsedTimer m_sweepClock, m_mtimesClock;
    QHash<QString, qint64> m_mtimes; // media modification times, kept two seconds
    quint64 m_mtimesEpoch = 0;
    QTimer *m_barTimer = nullptr;
    QThreadPool *m_revalidatePool = nullptr;
    std::atomic<quint64> m_revalidateGen{0};
    quint64 m_audioToken = 0;
    bool m_revalidateRunning = false;
    bool m_revalidatePending = false;
    QThreadPool *m_smartPool = nullptr;
    QVector<QPair<qint64, qint64>> m_smart; // sorted, apart
    quint64 m_smartGeneration = 0;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_cancel{false};
    bool m_busy = false;
    double m_progress = 0;
};

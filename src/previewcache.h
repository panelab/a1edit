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
class QTimer;
class PreviewCache : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList renderBar READ renderBar NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
public:
    static PreviewCache *instance();
    ~PreviewCache() override; void shutdown(); void setScene(const SequenceSet &scene);
    QVariantList renderBar() const;
    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }
    Q_INVOKABLE void render(qint64 from, qint64 to, int minCost = 1);
    Q_INVOKABLE void renderAudio(qint64 from, qint64 to);
    Q_INVOKABLE int audioPreviewCount() const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    Q_INVOKABLE void deleteAll();
    Q_INVOKABLE void deleteRange(qint64 from, qint64 to);
    bool lookup(int root, qint64 frame, QString *path, qint64 *us) const;
    bool previewFor(const SequenceSet &scene, qint64 from, qint64 to, QString *path, double *startSeconds) const;
    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to, QHash<QString, qint64> *mtimes = nullptr);
    static QVector<QByteArray> signatures(const SequenceSet &scene, const QVector<QPair<qint64, qint64>> &ranges, QHash<QString, qint64> *mtimes = nullptr);
    static int cost(const SequenceSet &scene, qint64 frame);
    static QVector<int> costs(const SequenceSet &scene, const QVector<qint64> &points);
    void setFolders(const QString &video, const QString &audio);
    QString audioDirectory() const;
signals:
    void changed(); void busyChanged(); void progressChanged(); void message(const QString &text);
private:
    struct Segment {
        qint64 from = 0;
        qint64 to = 0;
        QByteArray signature;
        QString path;
    };
    struct IndexedSegment {
        Segment segment;
        int order = 0;
        qint64 maxTo = 0;
    };
    void rebuildValidIndexLocked(); explicit PreviewCache(QObject *parent = nullptr); void revalidate(); void sweepMissing();
    void flushPending(); void updateBar(bool announce);
    QString directory() const;
    void loadIndex(); void saveIndex() const;
    bool m_indexLoaded = false;
    QString m_videoFolder;
    QString m_audioFolder;
    SequenceSet m_scene;
    QVector<Segment> m_all;
    mutable QMutex m_mutex;
    QVector<Segment> m_valid;
    QVector<IndexedSegment> m_validIndex;
    int m_validFpsNum = 30;
    int m_validFpsDen = 1;
    int m_validRoot = -1;
    bool m_validFresh = true;
    QTimer *m_revalidateTimer = nullptr;
    QElapsedTimer m_pendingSince;
    QVariantList m_bar;
    QVector<qint64> m_barPoints;
    QVector<int> m_barLevels;
    struct Verified { SequenceSet scene; QString path; QByteArray signature; qint64 at = 0; };
    mutable QVector<Verified> m_verified; SequenceSet m_barScene;
    bool m_barSceneValid = false;
    bool m_barDirty = false;
    bool m_sweeping = false;
    QElapsedTimer m_sweepClock, m_mtimesClock;
    QHash<QString, qint64> m_mtimes;
    QTimer *m_barTimer = nullptr;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_cancel{false};
    bool m_busy = false;
    double m_progress = 0;
};

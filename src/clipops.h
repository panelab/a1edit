#pragma once
#include <QFileSystemWatcher>
#include <QSet>
#include <QTimer>
#include "timelinestate.h"
#include <QObject>
#include <vector>
#include <QVariant>
#include <atomic>
#include <functional>
#include <memory>
class MediaPool;
class QProcess;
class Timeline;
class ClipOps : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString task READ task NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
public:
    ClipOps(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr); ~ClipOps() override;
    bool busy() const { return m_process != nullptr || m_measuring; }
    QString task() const { return m_task; }
    double progress() const { return m_progress; }
    Q_INVOKABLE void cancelTask();
    Q_INVOKABLE bool replaceWithClip(const QVariantList &ids, const QString &path, qint64 sourceUs, qint64 frame = -1);
    Q_INVOKABLE bool synchronize(const QVariantList &ids, const QString &mode, const QVariantMap &timecodes = {});
    static int audioLag(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs);
    static double audioDrift(const QString &a, qint64 aStartUs, const QString &b, qint64 bStartUs, qint64 spanUs);
    Q_INVOKABLE int correctDrift(const QVariantList &ids);
    Q_INVOKABLE bool synchronizeLater(const QVariantList &ids, const QString &mode, const QVariantMap &timecodes = {});
    Q_INVOKABLE int mergeClips(const QStringList &paths, const QString &name, const QString &mode, bool removeCameraAudio, bool useAudioTimecode = false);
    Q_INVOKABLE bool isMulticam(int id) const;
    Q_INVOKABLE int cameraCount(int id) const;
    Q_INVOKABLE bool setMulticamAngle(const QVariantList &ids, int angle);
    Q_INVOKABLE bool renderAndReplace(const QVariantList &ids, const QString &folder, bool includeEffects = false);
    Q_INVOKABLE int restoreUnrendered(const QVariantList &ids);
    Q_INVOKABLE bool isRendered(int id) const;
    Q_INVOKABLE bool editInAudioEditor(int id, const QString &folder, const QString &command);
    Q_INVOKABLE bool editOriginal(const QString &path, const QString &command = {});
    Q_INVOKABLE QString newImageFile(const QString &folder, const QString &name, int width, int height);
    Q_INVOKABLE bool sendToCompositor(int id, const QString &folder, const QString &command);
    Q_INVOKABLE int watchCompositorLinks();
    Q_INVOKABLE static QString audioEditor(const QString &command);
    Q_INVOKABLE bool extractAudio(const QStringList &paths, const QString &fallbackFolder, int bin);
    Q_INVOKABLE bool detectScenes(const QVariantList &ids, bool cut, bool subclips, bool markers, double threshold, int bin);
    static QVector<double> sceneChanges(const QString &path, double fromSeconds, double toSeconds, double threshold);
    Q_INVOKABLE bool normalizeMaster(double targetDb);
    double mixPeakDb() const;
    static double peakOf(SequenceSet scene);
    Q_INVOKABLE bool analyzeSequenceLoudness();
    Q_INVOKABLE QVariantMap lastLoudness() const { return m_lastLoudness; }
    static QVariantMap loudnessOf(SequenceSet scene, int threads = 0);
    Q_INVOKABLE int simplifySequence(bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted);
    static void simplify(TimelineState &state, bool removeDisabled, bool closeGaps, bool removeEmptyTracks, bool removeMuted);
    Q_INVOKABLE int autoReframe(int width, int height, const QString &name, int motionPreset = 1);
    Q_INVOKABLE int processAudio(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &folder);
    Q_INVOKABLE bool processFilesLater(const QStringList &paths, const QVariantList &steps, const QString &folder, const QString &name);
    Q_INVOKABLE bool freezeTrackLater(int track, const QString &folder);
    Q_INVOKABLE bool unfreezeTrack(int track);
    Q_INVOKABLE bool previewAudioLater(int id, const QString &op, const QVariantMap &options, qint64 frame, double seconds = 6);
    Q_INVOKABLE bool processAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &folder, const QString &name);
    Q_INVOKABLE int markAudio(const QVariantList &ids, const QString &op, const QVariantMap &options);
    Q_INVOKABLE bool markAudioLater(const QVariantList &ids, const QString &op, const QVariantMap &options, const QString &name);
    static QVector<struct Marker> findAudioMarkers(const TimelineState &state, const QVariantList &ids, const QString &op, const QVariantMap &options);
    Q_INVOKABLE int removeSilences(const QVariantList &ids, const QVariantMap &options);
    Q_INVOKABLE int autoEqSpeech(const QVariantList &ids);
    Q_INVOKABLE int trimToRange(const QVariantList &ids);
    Q_INVOKABLE QVariantList duplicateToNewTrack(const QVariantList &ids);
    Q_INVOKABLE bool crossfadeTracks(const QVariantList &ids, const QString &type);
    Q_INVOKABLE int mixAndRender(const QVariantList &ids, const QString &folder);
    Q_INVOKABLE int alignClips(const QVariantList &ids, const QString &mode, qint64 cursor);
    Q_INVOKABLE QVariantMap audioStats(int id);
    Q_INVOKABLE QVariantMap clipLoudness(int id);
    Q_INVOKABLE QVariantList levelHistogram(const QVariantList &ids);
    Q_INVOKABLE QVariantMap audioContrast(int id);
    Q_INVOKABLE QVariantMap audioSpectrum(int id, int size, int window);
    Q_INVOKABLE bool exportSpectrum(const QString &path, int id, int size, int window);
    Q_INVOKABLE static bool writeText(const QString &path, const QString &text);
    Q_INVOKABLE QString generateAudio(const QString &kind, const QVariantMap &options, const QString &folder, int bin);
    static std::vector<float> generate(const QString &kind, const QVariantMap &options, int rate);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE QVariantMap usageCounts() const;
    Q_INVOKABLE QVariantList usesOf(const QString &key) const;
    Q_INVOKABLE int removeUses(const QStringList &keys);
    Q_INVOKABLE QVariantList automateToSequence(const QVariantList &items, const QVariantMap &options);
    Q_INVOKABLE QVariantList splitEdit(const QString &path, qint64 at, bool insert, qint64 videoInUs, qint64 videoOutUs, qint64 audioInUs, qint64 audioOutUs);
    Q_INVOKABLE int pasteMarkers(const QVariantList &markers, qint64 at);
    Q_INVOKABLE bool deleteHistory(int index);
    Q_INVOKABLE bool analyzeAudioLater(const QString &kind, int id, const QVariantMap &options = {});
    Q_INVOKABLE bool exportSpectrumData(const QString &path, const QVariantList &db, double binHz);
    Q_INVOKABLE bool autoEqSpeechLater(const QVariantList &ids);
    Q_INVOKABLE bool removeSilencesLater(const QVariantList &ids, const QVariantMap &options);
    Q_INVOKABLE bool generateAudioLater(const QString &kind, const QVariantMap &options, const QString &folder, int bin);
    Q_INVOKABLE bool mixAndRenderLater(const QVariantList &ids, const QString &folder);
signals:
    void audioAnalyzed(const QString &kind, int id, const QVariantMap &result); void synchronized(bool ok);
    void autoEqDone(int changed); void silencesRemoved(int removed); void audioGenerated(const QString &path); void mixRendered(int clipId);
    void busyChanged(); void message(const QString &text); void finished(const QString &task); void loudnessMeasured();
    void sequenceLoudnessReady(const QVariantMap &result); void audioMarked(const QString &name, int added);
    void audioProcessed(const QString &name, int changed); void audioPreviewReady(const QString &path); void progressChanged();
private:
    int liftSilences(const QVector<QPair<qint64, qint64>> &spans, bool ripple);
    static std::vector<float> synthesize(const TimelineState &state, const QString &kind, const QVariantMap &options);
    static QString generatedName(const QString &kind);
    struct Job {
        QString program;
        QStringList arguments;
        QString output;
        std::function<void(bool ok, const QString &output, const QByteArray &log)> done;
    };
    bool bakeEffects(const struct Clip &clip, const QString &folder);
    int addAudioMarkers(const QVector<struct Marker> &found);
    int applyProcessed(const QString &op, struct ProcessedBatch batch);
    void enqueue(const QString &task, const Job &job);
    bool synchronizeWith(const QVariantList &ids, const QString &mode, const QVariantMap &timecodes, const QHash<int, int> *lags);
    void runNext(); void finishJob(bool ok); Timeline *m_timeline; MediaPool *m_pool;
    QProcess *m_process = nullptr;
    struct CompositorLink {
        QString dir, original;
        qint64 offsetUs = 0;
        QPair<qint64, qint64> seen{-1, -1}, applied{-1, -1};
    };
    void armCompositorLink(const CompositorLink &link); void launchCompositor(const QString &dir, const QString &command);
    void checkCompositorLinks();
    QHash<QString, CompositorLink> m_links;
    QFileSystemWatcher *m_linkWatcher = nullptr;
    QTimer *m_linkTimer = nullptr;
    void watchEdits(const QString &file);
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_editedTimer = nullptr;
    QSet<QString> m_edited;
    QList<Job> m_queue;
    Job m_current;
    QString m_task;
    bool m_measuring = false;
    double m_progress = -1;
    bool m_previewing = false;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QVariantMap m_lastLoudness;
    QHash<QString, QVariantMap> m_loudness;
    QHash<QString, std::vector<qint64>> m_histograms;
    struct SeqUsageCache {
        QVector<Clip> clips;
        QHash<QString, QPair<int, int>> counts;
    };
    mutable QHash<int, SeqUsageCache> m_usageBySeq; mutable QVariantMap m_usageCache;
    mutable quint64 m_usageRevision = ~quint64(0); mutable bool m_usageCacheValid = false;
};

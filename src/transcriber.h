#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>
#include <memory>
#include "silence.h"
class Timeline;
class Transcriber : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QString engine READ engine NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)
public:
    struct Options {
        QString command;
        QString model;
        QString language = "en";
        bool autoLanguage = false;
        bool speakers = false;
        QString cache = "mediaCache";
        QString cacheFolder;
        bool keepFillers = true;
        QString vocabulary;
        bool skipSilence = true;
    };
    explicit Transcriber(Timeline *timeline, QObject *parent = nullptr); ~Transcriber() override; void setOptions(const Options &options);
    bool busy() const { return !m_current.isEmpty(); }
    double progress() const { return m_progress; }
    QString current() const { return m_current; }
    int queued() const { return int(m_queue.size()); }
    int revision() const { return m_revision; }
    QString engine() const;
    QString model() const;
    QString lastError() const { return m_lastError; }
    Q_INVOKABLE void transcribe(const QStringList &paths);
    Q_INVOKABLE void transcribeWith(const QStringList &paths, const QVariantMap &options);
    Q_INVOKABLE int transcribeSequence();
    Q_INVOKABLE void cancelAll();
    void cancelPaths(const QStringList &paths);
    QStringList pending() const { return m_current.isEmpty() ? m_queue : QStringList{m_current} + m_queue; }
    void setAutoScope(const QString &scope);
    QString autoScope() const { return m_autoScope; }
    void mediaImported(const QStringList &paths);
    Q_INVOKABLE bool hasTranscript(const QString &path) const;
    Q_INVOKABLE QVariantList transcriptOf(const QString &path) const;
    Q_INVOKABLE QVariantList searchTranscripts(const QStringList &paths, const QString &needle, int limit) const;
    Q_INVOKABLE int startSearchTranscripts(const QStringList &paths, const QString &needle, int limit = 60);
    Q_INVOKABLE void cancelSearchTranscripts();
    Q_INVOKABLE bool clearTranscript(const QString &path);
    Q_INVOKABLE bool replaceTranscript(const QString &path, const QVariantList &segments);
    Options options() const { return m_options; }
    Q_INVOKABLE QVariantList sequenceTranscript() const;
    Q_INVOKABLE int sequenceTranscriptRevision() const;
    Q_INVOKABLE QVariantList fillerWords() const;
    Q_INVOKABLE QVariantList pauses(double minSeconds) const;
    Q_INVOKABLE int deleteFillerWords();
    Q_INVOKABLE int deletePauses(double minSeconds, int handleFrames = 2);
    int deleteRanges(const QVariantList &ranges, const QString &label);
    static bool isFiller(const QString &word);
    static QVariantList wordsOf(const QVariantMap &segment);
    Q_INVOKABLE int createCaptions(int maxChars = 42, bool replaceExisting = false);
    Q_INVOKABLE int createCaptionsWith(const QVariantMap &options);
    QStringList sequencePathsWithout() const;
    static QVariantList parseWhisperCpp(const QByteArray &json);
    static QVariantList parseWhisper(const QByteArray &json);
signals:
    void changed(); void message(const QString &text);
    void transcribed(const QString &path); void transcriptSearchReady(int generation, const QVariantList &results);
private:
    void next(); void startEngine();
    void finish(bool ok, const QString &error); void finished(const QString &path, bool ok, const QVariantList &segments, const QString &error);
    void launchEngine();
    static QString findVadModel(const QString &engine, const QString &model);
    static QVector<silence::Range> gateFile(const QString &wav);
    static void writeStoreFile(const QString &store, const QString &path, const QString &engineName, const QVariantList &segments);
    bool m_cancelling = false;
    quint64 m_jobSerial = 0;
    std::shared_ptr<std::atomic<int>> m_searchGen = std::make_shared<std::atomic<int>>(0);
    bool loadStore(const QString &path) const;
    QString storePath(const QString &path) const;
    bool isCpp() const;
    void bump(); void writeStore(const QString &path, const QVariantList &segments) const;
    QString promptText() const;
    QString vadModel() const;
    Timeline *m_timeline; Options m_options;
    QStringList m_queue;
    QString m_current;
    QHash<QString, QVariantMap> m_jobOptions;
    QVariantMap m_job;
    double m_progress = 0;
    int m_revision = 0;
    mutable QString m_engine, m_model; mutable bool m_engineKnown = false, m_modelKnown = false;
    mutable QVariantList m_sequenceTranscript; mutable QByteArray m_sequenceTranscriptFor;
    mutable QByteArray m_fingerprintSeen; mutable int m_fingerprintRevision = 0;
    QByteArray sequenceFingerprint() const;
    mutable bool m_sequenceTranscriptValid = false;
    QString m_lastError;
    qint64 m_durationUs = 0;
    QProcess m_process;
    int m_step = 0;
    std::unique_ptr<QTemporaryDir> m_work;
    QHash<QString, QVariantList> m_memory;
    mutable QSet<QString> m_absent;
    QSet<QString> m_failed;
    QVector<silence::Range> m_gate;
    mutable QString m_vadChecked, m_vadFound;
    QString m_autoScope;
    QTimer *m_autoSync = nullptr;
};

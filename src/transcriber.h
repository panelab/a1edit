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

// Preferences > Media Analysis & Transcription: speech to text on this
// computer with whisper (whisper.cpp's whisper-cli, or OpenAI Whisper /
// faster-whisper), one file at a time in the background. Each file's
// transcript is kept as JSON in the media cache, next to the media or only
// in memory, as the Analysis cache preference says; the Text panel shows
// the active sequence's transcript and makes captions from it.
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
        QString command;      // the engine, or empty to look on PATH
        QString model;        // a ggml model file, or a model name for Whisper
        QString language = "en";
        bool autoLanguage = false;
        bool speakers = false;
        QString cache = "mediaCache"; // mediaCache, nextToMedia, none
        QString cacheFolder;
        // Ask the engine to keep "um" and "uh", which whisper otherwise
        // tidies away, so Filler words has them to find.
        bool keepFillers = true;
        // The project's custom vocabulary, sent as the prompt.
        QString vocabulary;
        // Skip silence before decoding: whisper-cli's --vad, else an
        // energy gate here.
        bool skipSilence = true;
    };
    explicit Transcriber(Timeline *timeline, QObject *parent = nullptr);
    ~Transcriber() override;

    void setOptions(const Options &options);
    bool busy() const { return !m_current.isEmpty(); }
    double progress() const { return m_progress; }
    QString current() const { return m_current; }
    int queued() const { return int(m_queue.size()); }
    int revision() const { return m_revision; }
    // The engine program found, or empty.
    QString engine() const;
    // The model it will use (a file for whisper.cpp), or empty when one is
    // needed and none was found.
    QString model() const;
    QString lastError() const { return m_lastError; }

    Q_INVOKABLE void transcribe(const QStringList &paths);
    // The Transcribe dialog's choices for these files only, over
    // Preferences: language ("auto" to detect), speakers (label speaker
    // turns or not) and channel (0 a mix of all channels, else that
    // channel, from 1).
    Q_INVOKABLE void transcribeWith(const QStringList &paths, const QVariantMap &options);
    // Every file under the active sequence's audio that has no transcript.
    Q_INVOKABLE int transcribeSequence();
    Q_INVOKABLE void cancelAll();
    // Drops just these files: queued ones leave the queue, the one being
    // transcribed stops and the next starts (others' work goes on).
    void cancelPaths(const QStringList &paths);
    // The file being transcribed and those waiting, in order.
    QStringList pending() const { return m_current.isEmpty() ? m_queue : QStringList{m_current} + m_queue; }
    // Preferences > Automatically transcribe: "all" queues every import,
    // "sequence" only the media the active sequence uses (checked two
    // seconds after the edits stop), "" is off. Needs an engine.
    void setAutoScope(const QString &scope);
    QString autoScope() const { return m_autoScope; }
    void mediaImported(const QStringList &paths);
    Q_INVOKABLE bool hasTranscript(const QString &path) const;
    // [{start, end (seconds), text, speaker}] in the file's own time.
    Q_INVOKABLE QVariantList transcriptOf(const QString &path) const;
    // Search panel: segments of these files' transcripts whose text holds
    // `needle` (any case), at most `limit`: [{path, start, end (seconds),
    // text}], files in the order given.
    Q_INVOKABLE QVariantList searchTranscripts(const QStringList &paths, const QString &needle, int limit) const;
    // Non-blocking worker search (#125): returns a monotonic generation id,
    // cancelling any older search in flight; emits transcriptSearchReady().
    Q_INVOKABLE int startSearchTranscripts(const QStringList &paths, const QString &needle, int limit = 60);
    Q_INVOKABLE void cancelSearchTranscripts();
    Q_INVOKABLE bool clearTranscript(const QString &path);
    // A corrected transcript for a file (a word fixed, say), kept as the
    // engine's own would be.
    Q_INVOKABLE bool replaceTranscript(const QString &path, const QVariantList &segments);
    Options options() const { return m_options; }
    // The active sequence's transcript: each audio clip's segments placed
    // where the clip sits, in order: [{start, end (frames), text, speaker,
    // clipId, path}].
    Q_INVOKABLE QVariantList sequenceTranscript() const;
    // Bumps only when what the sequence transcript is made from changed
    // (the audible clips or the transcripts), not on every edit.
    Q_INVOKABLE int sequenceTranscriptRevision() const;
    // Text-based editing. Filler words ("um", "uh"...) in the sequence
    // transcript: [{start, end (frames), text, clipId}].
    Q_INVOKABLE QVariantList fillerWords() const;
    // Pauses: the silences between words of at least `minSeconds`,
    // [{start, end (frames)}].
    Q_INVOKABLE QVariantList pauses(double minSeconds) const;
    // Ripple-deletes the filler words or the pauses (less `handleFrames`
    // at each end, so the words beside them aren't clipped) from every
    // track, as one edit. Returns how many were deleted.
    Q_INVOKABLE int deleteFillerWords();
    Q_INVOKABLE int deletePauses(double minSeconds, int handleFrames = 2);
    // Ripple-deletes [{start, end}] ranges (frames) from every track with
    // Sync Lock on, as one edit named `label`.
    int deleteRanges(const QVariantList &ranges, const QString &label);
    static bool isFiller(const QString &word);
    // A segment's words with times, its own when the engine gave them,
    // else spread over the segment by length: [{start, end (seconds), text}].
    static QVariantList wordsOf(const QVariantMap &segment);

    // Captions from the sequence transcript, one edit; long segments are
    // split to at most `maxChars` per caption. Returns how many.
    Q_INVOKABLE int createCaptions(int maxChars = 42, bool replaceExisting = false);
    // {maxChars, lines (1 or 2), minSeconds, gapFrames, singleWord, replace}
    Q_INVOKABLE int createCaptionsWith(const QVariantMap &options);
    // The paths under the sequence's audio clips with nothing transcribed.
    QStringList sequencePathsWithout() const;

    // For tests and the CLI: parses an engine's JSON output.
    static QVariantList parseWhisperCpp(const QByteArray &json);
    static QVariantList parseWhisper(const QByteArray &json);

signals:
    void changed();
    void message(const QString &text);
    void transcribed(const QString &path);
    void transcriptSearchReady(int generation, const QVariantList &results);

private:
    void next();
    void startEngine();
    void finish(bool ok, const QString &error);
    void finished(const QString &path, bool ok, const QVariantList &segments, const QString &error);
    void launchEngine();
    static QString findVadModel(const QString &engine, const QString &model);
    static QVector<silence::Range> gateFile(const QString &wav);
    static void writeStoreFile(const QString &store, const QString &path, const QString &engineName, const QVariantList &segments);
    bool m_cancelling = false; // cancelAll() is killing the process
    quint64 m_jobSerial = 0; // bumps per job and on cancel; late worker results check it
    std::shared_ptr<std::atomic<int>> m_searchGen = std::make_shared<std::atomic<int>>(0);
    bool loadStore(const QString &path) const;
    QString storePath(const QString &path) const;
    bool isCpp() const;
    void bump();
    void writeStore(const QString &path, const QVariantList &segments) const;
    QString promptText() const;
    QString vadModel() const;

    Timeline *m_timeline;
    Options m_options;
    QStringList m_queue;
    QString m_current;
    QHash<QString, QVariantMap> m_jobOptions; // per file, from transcribeWith
    QVariantMap m_job;                        // the current file's
    double m_progress = 0;
    int m_revision = 0;
    mutable QString m_engine, m_model; // found once per set of options
    mutable bool m_engineKnown = false, m_modelKnown = false;
    // sequenceTranscript(), built once per change: the Text panel and the
    // transcript tools read it many times per edit.
    mutable QVariantList m_sequenceTranscript;
    mutable QByteArray m_sequenceTranscriptFor;      // the fingerprint it was built for
    mutable QByteArray m_fingerprintSeen;
    mutable int m_fingerprintRevision = 0;
    QByteArray sequenceFingerprint() const;
    mutable bool m_sequenceTranscriptValid = false;
    QString m_lastError;
    qint64 m_durationUs = 0;
    QProcess m_process;
    int m_step = 0; // 1 extracting audio, 2 transcribing
    std::unique_ptr<QTemporaryDir> m_work;
    QHash<QString, QVariantList> m_memory;   // transcripts, by media path
    // Files looked for with no stored transcript, so a search over a big
    // project opens no file twice; cleared whenever transcripts change.
    mutable QSet<QString> m_absent;
    QSet<QString> m_failed;
    QVector<silence::Range> m_gate; // the kept stretches of a gated file
    mutable QString m_vadChecked, m_vadFound;
    QString m_autoScope;
    QTimer *m_autoSync = nullptr;
};

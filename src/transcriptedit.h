#pragma once
#include <atomic>
#include <memory>
#include "silence.h"
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
class Transcriber;
class Timeline;
class Project;
namespace transcript {
QVariantList words(const QVariantList &sequenceLines);
QVariantList find(const QVariantList &words, const QString &phrase);
QVariantMap span(const QVariantList &words, int from, int to);
QVariantList fillers(const QVariantList &words, const QStringList &extra = {});
QStringList defaultFillerPhrases();
QVariantList censored(const QVariantList &words, const QStringList &list);
QVariantList sentences(const QVariantList &words, qint64 pauseFrames);
QVariantList repeatedTakes(const QVariantList &words, double threshold = 0.6, int lookahead = 2, qint64 pauseFrames = 15);
double similarity(const QString &a, const QString &b);
QVariantList alignScript(const QVariantList &words, const QString &script, int maxChars = 42, qint64 pauseFrames = 30);
QVariantList lowConfidence(const QVariantList &words, double threshold = 0.5);
QVariantList ungate(const QVariantList &segments, const QVector<silence::Range> &regions, int rate);
QVector<QPair<int, QString>> spellingFixes(const QStringList &current, const QStringList &corrected);
QStringList wordsOfExportedText(const QString &text);
QVariantList singleSpeaker(const QVariantList &segments);
QString speakerName(const QVariantMap &names, const QVariant &speaker);
bool fixWordInSegments(QVariantList &segments, int segment, int word, const QString &text);
QString replaceWord(const QString &text, const QString &from, const QString &to);
}

class TranscriptTools : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList previewRanges READ previewRanges NOTIFY previewChanged)
    Q_PROPERTY(QString previewKind READ previewKind NOTIFY previewChanged)
    Q_PROPERTY(bool silenceBusy READ silenceBusy NOTIFY silenceProgressChanged)
    Q_PROPERTY(double silenceProgress READ silenceProgress NOTIFY silenceProgressChanged)
public:
    TranscriptTools(Transcriber *transcriber, Timeline *timeline, Project *project = nullptr, QObject *parent = nullptr);
    Q_INVOKABLE QVariantList words() const;
    Q_INVOKABLE QVariantList find(const QString &phrase) const;
    Q_INVOKABLE QVariantList searchMedia(const QString &phrase, const QStringList &paths, int limit = 500) const;
    Q_INVOKABLE QVariantList fillerHits(const QStringList &extra = {}) const;
    Q_INVOKABLE QVariantList censoredHits(const QStringList &list) const;
    Q_INVOKABLE QVariantMap censorTargets(const QVariantList &hits) const;
    Q_INVOKABLE bool exportWordList(const QString &path, const QStringList &list) const;
    Q_INVOKABLE QStringList importWordList(const QString &path) const;
    Q_INVOKABLE QVariantList repeatedTakes(double threshold = 0.6) const;
    Q_INVOKABLE QVariantList lowConfidence(double threshold = 0.5) const;
    Q_INVOKABLE QVariantList silences(double thresholdDb = -45, double minSeconds = 0.5, double padSeconds = 0.1) const;
    Q_INVOKABLE void findSilences(double thresholdDb = -45, double minSeconds = 0.5, double padSeconds = 0.1);
    Q_INVOKABLE void cancelSilences() { m_silenceCancel->store(true); }
    bool silenceBusy() const { return m_silenceBusy; }
    double silenceProgress() const { return m_silenceProgress; }
    Q_INVOKABLE bool cutWords(int from, int to);
    Q_INVOKABLE int alignScript(const QString &script, int maxChars = 42, bool replaceExisting = true);
    Q_INVOKABLE int deleteRanges(const QVariantList &ranges, const QString &label);
    Q_INVOKABLE bool fixWord(int index, const QString &text);
    Q_INVOKABLE bool renameSpeaker(const QVariant &speaker, const QString &name);
    Q_INVOKABLE QString speakerName(const QVariant &speaker) const;
    Q_INVOKABLE QVariantMap speakerNames() const;
    Q_INVOKABLE QStringList speakers() const;
    Q_INVOKABLE int deleteSpeaker(const QVariant &speaker);
    Q_INVOKABLE int replaceWords(const QString &find, const QString &replace, bool caseSensitive = false);
    Q_INVOKABLE QString transcriptText(const QString &format) const;
    Q_INVOKABLE bool exportTranscript(const QString &path, const QString &format) const;
    Q_INVOKABLE int importCorrections(const QString &textPath, const QString &mediaPath = QString());
    Q_INVOKABLE int transcribeScope(const QString &scope, int bin = 0, const QVariantMap &options = {});
    QVariantList previewRanges() const { return m_preview; }
    QString previewKind() const { return m_previewKind; }
    Q_INVOKABLE void setPreview(const QVariantList &ranges, const QString &kind);
    Q_INVOKABLE void clearPreview() { setPreview({}, {}); }
    Q_INVOKABLE int applyPreview();
signals:
    void previewChanged(); void speakersChanged(); void silenceProgressChanged(); void silencesFound(const QVariantList &ranges);
private:
    Transcriber *m_transcriber; Timeline *m_timeline; Project *m_project;
    QVariantList m_preview;
    QString m_previewKind;
    bool m_silenceBusy = false;
    double m_silenceProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_silenceCancel = std::make_shared<std::atomic<bool>>(false);
};

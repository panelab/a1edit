#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <functional>

class MediaPool;
class Timeline;

// Voice recording's clip tools on the timeline (the Voice sequence, an
// audio-only sequence recorded line by line): Merge Clips renders audio
// clips into one file and puts it in their place.
class VoiceSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    static constexpr int Rate = 48000;

    VoiceSession(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);

    bool busy() const { return m_busy; }

    // Renders the audio clips `ids` (gaps silent, overlaps summed, each
    // clip's Volume level applied) into one WAV in `folder`, on a worker,
    // and puts it in their place: one clip on the earliest one's track from
    // its start, as one undo step.
    Q_INVOKABLE bool mergeClips(const QVariantList &ids, const QString &folder);

    struct Part {
        QString path;
        qint64 start = 0;  // output samples
        qint64 length = 0; // samples
        qint64 in = 0;     // source samples
        double gain = 1;
        int sourceChannels = 1; // read raw: mono as is, two as left and right, more folded
    };
    // Writes `parts` mixed into a 32-bit float WAV at `path` of `length`
    // samples and `channels` (1 or 2). Streams in blocks, a decoder open
    // only while its part is playing. False if the file can't be written.
    static bool render(const QVector<Part> &parts, qint64 length, int channels, const QString &path, QString *error = nullptr);

signals:
    void busyChanged();
    void message(const QString &text);

private:
    // The project's "Voice" bin, made the first time it's needed.
    int bin();
    bool collect(const QVariantList &ids, QVector<Part> &parts, qint64 &length, qint64 &first, int &track, int &channels) const;
    // Renders on a worker, then `done(path, first, track)` on this thread (not if it failed).
    bool renderLater(const QVariantList &ids, const QString &folder, const QString &name,
                     std::function<void(const QString &path, qint64 first, int track)> done);

    QPointer<Timeline> m_timeline;
    MediaPool *m_pool = nullptr;
    bool m_busy = false;
};

#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <functional>

class MediaPool;
class Timeline;

// The timeline panel's Voice tab: an audio-only multitrack session of its
// own (Audacity's project, Audition's multitrack), for recording a voice
// line by line and cutting it, apart from the sequence. It is a second
// Timeline, so clips, waveforms, mute and solo, volume, undo and playback
// (a second Player) are the sequence's own; this keeps it saved beside the
// project's recordings and renders clips into one file, for Merge Clips and
// Send to Sequence.
class VoiceSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString file READ file NOTIFY fileChanged)

public:
    // Sequence frames a second in a session: fine enough to cut between
    // words, and a whole 800 samples at 48 kHz.
    static constexpr int Fps = 60;
    static constexpr int Rate = 48000;

    VoiceSession(Timeline *voice, Timeline *sequence, MediaPool *pool, QObject *parent = nullptr);
    ~VoiceSession() override;

    bool busy() const { return m_busy; }
    QString file() const { return m_file; }

    // Loads the session saved at `file`, or starts an empty one (three
    // audio tracks) there; every edit after is saved back to it.
    Q_INVOKABLE void open(const QString &file);
    // Renders `ids` (gaps silent, overlaps summed, each clip's volume
    // applied) into one WAV in `folder` and puts it in their place: one
    // clip on the topmost of their tracks, from the first one's start, as
    // one undo step.
    Q_INVOKABLE bool mergeClips(const QVariantList &ids, const QString &folder);
    // Renders `ids` the same way and places the file on the sequence's
    // `track` at `frame` (the sequence's own frames).
    Q_INVOKABLE bool sendToSequence(const QVariantList &ids, const QString &folder, int track, qint64 frame);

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
    void fileChanged();
    void message(const QString &text);

private:
    // The clips `ids` as parts from the first one's start, with the
    // session frame that start is at and their topmost track.
    bool collect(const QVariantList &ids, QVector<Part> &parts, qint64 &length, qint64 &first, int &track, int &channels) const;
    // Renders on a worker, then `done(path)` on this thread (not if it failed).
    bool renderLater(const QVariantList &ids, const QString &folder, const QString &name,
                     std::function<void(const QString &path, qint64 first, int track)> done);
    void save();

    QPointer<Timeline> m_voice;
    QPointer<Timeline> m_sequence;
    MediaPool *m_pool = nullptr;
    QString m_file;
    QTimer m_saveSoon;
    bool m_busy = false;
    bool m_loading = false;
};

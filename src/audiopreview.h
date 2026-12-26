#pragma once

#include "timelinestate.h"

#include <QByteArray>
#include <QMutex>
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>

class QFile;

// Preferences > Audio > Render audio when rendering video: Render In to
// Out also mixes the sequence's sound over each rendered stretch, once, to
// a raw 48 kHz float file, with the track meters' peaks beside it. The
// program monitor then plays those files instead of mixing live, while the
// stretch's sound is unchanged. A stretch is keyed by everything audible in
// it, so any audio edit there (and only there) puts it out of date.
class AudioPreviews {
public:
    static AudioPreviews *instance();

    void setEnabled(bool on) { m_enabled = on; }
    // Where the index and rendered mixes live (Scratch Disks > Audio Previews).
    void setFolder(const QString &folder);
    bool enabled() const { return m_enabled; }
    // The current scene, from the main thread on every edit.
    void setScene(const SequenceSet &scene);
    // Re-signs `scene` only if no newer invalidate() or setScene() has
    // advanced the scene token since `expectedToken` (used by PreviewCache's
    // background revalidation worker).
    void setSceneForToken(const SequenceSet &scene, quint64 expectedToken);
    // An edit is in but setScene (re-signing) waits for the edits to pause:
    // until then no stretch plays, so a stale mix is never heard. Bumps the
    // generation so an in-flight revalidate() cannot commit stale stretches,
    // and returns the scene token for a matching setSceneForToken() call.
    quint64 invalidate();
    quint64 generation() const;
    // Renders frames [from, to) of the root into `folder`; false when it
    // stopped (`progress` returned false) or couldn't write.
    bool render(const SequenceSet &scene, qint64 from, qint64 to, const QString &folder,
                const std::function<bool(double)> &progress);
    // Any thread: fills `frames` stereo frames from `sample` of sequence
    // `root` when one rendered stretch covers them all; `trackPeaks` gets
    // the meters' values as the live mix would have.
    bool read(int root, qint64 sample, int frames, float *out, QVector<float> *trackPeaks) const;
    // Rendered stretches overlapping frames [from, to) of the root, or all.
    void remove(qint64 from, qint64 to);
    void removeAll();
    int validCount() const;

    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to);
    static constexpr int kPeakBlock = 1024; // samples per stored meter reading

    // What every stretch's signature shares (the root's serialized tracks,
    // submixes and master automation, nested sequences, media dates),
    // worked out once per scene instead of once per stretch.
    struct SignatureBase;

private:
    // A rendered file mapped into memory, so the audio thread reads it
    // without an open, seek and read per 1024-sample chunk.
    struct Mapped {
        ~Mapped();
        QFile *file = nullptr;
        const uchar *data = nullptr;
        qint64 size = 0;
    };
    struct Segment {
        qint64 from = 0, to = 0;  // sequence frames
        qint64 first = 0, count = 0; // samples
        int tracks = 0;           // meter readings per block
        QByteArray signature;
        QString path;
        std::shared_ptr<Mapped> mapped; // valid segments only, made on first read
    };
    static QByteArray signature(SignatureBase &base, const SequenceSet &scene, qint64 from, qint64 to);
    void loadIndex(const QString &folder);
    void saveIndex() const;
    // Re-signs the stretches against the current scene: the work runs
    // outside the lock (the audio thread reads under it), then swaps in.
    void revalidate();

    std::atomic<bool> m_enabled{false};
    QString m_folder;
    QString m_base;
    QVector<Segment> m_all;   // under m_mutex
    SequenceSet m_scene;      // under m_mutex
    quint64 m_generation = 0; // bumps whenever m_all, m_scene, or invalidate() change
    quint64 m_sceneToken = 0; // bumps on setScene() and invalidate() to reject stale async calls
    mutable QMutex m_mutex;
    mutable QVector<Segment> m_valid; // for the current scene, any thread
    int m_validRoot = -1;
};

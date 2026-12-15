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
class AudioPreviews {
public:
    static AudioPreviews *instance();
    void setEnabled(bool on) { m_enabled = on; }
    void setFolder(const QString &folder);
    bool enabled() const { return m_enabled; }
    void setScene(const SequenceSet &scene); void invalidate();
    bool render(const SequenceSet &scene, qint64 from, qint64 to, const QString &folder, const std::function<bool(double)> &progress);
    bool read(int root, qint64 sample, int frames, float *out, QVector<float> *trackPeaks) const;
    void remove(qint64 from, qint64 to); void removeAll();
    int validCount() const;
    static QByteArray signature(const SequenceSet &scene, qint64 from, qint64 to);
    static constexpr int kPeakBlock = 1024;
    struct SignatureBase;
private:
    struct Mapped {
        ~Mapped();
        QFile *file = nullptr;
        const uchar *data = nullptr;
        qint64 size = 0;
    };
    struct Segment {
        qint64 from = 0, to = 0;
        qint64 first = 0, count = 0;
        int tracks = 0;
        QByteArray signature;
        QString path;
        std::shared_ptr<Mapped> mapped;
    };
    static QByteArray signature(SignatureBase &base, const SequenceSet &scene, qint64 from, qint64 to);
    void loadIndex(const QString &folder); void saveIndex() const; void revalidate();
    std::atomic<bool> m_enabled{false};
    QString m_folder;
    QString m_base;
    QVector<Segment> m_all;
    SequenceSet m_scene; quint64 m_generation = 0; mutable QMutex m_mutex; mutable QVector<Segment> m_valid;
    int m_validRoot = -1;
};

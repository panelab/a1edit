#pragma once
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVector>
class Timeline;
class AudioAutoTagger : public QObject {
    Q_OBJECT
public:
    explicit AudioAutoTagger(Timeline *timeline, QObject *parent = nullptr);
    void setEnabled(bool on) { m_enabled = on; }
    void setOverride(bool on) { m_override = on; }
    void reset();
    Q_INVOKABLE void tag(const QVariantList &ids);
    static QString classify(const float *mono, int count, int rate);
    static QString classifyFile(const QString &path, double fromSeconds, double seconds);
private:
    struct Job { int id; QString path; double from; double seconds; };
    void scan(); void run(const QVector<Job> &jobs, int sequence, bool replace); Timeline *m_timeline;
    bool m_enabled = false;
    bool m_override = false;
    QHash<int, QSet<int>> m_seen;
    int m_lastIndex = 0;
};

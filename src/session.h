#pragma once
#include <QHash>
#include <QObject>
#include <QVariantList>
class MediaPool;
class Player;
class Timeline;
class Session : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString sourcePath READ sourcePath NOTIFY sourceChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceChanged)
    Q_PROPERTY(qint64 sourceIn READ sourceIn NOTIFY sourceMarksChanged)
    Q_PROPERTY(qint64 sourceOut READ sourceOut NOTIFY sourceMarksChanged)
    Q_PROPERTY(QVariantList sourceMarkers READ sourceMarkers NOTIFY sourceMarkersChanged)
public:
    Session(MediaPool *pool, Timeline *timeline, Player *program, Player *source, QObject *parent = nullptr);
    QString sourcePath() const { return m_sourcePath; }
    QString sourceName() const;
    qint64 sourceIn() const;
    qint64 sourceOut() const;
    Q_INVOKABLE void loadSource(const QString &path);
    Q_INVOKABLE void loadSourceSection(const QString &path, qint64 inUs, qint64 outUs);
    void setUseMediaTimecode(bool on) { m_useMediaTimecode = on; }
    void sourceGrew(const QString &path, bool resume);
    Q_INVOKABLE bool previewFile(const QString &path);
    Q_INVOKABLE void markSourceIn();
    Q_INVOKABLE void markSourceOut();
    Q_INVOKABLE void clearSourceMarks();
    Q_INVOKABLE bool addSourceMarker();
    Q_INVOKABLE bool removeSourceMarker(qint64 frame);
    QVariantList sourceMarkers() const;
    Q_INVOKABLE void setSourceRangeFrames(qint64 in, qint64 out);
    Q_INVOKABLE bool editSource(bool overwrite, int streams = 0);
    Q_INVOKABLE bool editSourceFit(bool overwrite, const QString &fit, int streams = 0);
signals:
    void sourceChanged(); void sourceMarksChanged(); void sourceMarkersChanged(); void sourceEdited();
    void fitClipNeeded(bool overwrite, qint64 sourceFrames, qint64 sequenceFrames); void message(const QString &text);
private:
    MediaPool *m_pool; Timeline *m_timeline; Player *m_program; Player *m_source;
    QVariantMap sourceItem() const;
    void setSourceMarks(qint64 inUs, qint64 outUs);
    QString m_sourcePath;
    QHash<QString, QPair<qint64, qint64>> m_sequenceMarks;
    bool m_useMediaTimecode = true;
};

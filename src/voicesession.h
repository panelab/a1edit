#pragma once
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <functional>
class MediaPool;
class Timeline;
class VoiceSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
public:
    static constexpr int Rate = 48000;
    VoiceSession(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);
    bool busy() const { return m_busy; }
    Q_INVOKABLE bool mergeClips(const QVariantList &ids, const QString &folder);
    struct Part {
        QString path;
        qint64 start = 0;
        qint64 length = 0;
        qint64 in = 0;
        double gain = 1;
        int sourceChannels = 1;
    };
    static bool render(const QVector<Part> &parts, qint64 length, int channels, const QString &path, QString *error = nullptr);
signals:
    void busyChanged(); void message(const QString &text);
private:
    int bin();
    bool collect(const QVariantList &ids, QVector<Part> &parts, qint64 &length, qint64 &first, int &track, int &channels) const;
    bool renderLater(const QVariantList &ids, const QString &folder, const QString &name, std::function<void(const QString &path, qint64 first, int track)> done);
    QPointer<Timeline> m_timeline;
    MediaPool *m_pool = nullptr;
    bool m_busy = false;
};

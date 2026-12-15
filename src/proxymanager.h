#pragma once
#include <QHash>
#include <QObject>
#include <QImage>
#include <QProcess>
#include <QStringList>
class ProxyManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
public:
    explicit ProxyManager(QObject *parent = nullptr); ~ProxyManager() override;
    int revision() const { return m_revision; }
    bool busy() const { return m_process.state() != QProcess::NotRunning; }
    QString current() const { return m_current; }
    double progress() const { return m_progress; }
    int queued() const { return m_queue.size(); }
    void setHeight(int height) { m_height = qBound(180, height, 1080); }
    void setCodec(const QString &codec) { m_codec = codec == "prores" ? codec : QStringLiteral("h264"); }
    void setWatermark(bool on) { m_watermark = on; }
    bool watermark() const { return m_watermark; }
    static QImage watermarkImage(int height);
    Q_INVOKABLE bool attach(const QString &path, const QString &proxyFile);
    Q_INVOKABLE void create(const QStringList &paths);
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE QString status(const QString &path) const;
    Q_INVOKABLE QString proxyFile(const QString &path) const;
    Q_INVOKABLE bool remove(const QString &path);
signals:
    void progressChanged(); void changed(); void message(const QString &text);
private:
    void next(); void finished(int code, QProcess::ExitStatus status);
    QProcess m_process;
    QStringList m_queue;
    QString m_current;
    QString m_partial;
    double m_progress = 0;
    qint64 m_durationUs = 0;
    bool m_usedHardware = false;
    bool m_softwareNext = false;
    bool m_cancelling = false;
    int m_height = 540;
    QString m_codec = "h264";
    bool m_watermark = false;
    int m_revision = 0;
    mutable QHash<QString, QString> m_proxyFiles; mutable int m_proxyFilesRevision = -1;
    QString cachedProxyFile(const QString &path) const;
};

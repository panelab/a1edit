#pragma once
#include <memory>
#include <atomic>
#include <QObject>
#include <QProcess>
#include <QStringList>
class Ingest : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
public:
    explicit Ingest(QObject *parent = nullptr); ~Ingest() override;
    bool busy() const { return !m_current.isEmpty(); }
    QString current() const { return m_current; }
    double progress() const { return m_progress; }
    int queued() const { return int(m_queue.size()); }
    Q_INVOKABLE void add(const QStringList &paths, const QString &mode, const QString &folder, const QString &preset);
    Q_INVOKABLE void cancelAll();
    static QString targetFor(const QString &path, const QString &folder, const QString &mode, const QString &preset);
    static QStringList ffmpegArguments(const QString &input, const QString &output, const QString &preset, bool hardware = false);
signals:
    void changed(); void message(const QString &text); void ingested(const QString &from, const QString &to);
private:
    struct Job {
        QString path, mode, folder, preset;
    };
    void next(); void finish(bool ok, const QString &error = {});
    QList<Job> m_queue;
    Job m_job;
    bool m_hardware = false;
    QString m_current;
    QString m_partial;
    double m_progress = 0;
    qint64 m_durationUs = 0;
    QProcess m_process;
    std::shared_ptr<std::atomic<bool>> m_copyCancel;
    static bool sameEnds(const QString &a, const QString &b);
};

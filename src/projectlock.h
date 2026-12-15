#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>
class Project;
class Settings;
class ProjectLock : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    Q_PROPERTY(QString lockedBy READ lockedBy NOTIFY changed)
    Q_PROPERTY(QString userName READ userName NOTIFY changed)
    Q_PROPERTY(bool savedElsewhere READ savedElsewhere NOTIFY changed)
public:
    ProjectLock(Project *project, Settings *prefs, QObject *parent = nullptr); ~ProjectLock() override;
    bool enabled() const;
    QString state() const;
    bool readOnly() const { return m_readOnly; }
    QString lockedBy() const { return m_lockedBy; }
    QString userName() const;
    bool savedElsewhere() const { return m_savedElsewhere; }
    Q_INVOKABLE bool setWritable(bool writable);
    Q_INVOKABLE bool openReadOnly(const QString &path);
    Q_INVOKABLE void recheck();
    static QString lockFileFor(const QString &projectPath);
    static QVariantMap holder(const QString &projectPath);
signals:
    void changed(); void message(const QString &text);
private:
    void opened(const QString &path); void evaluate(const QString &path, bool wantReadOnly);
    bool take();
    void release();
    bool mine(const QVariantMap &note) const;
    void watch(); void diskChanged(); Project *m_project; Settings *m_prefs;
    QString m_path;
    bool m_held = false;
    bool m_readOnly = false;
    bool m_nextReadOnly = false;
    bool m_savedElsewhere = false;
    QString m_lockedBy;
    qint64 m_openedModified = 0;
    QFileSystemWatcher m_watcher;
    QString m_lockStamp;
    QTimer m_settle;
};

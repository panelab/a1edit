#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>

class Project;
class Settings;

// Premiere's project locking, for projects on shared storage: with
// Preferences > Collaboration > Enable project locking on, opening a project
// leaves a lock file beside it (<project>.lock: who, which machine, since
// when). Whoever opens it next gets it read-only, with the holder's name on
// the Project panel's red lock, until the holder closes it or makes their
// copy read-only. Without locking, a project can still be opened read-only
// (File > Open Project Read-Only); neither state is saved into the project
// (the Project panel's own Project Read-Only lock is, and stays as it was).
class ProjectLock : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    // "readWrite" (green pen), "readOnly", "closed" (no project file).
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    // The editor holding the lock when it isn't me, else empty.
    Q_PROPERTY(QString lockedBy READ lockedBy NOTIFY changed)
    // My name as others see it (Preferences, else the system user).
    Q_PROPERTY(QString userName READ userName NOTIFY changed)
    // Read-only and the project file changed on disk since it opened:
    // someone saved it, so reopening shows their changes.
    Q_PROPERTY(bool savedElsewhere READ savedElsewhere NOTIFY changed)

public:
    ProjectLock(Project *project, Settings *prefs, QObject *parent = nullptr);
    ~ProjectLock() override;

    bool enabled() const;
    QString state() const;
    bool readOnly() const { return m_readOnly; }
    QString lockedBy() const { return m_lockedBy; }
    QString userName() const;
    bool savedElsewhere() const { return m_savedElsewhere; }

    // The Project panel's lock icon: writable takes the lock (refused, with
    // a message, while someone else holds it); read-only lets it go.
    Q_INVOKABLE bool setWritable(bool writable);
    // File > Open Project Read-Only.
    Q_INVOKABLE bool openReadOnly(const QString &path);
    // Reads the lock again (another editor may have let it go).
    Q_INVOKABLE void recheck();

    static QString lockFileFor(const QString &projectPath);
    // The lock's note ({user, host, pid, time}) if someone live holds it.
    static QVariantMap holder(const QString &projectPath);

signals:
    void changed();
    void message(const QString &text);

private:
    void opened(const QString &path);
    void evaluate(const QString &path, bool wantReadOnly);
    bool take();
    void release();
    bool mine(const QVariantMap &note) const;
    void watch();
    void diskChanged();

    Project *m_project;
    Settings *m_prefs;
    QString m_path;
    bool m_held = false;      // the lock file is mine
    bool m_readOnly = false;
    bool m_nextReadOnly = false;
    bool m_savedElsewhere = false;
    QString m_lockedBy;
    qint64 m_openedModified = 0; // the project file's mtime (ms) when opened
    QFileSystemWatcher m_watcher;
    QString m_lockStamp; // the lock file's time and size when last read
    QTimer m_settle;
};

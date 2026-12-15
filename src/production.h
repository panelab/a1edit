#pragma once
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QVariantList>
class MediaPool;
class Project;
class Settings;
class Timeline;
class Production : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString folder READ folder NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString cacheFolder READ cacheFolder NOTIFY changed)
    Q_PROPERTY(QVariantList projects READ projects NOTIFY changed)
    Q_PROPERTY(QVariantMap references READ references NOTIFY changed)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY changed)
public:
    Production(Project *project, Timeline *timeline, MediaPool *pool, Settings *prefs = nullptr, QObject *parent = nullptr); ~Production() override;
    bool active() const { return !m_folder.isEmpty(); }
    QString folder() const { return m_folder; }
    QString name() const;
    QString cacheFolder() const;
    QVariantList projects() const { return m_projects; }
    QVariantMap references() const;
    QString author() const;
    void setAuthor(const QString &author);
    Q_INVOKABLE QString create(const QString &parentFolder, const QString &name);
    Q_INVOKABLE bool openProduction(const QString &path);
    Q_INVOKABLE void close();
    Q_INVOKABLE QString newProject(const QString &name);
    Q_INVOKABLE QString addProject(const QString &path);
    Q_INVOKABLE bool removeProject(const QString &path);
    Q_INVOKABLE bool renameProject(const QString &path, const QString &name);
    Q_INVOKABLE bool openProject(const QString &path);
    Q_INVOKABLE bool moveBin(int binId, const QString &targetProject);
    Q_INVOKABLE int referenceSequence(const QString &projectPath, int sequenceId);
    Q_INVOKABLE bool breakReference(int localId);
    Q_INVOKABLE bool importMedia(const QString &projectPath, const QString &mediaPath);
    Q_INVOKABLE QVariantList mediaOf(const QString &projectPath) const;
    Q_INVOKABLE QVariant mediaListed(const QString &projectPath);
    Q_PROPERTY(int mediaRevision READ mediaRevision NOTIFY mediaRead)
    int mediaRevision() const { return m_mediaRevision; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QVariantList search(const QString &needle, int limit) const;
    Q_INVOKABLE QString convertProject(const QString &parentFolder, const QString &name);
    static bool isProduction(const QString &folder);
signals:
    void changed(); void message(const QString &text); void mediaRead(); void referencesUpdated();
private:
    void activate(const QString &folder); void projectOpened(const QString &path); void updateReferences(); void markInUse(const QString &path);
    void clearInUse();
    QJsonObject manifest() const;
    Project *m_project; Timeline *m_timeline; MediaPool *m_pool; Settings *m_prefs;
    QString m_folder;
    QString m_author;
    QVariantList m_projects;
    QJsonObject m_references;
    QString m_inUseFile;
    QFileSystemWatcher m_watcher;
    QTimer m_poll;
    QHash<QString, QDateTime> m_seen;
    bool m_referencesBusy = false;
    struct MediaList {
        QDateTime modified;
        QStringList paths;
    };
    mutable QHash<QString, MediaList> m_mediaLists;
    QHash<QString, QVariantList> m_mediaListed;
    QSet<QString> m_mediaReading;
    int m_mediaRevision = 0;
    struct Summary {
        qint64 size = -1;
        qint64 modified = 0;
        QVariantList sequences, bins;
        int media = 0;
    };
    QHash<QString, Summary> m_summaries;
    mutable QJsonObject m_manifest; mutable QString m_manifestPath; mutable qint64 m_manifestModified = -2;
};

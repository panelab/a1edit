#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>

class MediaPool;
class Project;
class Settings;
class Timeline;

// Productions: a folder of projects for long or serial work (episodes,
// reels) that share one media cache and see each other's sequences and
// media. The folder holds production.json and the projects; every .a1edit
// directly in it belongs to the production, so projects added on another
// machine of a shared folder show up here too. One project is open at a
// time; a sequence from another project can be referenced (it plays here
// and follows its project as that changes, using the same media files, so
// nothing is copied).
class Production : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString folder READ folder NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString cacheFolder READ cacheFolder NOTIFY changed)
    // [{name, path, current, inUseBy, modified, sequences: [{id, name, referenced}], media, bins: [{id, name}]}]
    Q_PROPERTY(QVariantList projects READ projects NOTIFY changed)
    // The production's folders on disk, relative to it ("Season 1",
    // "Season 1/Reels"): each project row says which one it's in.
    Q_PROPERTY(QStringList folders READ folders NOTIFY changed)
    // Sequences of the open project that reference another project's:
    // {"<local id>": {project, id, name}}.
    Q_PROPERTY(QVariantMap references READ references NOTIFY changed)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY changed)

public:
    Production(Project *project, Timeline *timeline, MediaPool *pool, Settings *prefs = nullptr, QObject *parent = nullptr);
    ~Production() override;

    bool active() const { return !m_folder.isEmpty(); }
    QString folder() const { return m_folder; }
    QString name() const;
    QString cacheFolder() const;
    QVariantList projects() const { return m_projects; }
    QVariantMap references() const;
    QString author() const;
    void setAuthor(const QString &author);

    // File > New > Production: `parentFolder`/`name` with production.json
    // and a first project, which opens. Returns the production folder.
    Q_INVOKABLE QString create(const QString &parentFolder, const QString &name);
    // File > Open Production: a production folder (or its production.json);
    // opens its most recently changed project.
    Q_INVOKABLE bool openProduction(const QString &path);
    Q_INVOKABLE void close();
    // A new empty project in the production; returns its path.
    Q_INVOKABLE QString newProject(const QString &name, const QString &folder = QString());
    // Production folders are real folders inside the production folder, so
    // the production reads the same in a file browser and on every machine.
    // `parent` and `folder` are relative to the production.
    Q_INVOKABLE QString newFolder(const QString &name, const QString &parent = QString());
    // Not while the open project is inside it (its path would change).
    Q_INVOKABLE bool renameFolder(const QString &folder, const QString &name);
    // Only an empty folder (no projects, no other files) goes.
    Q_INVOKABLE bool removeFolder(const QString &folder);
    // A closed project into `folder` ("" is the production's top). Written
    // again, so its media paths relative to the project stay right.
    Q_INVOKABLE QString moveProject(const QString &path, const QString &folder);
    QStringList folders() const { return m_folders; }
    // Add a project from elsewhere: a copy of it comes into the production
    // folder (media stays where it is). Returns the new path.
    Q_INVOKABLE QString addProject(const QString &path);
    // Remove from the production: the file moves to "Removed Projects" in
    // the production folder. The open project can't be removed.
    Q_INVOKABLE bool removeProject(const QString &path);
    Q_INVOKABLE bool renameProject(const QString &path, const QString &name);
    Q_INVOKABLE bool openProject(const QString &path);
    // Moves a bin of the open project, with what's in it (media, subclips,
    // sequences, nested bins), into another project of the production.
    // Media the open project's other sequences still use stays here too.
    Q_INVOKABLE bool moveBin(int binId, const QString &targetProject);
    // Adds a sequence of another project here as a reference: it plays and
    // nests like any sequence, its media is the same files, and it follows
    // its project when that changes. Returns the local sequence id.
    Q_INVOKABLE int referenceSequence(const QString &projectPath, int sequenceId);
    // Turns a reference into an ordinary sequence of this project.
    Q_INVOKABLE bool breakReference(int localId);
    // Imports another project's media file into this one (same file, same
    // cache entries).
    Q_INVOKABLE bool importMedia(const QString &projectPath, const QString &mediaPath);
    Q_INVOKABLE QVariantList mediaOf(const QString &projectPath) const;
    // The same read and statted on a worker: the list once it's in, null
    // until then (the read starts on the first ask); mediaRead says so.
    Q_INVOKABLE QVariant mediaListed(const QString &projectPath);
    Q_PROPERTY(int mediaRevision READ mediaRevision NOTIFY mediaRead)
    int mediaRevision() const { return m_mediaRevision; }
    Q_INVOKABLE void refresh();
    // Production-wide search (the Search panel): sequences and media of the
    // production's other projects whose names hold `needle`, at most
    // `limit`: [{kind ("sequence" or "media"), name, project, projectPath,
    // id (a sequence's), path (a media file's)}]. A project's media list is
    // read from its file once per change of the file.
    Q_INVOKABLE QVariantList search(const QString &needle, int limit) const;
    // Reveal in Project across projects: the production project (not the
    // open one) whose media holds `mediaPath`, "" when none does. Each
    // project's media list is read once per change of its file, as search's.
    Q_INVOKABLE QString projectHoldingMedia(const QString &mediaPath) const;
    // File > Convert Project to Production: a production folder in
    // `parentFolder` named `name` holding a copy of the open (saved)
    // project, which then opens from there. Returns the folder.
    Q_INVOKABLE QString convertProject(const QString &parentFolder, const QString &name);

    static bool isProduction(const QString &folder);
    // The production `folder` belongs to: itself, or the nearest of its
    // parents (a few levels up) holding production.json. Empty when none.
    static QString rootOf(const QString &folder);
    // Production Settings: the Color and Scratch Disks settings every
    // project of the Production shares (kept in production.json). A project
    // opening here takes them on; changing them in Project Settings changes
    // them for all. The renderer is an app preference, shared already.
    static const QStringList &sharedSettingKeys();
    Q_INVOKABLE QVariantMap sharedSettings() const;
    Q_INVOKABLE bool isSharedSetting(const QString &key) const { return active() && sharedSettingKeys().contains(key); }

signals:
    void changed();
    void message(const QString &text);
    void mediaRead();
    void referencesUpdated();

private:
    void activate(const QString &folder);
    void projectOpened(const QString &path);
    void updateReferences();
    void markInUse(const QString &path);
    // The open project's shared settings into production.json, when they
    // differ (Project Settings changed them).
    void storeSharedSettings();
    void clearInUse();
    QJsonObject manifest() const;
    // The production's folders (relative, sorted), three levels deep;
    // hidden ones, the media cache and Removed Projects aren't listed.
    QStringList scanFolders();
    void unwatchTree(const QString &folder);
    // Avoid walking thousands of media files on every refresh. Only directory
    // entries are cached. Project contents and lock notes are checked each time.
    struct DirectoryEntries {
        QDateTime modified;
        QStringList folders, projects;
    };
    QHash<QString, DirectoryEntries> m_entries;
    const DirectoryEntries &entries(const QString &path);
    QString inUsePath(const QString &projectPath) const;
    QString relativeProject(const QString &projectPath) const;
    // A reference's project: its relative path, or a project of that file
    // name elsewhere in the production when it was moved between folders.
    QString resolveProject(const QString &relative) const;
    bool folderHoldsOpenProject(const QString &folder) const;

    Project *m_project;
    Timeline *m_timeline;
    MediaPool *m_pool;
    Settings *m_prefs;
    QString m_folder;
    QString m_author;
    QVariantList m_projects;
    QStringList m_folders;
    QJsonObject m_references; // local id -> {project (path relative to the production), id, name}
    QString m_inUseFile;
    QFileSystemWatcher m_watcher;
    // Watched folders deleted from disk that the watcher won't drop: on macOS
    // FSEvents resolves the path first, so removing a gone folder fails and
    // every attempt restarts its stream (~100 ms). Not retried each refresh.
    QSet<QString> m_lostWatches;
    QTimer m_poll;
    QHash<QString, QDateTime> m_seen; // referenced project files by modification time
    bool m_referencesBusy = false;    // updateReferences' worker is out
    struct MediaList {
        QDateTime modified;
        QStringList paths;
    };
    mutable QHash<QString, MediaList> m_mediaLists; // search(): project file -> its media
    const QStringList &mediaPathsOf(const QString &projectPath) const;
    QHash<QString, QVariantList> m_mediaListed; // mediaListed(): project file -> rows
    QSet<QString> m_mediaReading;
    int m_mediaRevision = 0;
    // What refresh() lists of each project file, kept while its size and
    // modification time hold.
    struct Summary {
        qint64 size = -1;
        qint64 modified = 0;
        QVariantList sequences, bins;
        int media = 0;
    };
    QHash<QString, Summary> m_summaries;
    mutable QJsonObject m_manifest; // manifest(), while the file holds
    mutable QString m_manifestPath;
    mutable qint64 m_manifestModified = -2;
};

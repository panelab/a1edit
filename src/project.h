#pragma once
#include "timeline.h"
#include <QElapsedTimer>
#include <QDateTime>
#include <QLockFile>
#include <QObject>
#include <QElapsedTimer>
#include <QFuture>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>
struct MediaInfo;
class MediaPool;
class Timeline;
class Project : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(QString title READ title NOTIFY pathChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(bool recoveryAvailable READ recoveryAvailable NOTIFY recoveryChanged)
    Q_PROPERTY(QString recoveryTime READ recoveryTime NOTIFY recoveryChanged)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList ambiguousRelinks READ ambiguousRelinks NOTIFY ambiguousRelinksChanged)
    Q_PROPERTY(QVariantList openProjects READ openProjects NOTIFY tabsChanged)
    Q_PROPERTY(int activeProjectTab READ activeProjectTab NOTIFY tabsChanged)
public:
    Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory = {}, QObject *parent = nullptr); ~Project() override;
    QString path() const { return m_path; }
    QString title() const;
    bool dirty() const;
    bool recoveryAvailable() const { return !m_recoveryFile.isEmpty(); }
    QString recoveryTime() const;
    Q_INVOKABLE bool save(const QString &path = {});
    Q_INVOKABLE void saveInBackground(const QString &path = {});
    Q_INVOKABLE bool saveCopy(const QString &path);
    Q_INVOKABLE bool open(const QString &path);
    QVariantList openProjects() const;
    int activeProjectTab() const { return m_activeTab; }
    Q_INVOKABLE bool openInNewTab(const QString &path, qint64 currentPlayhead = 0);
    Q_INVOKABLE bool newProjectTab(qint64 currentPlayhead = 0);
    Q_INVOKABLE qint64 switchProjectTab(int index, qint64 currentPlayhead = 0);
    Q_INVOKABLE bool closeProjectTab(int index, bool force = false);
    Q_INVOKABLE bool openLater(const QString &path);
    Q_PROPERTY(bool opening READ opening NOTIFY openingChanged)
    bool opening() const { return m_opening; }
    Q_PROPERTY(int openDone READ openDone NOTIFY openProgressChanged)
    Q_PROPERTY(int openTotal READ openTotal NOTIFY openProgressChanged)
    int openDone() const { return m_openDone; }
    int openTotal() const { return m_openTotal; }
    void setOpenProgress(int done, int total);
    Q_INVOKABLE void newProject();
    Q_INVOKABLE bool restoreRecovery();
    Q_INVOKABLE bool restoreRecoveryLater();
    Q_INVOKABLE void discardRecovery();
    Q_INVOKABLE void openOrImport(const QVariantList &pathsOrUrls);
    Q_INVOKABLE int importProject(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent);
    Q_INVOKABLE bool importProjectLater(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent);
    Q_INVOKABLE static bool isProjectFile(const QString &path);
    struct FolderMatch {
        QHash<QString, MediaInfo> unique;
        QVariantList ambiguous;
    };
    Q_INVOKABLE int relinkFromFolder(const QString &folder);
    Q_INVOKABLE bool relinkFromFolderLater(const QString &folder);
    QVariantList ambiguousRelinks() const { return m_ambiguousRelinks; }
    Q_INVOKABLE void skipAmbiguousRelink(const QString &offlinePath);
    Q_INVOKABLE void clearAmbiguousRelinks();
    Q_INVOKABLE bool relinkFile(const QString &from, const QString &to, const QString &orphans = {});
    Q_INVOKABLE bool relinkFileLater(const QString &from, const QString &to, const QString &orphans = {});
    Q_INVOKABLE QStringList pathHistory(const QString &path) const { return m_history.value(path); }
    Q_INVOKABLE void resetOffline(const QString &path);
    void setAutoRelink(bool on) { m_autoRelink = on; }
    Q_INVOKABLE void searchOffline();
    static QStringList crossPlatformCandidates(const QString &path, const QString &projectFolder,
                                               const QStringList &mountRoots = {}, const QStringList &volumes = {});
    static QHash<QString, QString> searchFolders(const QStringList &offline, const QStringList &folders, int budget, const std::atomic<bool> *cancel = nullptr);
    Q_INVOKABLE int consolidateDuplicates();
    Q_INVOKABLE bool consolidateDuplicatesLater();
    Q_INVOKABLE QString collectFiles(const QString &folder);
    Q_INVOKABLE bool collectFilesLater(const QString &folder);
    Q_INVOKABLE QString recordingsFolder() const;
    QVariantMap settings() const { return m_settings; }
    Q_INVOKABLE static QVariantMap defaultSettings();
    Q_INVOKABLE void setSettings(const QVariantMap &values);
    Q_INVOKABLE QString scratchFolder(const QString &kind) const;
    Q_INVOKABLE QVariantMap pasteClipboard(int binId = 0);
    Q_INVOKABLE static double freeSpace(const QString &folder);
    Q_INVOKABLE QString versionsFolder() const;
    struct Document {
        QStringList media;
        QHash<QString, QPair<qint64, qint64>> marks;
        QVector<SequenceEntry> sequences;
        int active = 1;
        QList<int> open;
        QHash<QString, QString> relocated;
        QHash<QString, QStringList> history;
        QJsonObject organization;
        QJsonObject settings;
        QJsonObject extra;
        TimelineState state() const;
    };
    static bool writeFile(const QString &path, const Document &document, QString *error, bool compact = false);
    static QJsonObject toJson(const QString &path, const Document &document);
    void addSection(const QString &key, std::function<QJsonValue()> save, std::function<void(const QJsonValue &)> load);
    Q_INVOKABLE void markChanged();
    static bool readFile(const QString &path, Document *document, QString *error);
    Document document() const;
    bool openDocument(const QString &path, const Document &doc, const QList<MediaInfo> *probed) { return applyOpened(path, doc, probed); }
    void setBusyCheck(std::function<bool()> busy) { m_busy = std::move(busy); }
    Q_INVOKABLE bool versionPending() const { return m_pendingSince.isValid(); }
    Q_INVOKABLE void requestVersion() { saveVersion(); }
    void setAutosaveInterval(int seconds); void setVersions(bool enabled, int minutes, int keep);
    void setAutosaveProject(bool on) { m_autosaveProject = on; }
    void setBackupFolder(const QString &folder) { m_backupFolder = folder; }
    QStringList recentProjects() const;
    static bool writeFile(const QString &path, const QStringList &media, const QHash<QString, QPair<qint64, qint64>> &marks, const TimelineState &state,
                          QString *error);
signals:
    void relinkedFromFolder(int linked); void ambiguousRelinksChanged();
    void duplicatesConsolidated(int removed); void filesCollected(const QString &report); void pathChanged(); void dirtyChanged();
    void recoveryChanged(); void message(const QString &text); void opened(const QString &path); void saveFinished(bool ok, const QString &path);
    void loadProblems(const QString &heading, const QStringList &details, bool offline); void settingsChanged();
    void autoRelinked(int linked, int offline); void fewerAudioChannels(const QString &from, const QString &to, int had, int has, int orphaned);
    void openingChanged(); void openProgressChanged();
    void projectImported(int count, const QString &path); void openFinished(bool ok, const QString &path);
    void fileRelinked(const QString &from, const QString &to, bool ok); void tabsChanged();
private:
    bool applyOpened(const QString &path, const Document &doc, const QList<MediaInfo> *probed);
    bool applyRecovered(const QString &file, bool ok, const Document &doc, const QString &error, const QList<MediaInfo> *probed);
    int importDocument(const QString &path, const Document &doc, int bin, bool folder, bool duplicates, bool hideDependent,
                       const QHash<QString, MediaInfo> *alreadyProbed);
    int m_openDone = 0, m_openTotal = 0;
    bool relinkFileWith(const QString &from, const QString &to, const QString &orphans, const MediaInfo &probed);
    bool m_opening = false;
    mutable QString m_title, m_titleFor;
    QDateTime m_recoveryModified;
    int applyRelinks(const FolderMatch &match, int total);
    QVariantList m_ambiguousRelinks;
    int consolidateWith(const QHash<QString, QString> &canonical);
    static QString collectInto(const QString &folder, Document doc, const QString &name);
    void autosave(); void markClean(); MediaPool *m_pool; Timeline *m_timeline;
    QString m_path;
    QString m_stateDirectory;
    QString m_autosaveFile;
    QString m_recoveryFile;
    bool m_mediaDirty = false;
    QTimer m_autosaveTimer;
    std::unique_ptr<QLockFile> m_lock;
    QTimer m_versionTimer;
    quint64 m_mediaEdits = 0;
    bool m_autosavePending = false;
    QJsonObject m_unknownExtra;
    QTimer m_retryTimer;
    QElapsedTimer m_lastInput;
    QElapsedTimer m_pendingSince;
    std::function<bool()> m_busy;
    int m_keepVersions = 20;
    bool m_autosaveProject = false;
    QString m_backupFolder;
    QFuture<void> m_background;
    QHash<QString, QStringList> m_history;
    void rememberMove(const QString &from, const QString &to);
    bool m_autoRelink = true;
    std::shared_ptr<std::atomic<bool>> m_searchCancel;
    int m_cleanGeneration = 0;
    void runInBackground(std::function<void()> work); void saveVersion();
    bool eventFilter(QObject *watched, QEvent *event) override;
    void applySettings(const QJsonObject &saved); void loadSections(const QJsonObject &extra);
    struct Section {
        QString key;
        std::function<QJsonValue()> save;
        std::function<void(const QJsonValue &)> load;
    };
    QVector<Section> m_sections;
    struct ProjectTab {
        QString path;
        bool dirty = false;
        Document doc;
        qint64 playhead = 0;
        QVariantList selection;
    };
    void ensureTabSlot(); void snapshotActiveTab(qint64 currentPlayhead);
    QVector<ProjectTab> m_tabs;
    int m_activeTab = 0;
    QVariantMap m_settings = defaultSettings();
};

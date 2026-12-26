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

// The document: the bin plus the sequence, saved as JSON (.a1edit). Saves are
// atomic, and an autosave every 30 seconds lets the next launch offer the
// work back if this process dies before the user saves.
class Project : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(QString title READ title NOTIFY pathChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(bool recoveryAvailable READ recoveryAvailable NOTIFY recoveryChanged)
    Q_PROPERTY(QString recoveryTime READ recoveryTime NOTIFY recoveryChanged)
    // Project Settings (General, Color, Scratch Disks, Ingest Settings),
    // saved in the project file; defaultSettings() fills what a file lacks.
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    // Ambiguous matches from Search Folder (#98): offline items with >1 readable candidate.
    Q_PROPERTY(QVariantList ambiguousRelinks READ ambiguousRelinks NOTIFY ambiguousRelinksChanged)
    // #104: Independent open projects in tabs within one workspace.
    Q_PROPERTY(QVariantList openProjects READ openProjects NOTIFY tabsChanged)
    Q_PROPERTY(int activeProjectTab READ activeProjectTab NOTIFY tabsChanged)

public:
    Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory = {}, QObject *parent = nullptr);
    ~Project() override;

    QString path() const { return m_path; }
    QString title() const;
    bool dirty() const;
    bool recoveryAvailable() const { return !m_recoveryFile.isEmpty(); }
    QString recoveryTime() const;

    Q_INVOKABLE bool save(const QString &path = {});
    // Ctrl+S without the wait: the copy of the project is serialized and
    // written on a pool thread; saveFinished says how it went (save()'s
    // messages, opened and the clean state follow then). Falls back to
    // save() while another write is still running. Use save() where the
    // next step needs the file on disk (quitting).
    Q_INVOKABLE void saveInBackground(const QString &path = {});
    Q_INVOKABLE bool saveCopy(const QString &path);
    Q_INVOKABLE bool open(const QString &path);
    // #104: Multi-project tabs with isolated state, dirty tracking, playhead & selection.
    QVariantList openProjects() const;
    int activeProjectTab() const { return m_activeTab; }
    Q_INVOKABLE bool openInNewTab(const QString &path, qint64 currentPlayhead = 0);
    Q_INVOKABLE bool newProjectTab(qint64 currentPlayhead = 0);
    Q_INVOKABLE qint64 switchProjectTab(int index, qint64 currentPlayhead = 0);
    Q_INVOKABLE bool closeProjectTab(int index, bool force = false);
    // Project panel items dropped on another project's tab: copies of the
    // media, subclips and sequences (with the media and sequences those use)
    // go into that project's top bin, and its tab comes forward, as dragging
    // between two Project panels in Premiere. Returns how many came in, -1
    // when nothing could be copied. `playhead` is this tab's, to keep.
    Q_INVOKABLE int copyItemsToTab(const QVariantList &keys, int tab, qint64 playhead = 0);
    // Reveal in Project across projects: the other open tab whose project
    // has `mediaPath`, -1 when none does.
    Q_INVOKABLE int tabHoldingMedia(const QString &mediaPath) const;
    // Open with the parse and the media probes on a worker: opening is true
    // meanwhile, then openFinished(ok, path). False while one is opening.
    Q_INVOKABLE bool openLater(const QString &path);
    // Cancels an in-flight openLater() or restoreRecoveryLater() immediately,
    // interrupting active FFmpeg probes and dismissing the opening overlay.
    Q_INVOKABLE void cancelOpen();
    Q_PROPERTY(bool opening READ opening NOTIFY openingChanged)
    bool opening() const { return m_opening; }
    // How far the worker is with the project's media, for the overlay:
    // "34 of 210". Both 0 while it reads the file, or when nothing opens.
    Q_PROPERTY(int openDone READ openDone NOTIFY openProgressChanged)
    Q_PROPERTY(int openTotal READ openTotal NOTIFY openProgressChanged)
    int openDone() const { return m_openDone; }
    int openTotal() const { return m_openTotal; }
    void setOpenProgress(int done, int total);
    Q_INVOKABLE void newProject();
    Q_INVOKABLE bool restoreRecovery();
    // The same off the GUI thread, as openLater: opening meanwhile, then
    // openFinished(ok, "").
    Q_INVOKABLE bool restoreRecoveryLater();
    Q_INVOKABLE void discardRecovery();
    Q_INVOKABLE void openOrImport(const QVariantList &pathsOrUrls);
    // File > Import of a project: its bins, media, subclips and sequences
    // come into this one, under `bin`. With `folder` they land in a new bin
    // named after the project; without `duplicates` media already here is
    // reused rather than added again (as a full-length subclip); with
    // `hideDependent` the media only the imported sequences use is hidden.
    // Returns how many items came in, or -1 when the file can't be read.
    Q_INVOKABLE int importProject(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent);
    // The same with the read and the probes on a worker; projectImported(count, path).
    Q_INVOKABLE bool importProjectLater(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent);
    Q_INVOKABLE static bool isProjectFile(const QString &path);
    // Link Media: looks through `folder` (and below) for offline files by
    // name, preferring the same size; returns how many were relinked.
    struct FolderMatch {
        QHash<QString, MediaInfo> unique;
        QVariantList ambiguous;
    };
    Q_INVOKABLE int relinkFromFolder(const QString &folder);
    // The same with the walk and the probes on a worker; relinkedFromFolder(count).
    Q_INVOKABLE bool relinkFromFolderLater(const QString &folder);
    QVariantList ambiguousRelinks() const { return m_ambiguousRelinks; }
    Q_INVOKABLE void skipAmbiguousRelink(const QString &offlinePath);
    Q_INVOKABLE void clearAmbiguousRelinks();
    // A file with fewer audio channels than `from` orphans the clips that
    // use the missing ones: with `orphans` empty that stops the relink and
    // asks (fewerAudioChannels); "remove" or "disable" goes ahead.
    Q_INVOKABLE bool relinkFile(const QString &from, const QString &to, const QString &orphans = {});
    // The same with the new file probed on a worker; fileRelinked(from, to, ok).
    Q_INVOKABLE bool relinkFileLater(const QString &from, const QString &to, const QString &orphans = {});
    // A file's earlier paths, newest first (at most two), kept as it is
    // relinked so a project opened again finds media at any of them.
    Q_INVOKABLE QStringList pathHistory(const QString &path) const { return m_history.value(path); }
    // Link Media > Reset: an item made offline is searched for again.
    Q_INVOKABLE void resetOffline(const QString &path);
    // Automatic relink on open: offline files searched for by name in the
    // project's folder and below, then its parent folder and below, off
    // the interface thread. Preferences > Media turns it off.
    void setAutoRelink(bool on) { m_autoRelink = on; }
    Q_INVOKABLE void searchOffline();
    // Where a path saved on another system may be now: Windows drive
    // letters and macOS volumes mapped to the project's folder and this
    // system's mount points, nearest first. Pure; nothing is checked.
    // `mountRoots` hold volumes by name (/Volumes, /media/me); `volumes` are
    // the mounted ones, tried for drive letters and network shares.
    static QStringList crossPlatformCandidates(const QString &path, const QString &projectFolder,
                                               const QStringList &mountRoots = {}, const QStringList &volumes = {});
    // The files named as an offline file in `folders` (each searched to the
    // bottom, in order, visiting at most `budget` entries), as
    // {offline path -> found path}; stops early when `cancel` is set.
    static QHash<QString, QString> searchFolders(const QStringList &offline, const QStringList &folders, int budget,
                                                 const std::atomic<bool> *cancel = nullptr);
    // Edit > Consolidate Duplicates: items that are the same file (by its
    // real path) become one, clips moving onto the one kept; full-length
    // and identical subclips of a file go. Returns how many items went.
    Q_INVOKABLE int consolidateDuplicates();
    // The same with the paths resolved on a worker; duplicatesConsolidated(count).
    Q_INVOKABLE bool consolidateDuplicatesLater();
    // Project Manager: copies the project and every file it uses into
    // `folder`, pointing the copy at the copied media. Returns a report.
    Q_INVOKABLE QString collectFiles(const QString &folder);
    // The same with the copies on a worker; filesCollected(report).
    Q_INVOKABLE bool collectFilesLater(const QString &folder);
    // Where voice-over takes go: "Audio Recordings" beside the project, or
    // in the Music folder before the project is saved.
    Q_INVOKABLE QString recordingsFolder() const;

    QVariantMap settings() const { return m_settings; }
    Q_INVOKABLE static QVariantMap defaultSettings();
    // Changes some settings at once (the dialog's OK); one undo-free edit
    // that marks the project changed.
    Q_INVOKABLE void setSettings(const QVariantMap &values);
    // Settings that come from elsewhere (a Production's shared settings as
    // the project opens): taken on without marking the project changed.
    void adoptSettings(const QVariantMap &values);
    // Scratch Disks: where a kind of file goes. `kind` is capturedVideo,
    // capturedAudio, videoPreviews, audioPreviews, autoSave or templates;
    // the setting is "project" (a folder beside the project), "documents",
    // "cache" (the media cache) or a folder path. Before the first save,
    // "project" falls back to the media cache. In a Production, also
    // "production" (beside the Production's projects) and
    // "production:<folder>" for a folder inside the Production, kept
    // relative so the Production can move.
    Q_INVOKABLE QString scratchFolder(const QString &kind) const;
    // The Production folder this project sits in, "" when it isn't in one.
    Q_PROPERTY(QString productionFolder READ productionFolder NOTIFY pathChanged)
    QString productionFolder() const;
    // A folder picked for a scratch disk, as the setting stores it: inside
    // the Production, relative to it; anywhere else, as it is.
    Q_INVOKABLE QString scratchChoiceFor(const QString &folder) const;
    // A stored custom choice as a folder (a Production-relative one made
    // absolute again), for showing and measuring it.
    Q_INVOKABLE QString resolveScratchChoice(const QString &choice) const;
    // #82: Paste clipboard image (saved to Pasted/ and synchronously imported) or local file URLs.
    // When forTimeline is true, regular media file URLs are returned without calling importFiles()
    // so the timeline can probe & place them once via addBatchLater().
    Q_INVOKABLE QVariantMap pasteClipboard(int binId = 0, bool forTimeline = false);
    // Records the current OS clipboard token whenever an internal copy
    // (timeline clips, effects, or keyframes) runs, so Ctrl+V prefers OS
    // clipboard images/files only when copied more recently.
    Q_INVOKABLE void noteInternalCopy();
    Q_INVOKABLE bool hasNewerClipboardMedia() const;
    // Free space on the disk holding `folder`, in bytes (-1 unknown).
    Q_INVOKABLE static double freeSpace(const QString &folder);
    // Where Auto Save puts versions (Scratch Disks > Project Auto Save).
    Q_INVOKABLE QString versionsFolder() const;

    struct Document {
        QStringList media;
        QHash<QString, QPair<qint64, qint64>> marks;
        QHash<QString, QJsonObject> mediaMeta;  // cached MediaInfo per media path
        QHash<QString, QJsonObject> mediaExtra; // unknown per-media keys from newer versions
        QVector<SequenceEntry> sequences;
        int active = 1;
        QList<int> open;
        QHash<QString, QString> relocated; // absolute paths found again next to the project
        QHash<QString, QStringList> history; // a file's earlier paths, newest first
        QJsonObject organization;          // bins, bin placement and labels (MediaPool)
        QJsonObject settings;              // Project Settings
        // Top-level keys other parts of the app keep in the file (review
        // notes, team and production links), saved and read back as they are.
        QJsonObject extra;
        int formatVersion = 2;
        int schemaVersion = 3;
        QString savedByAppVersion;
        bool newerFormat = false;
        // The active sequence, for callers that only care about one.
        TimelineState state() const;
    };
    // `compact`: no indentation (auto-save and versions, which nobody reads).
    static bool writeFile(const QString &path, const Document &document, QString *error, bool compact = false);
    // The file's JSON, with media also stored relative to `path`'s folder.
    static QJsonObject toJson(const QString &path, const Document &document);
    // A part of the file another object owns: `save` gives its value for
    // each save, `load` gets it back on open (undefined for a new project).
    void addSection(const QString &key, std::function<QJsonValue()> save, std::function<void(const QJsonValue &)> load);
    // Marks the project changed for edits outside the undo stack.
    Q_INVOKABLE void markChanged();
    static bool readFile(const QString &path, Document *document, QString *error,
                         const std::atomic<bool> *cancel = nullptr);
    Document document() const;
    // Puts a document read (and its media probed) elsewhere in place, as
    // open() does after reading (the team project's merge reads on a worker).
    bool openDocument(const QString &path, const Document &doc, const QList<MediaInfo> *probed) { return applyOpened(path, doc, probed); }
    // Whether playback or another long action is running, for auto-save.
    void setBusyCheck(std::function<bool()> busy) { m_busy = std::move(busy); }
    // Auto-save versions: true while one is waiting for a quiet moment.
    Q_INVOKABLE bool versionPending() const { return m_pendingSince.isValid(); }
    // Writes an auto-save version now, or when it's quiet (as the timer does).
    Q_INVOKABLE void requestVersion() { saveVersion(); }
    void setAutosaveInterval(int seconds);
    // Premiere's Auto Save: numbered copies beside the project, every
    // `minutes`, keeping the newest `keep`.
    void setVersions(bool enabled, int minutes, int keep);
    // Auto Save preference: each version also saves the project itself.
    void setAutosaveProject(bool on) { m_autosaveProject = on; }
    // Auto Save > Save a backup copy: each version also goes to `folder`
    // (a synced drive, say); empty turns it off.
    void setBackupFolder(const QString &folder) { m_backupFolder = folder; }
    QStringList recentProjects() const;

    // Convenience for single-sequence callers (the command line, tests).
    static bool writeFile(const QString &path, const QStringList &media,
                          const QHash<QString, QPair<qint64, qint64>> &marks, const TimelineState &state,
                          QString *error);

signals:
    void relinkedFromFolder(int linked);
    void ambiguousRelinksChanged();
    void duplicatesConsolidated(int removed);
    void filesCollected(const QString &report);
    void pathChanged();
    void dirtyChanged();
    void recoveryChanged();
    void message(const QString &text);
    void opened(const QString &path);
    void saveFinished(bool ok, const QString &path);
    // Opening hit trouble: the file didn't read, or media is offline.
    // QML shows the Project Load Error dialog when Preferences asks for it.
    void loadProblems(const QString &heading, const QStringList &details, bool offline);
    void settingsChanged();
    // Project Settings changed by an edit (setSettings), not by opening.
    void settingsEdited();
    // The automatic search on open ran: how many it linked of how many.
    void autoRelinked(int linked, int offline);
    // relinkFile stopped: `to` has fewer audio channels than `from`, and
    // `orphaned` clips use the ones it lacks.
    void fewerAudioChannels(const QString &from, const QString &to, int had, int has, int orphaned);
    void openingChanged();
    void openProgressChanged();
    void projectImported(int count, const QString &path);
    void openFinished(bool ok, const QString &path);
    void fileRelinked(const QString &from, const QString &to, bool ok);
    void tabsChanged();

private:
    bool applyOpened(const QString &path, const Document &doc, const QList<MediaInfo> *probed);
    bool applyRecovered(const QString &file, bool ok, const Document &doc, const QString &error, const QList<MediaInfo> *probed);
    int importDocument(const QString &path, const Document &doc, int bin, bool folder, bool duplicates, bool hideDependent,
                       const QHash<QString, MediaInfo> *alreadyProbed);
    int m_openDone = 0, m_openTotal = 0;
    bool relinkFileWith(const QString &from, const QString &to, const QString &orphans, const MediaInfo &probed);
    bool m_opening = false;
    std::shared_ptr<std::atomic<bool>> m_openCancel;
    quint64 m_openSerial = 0;
    mutable QString m_title, m_titleFor;
    QDateTime m_recoveryModified;
    int applyRelinks(const FolderMatch &match, int total);
    QVariantList m_ambiguousRelinks;
    int consolidateWith(const QHash<QString, QString> &canonical);
    static QString collectInto(const QString &folder, Document doc, const QString &name);
    Q_SLOT void autosave();
    void markClean();

    MediaPool *m_pool;
    Timeline *m_timeline;
    QString m_path;
    QString m_stateDirectory;
    QString m_autosavePrefix;
    QString m_autosaveFile;
    QStringList m_recoveries;
    bool m_recoveryWriteFailed = false;
    void nextRecovery();
    void rotateAutosave();
    void resumeTab();
    QString m_recoveryFile;
    bool m_mediaDirty = false;
    QTimer m_autosaveTimer;
    std::unique_ptr<QLockFile> m_lock;
    QTimer m_versionTimer;
    quint64 m_mediaEdits = 0; // advances on history, media and view edits
    quint64 m_settingsRevision = 0; // advances on project settings changes
    quint64 m_timelineRevision = 0; // advances on timeline state changes (including merged edits)
    quint64 m_tabSnapshotGen = 0;
    bool m_autosavePending = false; // an auto-save waits for the write in flight
    bool m_autosaveInFlight = false;
    struct AutosaveRevision {
        QString file;
        quint64 mediaEdits = 0;
        int undoIndex = 0;
        int cleanGeneration = 0;
        quint64 settingsRevision = 0;
        quint64 timelineRevision = 0;
        bool operator==(const AutosaveRevision &other) const = default;
    };
    AutosaveRevision currentAutosaveRevision() const;
    bool m_hasSavedRecovery = false;
    AutosaveRevision m_savedRecovery;
    QJsonObject m_unknownExtra; // top-level keys no section reads, kept for saving
    QJsonObject m_unknownSettings; // unknown Project Settings keys from newer versions
    QHash<QString, QJsonObject> m_mediaExtra; // unknown per-media keys from newer versions
    // Versions wait while I'm working (typing, dragging, playing) and are
    // written once things go quiet, or anyway when a whole further interval
    // has passed waiting.
    QTimer m_retryTimer;
    QElapsedTimer m_lastInput;
    QElapsedTimer m_pendingSince;
    std::function<bool()> m_busy;
    int m_keepVersions = 20;
    bool m_autosaveProject = false;
    QString m_backupFolder;
    // Auto-save and versions serialize and write on a pool thread, one at a
    // time; a save that marks the project clean meanwhile bumps the
    // generation, and the finished write then removes its auto-save.
    QFuture<void> m_background;
    QHash<QString, QStringList> m_history;
    void rememberMove(const QString &from, const QString &to);
    bool m_autoRelink = true;
    std::shared_ptr<std::atomic<bool>> m_searchCancel;
    int m_cleanGeneration = 0;
    void runInBackground(std::function<void()> work);
    void saveVersion();
    bool eventFilter(QObject *watched, QEvent *event) override;
    void applySettings(const QJsonObject &saved);
    void loadSections(const QJsonObject &extra);
    struct Section {
        QString key;
        std::function<QJsonValue()> save;
        std::function<void(const QJsonValue &)> load;
    };
    QVector<Section> m_sections;
    // #104: Multi-project tab storage.
    struct ProjectTab {
        QString path;
        bool dirty = false;
        Document doc;
        qint64 playhead = 0;
        QVariantList selection;
        std::shared_ptr<QUndoStack> history;
        QString recovery;
        bool mediaDirty = false;
        bool recoverySaved = false;
        quint64 snapshotGen = 0;
    };
    void ensureTabSlot();
    void snapshotActiveTab(qint64 currentPlayhead);
    QVector<ProjectTab> m_tabs;
    mutable QString m_productionFor, m_productionFolder; // productionFolder(), per project path
    int m_activeTab = 0;
    QVariantMap m_settings = defaultSettings();
    // OS clipboard precedence tracking (keeps Timeline::m_clipboard intact).
    quint64 m_clipboardDataChanges = 0;
    bool m_hasInternalCopy = false;
    qint64 m_internalCopyOsCount = -1;
    quint64 m_internalCopyDataChanges = 0;
    QString m_internalCopyMimeSig;
};

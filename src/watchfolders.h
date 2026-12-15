#pragma once
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
class Exporter;
class QFileSystemWatcher;
struct MediaInfo;
class WatchFolders : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList folders READ folders NOTIFY foldersChanged)
    Q_PROPERTY(int pending READ pending NOTIFY activityChanged)
    Q_PROPERTY(QVariantList recent READ recent NOTIFY activityChanged)
public:
    explicit WatchFolders(Exporter *exporter, QObject *parent = nullptr); ~WatchFolders() override;
    QVariantList folders() const;
    int pending() const { return int(m_waiting.size() + m_queued.size()); }
    QVariantList recent() const { return m_recent; }
    Q_INVOKABLE bool add(const QString &folder, const QString &presetId, const QVariantMap &settings, const QString &presetName = {}, const QString &output = {});
    Q_INVOKABLE bool remove(const QString &folder);
    Q_INVOKABLE bool setEnabled(const QString &folder, bool enabled);
    Q_INVOKABLE bool setPreset(const QString &folder, const QString &presetId, const QVariantMap &settings, const QString &presetName = {});
    Q_INVOKABLE int encodeExisting(const QString &folder);
    Q_INVOKABLE int rescan();
    static bool isMedia(const QString &path);
    static QString outputPath(const QString &file, const QString &output, const QString &ext);
    static QString configFile();
signals:
    void foldersChanged(); void activityChanged(); void encoded(const QString &file, const QString &output, bool ok, const QString &message);
private:
    struct Folder {
        QString folder, output, presetId, presetName;
        QVariantMap settings;
        bool enabled = true;
    };
    struct FileStat {
        bool exists = false;
        qint64 size = -1;
        QDateTime modified;
    };
    void applyStats(const QHash<QString, FileStat> &stats);
    bool m_statting = false;
    struct Seen {
        qint64 size = -1;
        QDateTime modified;
        int steady = 0;
        QString folder;
    };
    void load(); void save() const; void watchAll(); void folderChanged(const QString &folder); void check();
    int scan(const Folder &folder, bool queueOld);
    bool handled(const QString &file) const;
    void markHandled(const QString &file); void loadLedger(const QString &folder);
    void saveLedger(const QString &folder) const; void saveDirtyLedgers(); void rescanChanged(); void startAsyncScan(const QString &folder);
    struct ScannedFile {
        QString path;
        QString fileName;
        qint64 size = -1;
        QDateTime modified;
    };
    void applyScanResults(const QString &folder, const QVector<ScannedFile> &files);
    QTimer m_rescanTimer;
    QSet<QString> m_changedFolders;
    QSet<QString> m_scanningFolders;
    QSet<QString> m_rescanAgain;
    QTimer m_ledgerTimer;
    QSet<QString> m_dirtyLedgers;
    bool queue(const Folder &folder, const QString &file);
    void probeAndQueue(const QString &folderPath, const QString &file);
    bool queueProbed(const Folder &folder, const QString &file, const MediaInfo &info);
    void finished(bool ok, const QString &path, const QString &message);
    const Folder *find(const QString &folder) const;
    QPointer<Exporter> m_exporter;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_settle;
    QVector<Folder> m_folders;
    QHash<QString, Seen> m_waiting;
    QHash<QString, QString> m_queued;
    QHash<QString, QSet<QString>> m_ledger;
    QVariantList m_recent;
};

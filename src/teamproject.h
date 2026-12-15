#pragma once
#include "teammerge.h"
#include <QFileSystemWatcher>
#include <functional>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
class Project;
class TeamProject : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shared READ shared NOTIFY stateChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)
    Q_PROPERTY(QString name READ name NOTIFY stateChanged)
    Q_PROPERTY(int baseVersion READ baseVersion NOTIFY stateChanged)
    Q_PROPERTY(int latestVersion READ latestVersion NOTIFY stateChanged)
    Q_PROPERTY(bool incoming READ incoming NOTIFY stateChanged)
    Q_PROPERTY(bool outgoing READ outgoing NOTIFY stateChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY authorChanged)
    Q_PROPERTY(QVariantList versions READ versions NOTIFY versionsChanged)
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY conflictsChanged)
    Q_PROPERTY(QVariantMap locks READ locks NOTIFY stateChanged)
    Q_PROPERTY(QStringList collaborators READ collaborators NOTIFY stateChanged)
    Q_PROPERTY(int autoSaveSeconds READ autoSaveSeconds WRITE setAutoSaveSeconds NOTIFY stateChanged)
public:
    explicit TeamProject(Project *project, QObject *parent = nullptr);
    bool shared() const { return !m_folder.isEmpty(); }
    QString folder() const { return m_folder; }
    QString name() const;
    int baseVersion() const { return m_base; }
    int latestVersion() const { return m_latest; }
    bool incoming() const { return shared() && m_latest > m_base; }
    bool outgoing() const;
    QString author() const;
    void setAuthor(const QString &author);
    QVariantList versions() const { return m_versions; }
    QVariantList conflicts() const { return m_conflicts; }
    QVariantMap locks() const { return m_locks; }
    QStringList collaborators() const;
    int autoSaveSeconds() const { return m_autoSaveSeconds; }
    void setAutoSaveSeconds(int seconds);
    Q_INVOKABLE QString shareProject(const QString &parentFolder);
    Q_INVOKABLE bool join(const QString &teamFolder, const QString &localPath);
    Q_INVOKABLE void leave();
    Q_INVOKABLE bool getLatest();
    Q_INVOKABLE bool shareChanges(const QString &comment = {});
    Q_INVOKABLE bool resolve(const QVariantMap &choices);
    Q_INVOKABLE void cancelResolve();
    Q_INVOKABLE void getLatestLater();
    Q_INVOKABLE void shareChangesLater(const QString &comment = {});
    Q_INVOKABLE void resolveLater(const QVariantMap &choices);
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    bool busy() const { return m_busy; }
    Q_INVOKABLE bool restoreVersion(int n);
    Q_INVOKABLE bool lockSequence(int id);
    Q_INVOKABLE bool unlockSequence(int id);
    Q_INVOKABLE QString lockedBy(int id) const;
    Q_INVOKABLE void refresh();
    QJsonObject versionJson(int n) const;
    static QString versionFile(const QString &folder, int n);
signals:
    void stateChanged(); void authorChanged(); void versionsChanged(); void conflictsChanged(); void message(const QString &text); void busyChanged();
private:
    bool m_busy = false;
    void setBusy(bool on);
    struct MergeWork {
        int latest = 0;
        QJsonObject theirs, base, mine, merged;
        QList<teammerge::Conflict> conflicts;
        QStringList changes;
        bool fastForward = false;
    };
    static MergeWork computeMerge(const QString &folder, int latest, int baseVersion, const QJsonObject &mine, const QHash<QString, QString> &choices);
    static QJsonObject readVersion(const QString &folder, int n);
    bool showConflicts(const QList<teammerge::Conflict> &conflicts, int latest);
    void afterMerge(int latest, bool keepDirty, const QStringList &changes);
    void mergeLatestLater(const QHash<QString, QString> &choices, const std::function<void(bool)> &then);
    void applyLater(const QJsonObject &json, int base, const std::function<void(bool)> &then); void shareRestLater(const QString &comment);
    QJsonObject currentJson() const;
    mutable bool m_outgoingKnown = false, m_outgoing = false; mutable int m_outgoingBase = -1;
    mutable QString m_outgoingFolder; mutable QString m_versionJsonFile; mutable QString m_name, m_nameFolder;
    QHash<int, QVariantMap> m_versionMeta;
    QString m_versionMetaFolder;
    QString m_member;
    bool m_versionMetaMissing = false;
    struct Scan {
        QString folder;
        int latest = 0;
        QSet<int> present;
        QVariantMap locks;
        QHash<int, QVariantMap> metas;
    };
    static Scan scanFolder(const QString &folder, const QSet<int> &known);
    void applyScan(const Scan &scan); void refreshLater();
    bool m_scanning = false, m_rescan = false;
    mutable QJsonObject m_versionJson;
    bool apply(const QJsonObject &json, int base);
    bool publish(const QJsonObject &json, const QString &comment, const QJsonObject &previous);
    bool mergeLatest(const QHash<QString, QString> &choices);
    void loadSection(const QJsonValue &value); void watch(); void liveSave(); Project *m_project;
    QString m_folder;
    int m_base = 0;
    int m_latest = 0;
    QString m_author;
    QVariantList m_versions;
    QVariantList m_conflicts;
    QVariantMap m_locks;
    bool m_shareAfterResolve = false;
    QString m_pendingComment;
    int m_pendingLatest = 0;
    QFileSystemWatcher m_watcher;
    QTimer m_poll;
    QTimer m_liveTimer;
    int m_autoSaveSeconds = 20;
    bool m_applying = false;
};

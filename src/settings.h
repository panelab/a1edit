#pragma once
#include <memory>
#include <QQmlPropertyMap>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
class Settings : public QQmlPropertyMap {
    Q_OBJECT
    Q_PROPERTY(bool gpuPreparing READ gpuPreparing NOTIFY gpuPreparingChanged)
    Q_PROPERTY(QString cacheDirectory READ cacheDirectory NOTIFY cacheDirectoryChanged)
    Q_PROPERTY(qint64 cacheBytes READ cacheBytes NOTIFY cacheBytesChanged)
    Q_PROPERTY(QVariantMap recentDetails READ recentDetails NOTIFY recentDetailsChanged)
public:
    explicit Settings(const QString &file = {}, QObject *parent = nullptr); ~Settings() override;
    static QVariantMap defaults();
    QVariant get(const QString &key) const {
        if (m_reads) m_reads->insert(key);
        return value(key);
    }
    template <typename F> void recordReads(QSet<QString> *keys, F &&fn) {
        QSet<QString> *outer = m_reads;
        m_reads = keys; fn(); m_reads = outer;
        if (outer && outer != keys) outer->unite(*keys);
    }
    template <typename F> void watch(QObject *context, F fn) {
        auto keys = std::make_shared<QSet<QString>>();
        recordReads(keys.get(), fn);
        connect(this, &Settings::changed, context, [this, keys, fn](const QString &key) {
            if (keys->contains(key)) recordReads(keys.get(), fn);
        });
    }
    QString cacheDirectory() const;
    static QVariantMap cacheDiskIssue(const QString &cachePath, bool accessible, bool valid, qint64 bytesAvailable, const QString &rootPath);
    static QVariantMap checkCacheDiskAt(const QString &target, bool customConfigured);
    QVariantMap checkCacheDisk() const;
    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    Q_INVOKABLE void setMany(const QVariantMap &values);
    Q_INVOKABLE void resetAll();
    Q_INVOKABLE void resetKeys(const QStringList &keys);
    Q_INVOKABLE static QVariant defaultValue(const QString &key) { return defaults().value(key); }
    Q_INVOKABLE QVariant readJsonFile(const QString &path) const;
    Q_INVOKABLE bool writeJsonFile(const QString &path, const QVariant &value) const;
    Q_INVOKABLE void addRecent(const QString &path);
    Q_INVOKABLE void removeRecent(const QString &path);
    Q_INVOKABLE qint64 cacheSize() const;
    Q_INVOKABLE bool clearCache(bool includeProxies);
    Q_INVOKABLE int pruneCache();
    Q_INVOKABLE void pruneCacheLater();
    Q_INVOKABLE void measureCacheSize();
    qint64 cacheBytes() const { return m_cacheBytes; }
    Q_INVOKABLE QVariantList audioOutputs() const;
    Q_INVOKABLE QVariantList audioInputs() const;
    Q_PROPERTY(int audioDevicesRevision READ audioDevicesRevision NOTIFY audioDevicesChanged)
    int audioDevicesRevision() const { return m_audioDevicesRevision; }
    Q_INVOKABLE QVariantMap audioOutputInfo(const QString &id) const;
    Q_INVOKABLE static QString audioDeviceClass();
    Q_INVOKABLE static bool fileExists(const QString &path);
    Q_INVOKABLE static QVariantMap fileDetails(const QString &path);
    QVariantMap recentDetails() const { return m_recentDetails; }
    Q_INVOKABLE void refreshRecentDetails();
    Q_INVOKABLE static QString bundledText(const QString &resource);
    static QVariantMap fileDetailsNow(const QString &path);
    Q_INVOKABLE QString labelPresetFolder() const;
    Q_INVOKABLE QStringList labelPresets() const;
    Q_INVOKABLE bool saveLabelPreset(const QString &name);
    Q_INVOKABLE bool loadLabelPreset(const QString &pathOrName);
    Q_INVOKABLE bool deleteLabelPreset(const QString &name);
    Q_INVOKABLE static double installedRamGb();
    Q_INVOKABLE double availableRamGb() const;
    Q_INVOKABLE static double usedRamGb();
    Q_INVOKABLE static double freeSystemRamGb();
    Q_INVOKABLE static QVariantList compatibilityIssues(bool audio = true, const QString &cachePath = {}, bool customCache = false);
    Q_INVOKABLE void checkCompatibility(bool always = false);
    Q_INVOKABLE void benchMachineLater();
    static QVariantMap systemSummary();
    static qint64 gpuMemoryMb(const QString &drmRoot = QStringLiteral("/sys/class/drm"), bool askNvidia = true);
    static qint64 gpuMemoryMbNow(const QString &drmRoot, bool askNvidia);
    static QVariantMap gpuMemoryIssue(qint64 mb);
    static QVariantMap gpuMemoryIssue(qint64 mb, bool integrated, double ramGb);
    static void setSystemFact(const QString &key, const QString &value);
    static QVariantMap systemFacts();
    Q_INVOKABLE static QString systemReport();
    Q_INVOKABLE static void retryGpu();
    Q_INVOKABLE static QStringList gpuBlockedSteps();
    Q_INVOKABLE static QString machineClass();
    static QString machineClassFor(int threads, double ramGb, qint64 gpuMb, bool gpuIntegrated);
    Q_INVOKABLE QStringList applyLowEndSettings();
    Q_INVOKABLE bool saveSystemReport(const QString &path) const;
    Q_INVOKABLE QVariantList gpuChoices() const;
    Q_INVOKABLE static bool onBattery();
    static qint64 memoryBudget(qint64 most);
    static void setMemoryState(double availableGb, bool pressure);
    static bool isRotational(const QString &path);
    static bool noteMediaDisk(const QString &path);
    static bool rotationalMedia();
    static double defaultReservedGb(double installedGb);
    static QVariantMap osIssue(const QString &os, int major, int minor, int build);
    Q_INVOKABLE static bool openSoundSettings();
    Q_INVOKABLE int deleteCacheFiles(bool unusedOnly, const QStringList &keep);
    Q_INVOKABLE bool deleteCacheFilesLater(bool unusedOnly, const QStringList &keep);
    Q_INVOKABLE static QString findProgram(const QStringList &names);
    Q_INVOKABLE static bool openInNewWindow(const QString &path);
    bool gpuPreparing() const { return m_gpuPreparing; }
    void setGpuPreparing(bool preparing) {
        if (m_gpuPreparing == preparing) return;
        m_gpuPreparing = preparing; emit gpuPreparingChanged();
    }
signals:
    void gpuPreparingChanged(); void changed(const QString &key);
    void compatibilityChecked(const QVariantList &issues, bool always, const QVariantMap &summary); void cacheDirectoryChanged();
    void cacheBytesChanged(); void audioDevicesChanged(); void recentDetailsChanged(); void cachePruned(int removed);
    void cacheFilesDeleted(int count);
protected:
    QVariant updateValue(const QString &key, const QVariant &input) override;
private:
    bool m_gpuPreparing = false;
    void load(); void save();
    QString m_file;
    QTimer m_saveTimer;
    bool m_benchQueued = false;
    QSet<QString> m_changedKeys;
    qint64 m_cacheBytes = -1;
    void watchAudioDevices() const; mutable class QMediaDevices *m_devices = nullptr; mutable QVariantList m_outputsList, m_inputsList;
    int m_audioDevicesRevision = 0;
    QVariantMap m_recentDetails;
    int m_recentRefresh = 0;
    bool m_pruning = false, m_measuring = false;
    static int prune(const QString &directory, const QString &mode, int maxDays, double maxGb);
    static qint64 folderSize(const QString &directory);
    static int deleteCacheFilesIn(const QString &directory, bool unusedOnly, const QStringList &keep);
    static inline thread_local QSet<QString> *m_reads = nullptr;
};

#pragma once

#include <memory>

#include <QQmlPropertyMap>
#include <QSet>
#include <QTimer>
#include <QVariantMap>

// Preferences, readable and writable from QML as `prefs.timelineTrackHeight`.
// Every key has a default here; only values that differ are saved, to
// ~/.config/a1edit/preferences.json, a moment after the last change.
class Settings : public QQmlPropertyMap {
    Q_OBJECT
    // True from a first start (no pipeline cache yet) until a monitor has
    // drawn: the interface says the GPU is being prepared meanwhile.
    Q_PROPERTY(bool gpuPreparing READ gpuPreparing NOTIFY gpuPreparingChanged)
    Q_PROPERTY(QString cacheDirectory READ cacheDirectory NOTIFY cacheDirectoryChanged)
    Q_PROPERTY(qint64 cacheBytes READ cacheBytes NOTIFY cacheBytesChanged)
    // Home's recent projects as statted on a worker: path -> fileDetails
    // ({} when the file is gone); a path not in it isn't known yet.
    Q_PROPERTY(QVariantMap recentDetails READ recentDetails NOTIFY recentDetailsChanged)

public:
    explicit Settings(const QString &file = {}, QObject *parent = nullptr);
    ~Settings() override;

    static QVariantMap defaults();
    QVariant get(const QString &key) const
    {
        if (m_reads)
            m_reads->insert(key);
        return value(key);
    }
    // Runs `fn`, adding every key it reads through get() (and the getters
    // below) to `keys`, so a handler of `changed` can skip keys it doesn't
    // read. GUI thread only.
    template <typename F> void recordReads(QSet<QString> *keys, F &&fn)
    {
        QSet<QString> *outer = m_reads;
        m_reads = keys;
        fn();
        m_reads = outer;
        if (outer && outer != keys)
            outer->unite(*keys);
    }
    // `fn` now, then again on each change of a key it read (the keys it
    // reads are recorded on every run, so a branch taken later counts).
    template <typename F> void watch(QObject *context, F fn)
    {
        auto keys = std::make_shared<QSet<QString>>();
        recordReads(keys.get(), fn);
        connect(this, &Settings::changed, context, [this, keys, fn](const QString &key) {
            if (keys->contains(key))
                recordReads(keys.get(), fn);
        });
    }
    QString cacheDirectory() const;
    // Evaluates low-space / unavailable-volume warning for the configured media cache (#100).
    // Pure helper allows deterministic two-volume testing without filling a disk.
    static QVariantMap cacheDiskIssue(const QString &cachePath, bool accessible, bool valid, qint64 bytesAvailable, const QString &rootPath);
    static QVariantMap checkCacheDiskAt(const QString &target, bool customConfigured);
    QVariantMap checkCacheDisk() const;

    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    // Many keys in one go: one insert, one save (Display Presets).
    Q_INVOKABLE void setMany(const QVariantMap &values);
    Q_INVOKABLE void resetAll();
    Q_INVOKABLE void resetKeys(const QStringList &keys);
    // A key's built-in value, for "Reset" buttons that work on a draft.
    Q_INVOKABLE static QVariant defaultValue(const QString &key) { return defaults().value(key); }
    // A small JSON file for QML (guide templates, say): its value, or
    // undefined when it can't be read; writing replaces it atomically.
    Q_INVOKABLE QVariant readJsonFile(const QString &path) const;
    Q_INVOKABLE bool writeJsonFile(const QString &path, const QVariant &value) const;
    Q_INVOKABLE void addRecent(const QString &path);
    Q_INVOKABLE void removeRecent(const QString &path);
    Q_INVOKABLE qint64 cacheSize() const;
    Q_INVOKABLE bool clearCache(bool includeProxies);
    // Media Cache management: drops waveform and thumbnail files older
    // than the day limit, or the oldest past the size limit, as
    // Preferences says. Returns how many files went.
    Q_INVOKABLE int pruneCache();
    // The same on a worker (the walk and deletes can take seconds on a big
    // cache); cachePruned says how many went. One at a time.
    Q_INVOKABLE void pruneCacheLater();
    // The cache's size measured on a worker: cacheBytes is -1 until the
    // first measure, then the last one; cacheBytesChanged when it lands.
    Q_INVOKABLE void measureCacheSize();
    qint64 cacheBytes() const { return m_cacheBytes; }
    Q_INVOKABLE QVariantList audioOutputs() const;
    Q_INVOKABLE QVariantList audioInputs() const;
    // Bumps when the system's audio devices change (the lists above are
    // kept until then).
    Q_PROPERTY(int audioDevicesRevision READ audioDevicesRevision NOTIFY audioDevicesChanged)
    int audioDevicesRevision() const { return m_audioDevicesRevision; }
    // An output's channel count and sample rate range, for Audio Hardware.
    Q_INVOKABLE QVariantMap audioOutputInfo(const QString &id) const;
    // The sound server Qt Multimedia talks to: "PulseAudio" or "PipeWire
    // (PulseAudio)" on Linux, and the platform's own elsewhere.
    Q_INVOKABLE static QString audioDeviceClass();
    Q_INVOKABLE static bool fileExists(const QString &path);
    // Size, dates and folder of a file, for the Metadata panel.
    Q_INVOKABLE static QVariantMap fileDetails(const QString &path);
    QVariantMap recentDetails() const { return m_recentDetails; }
    // Stats every recent project on a worker (an unmounted network volume
    // blocks a stat), then recentDetailsChanged.
    Q_INVOKABLE void refreshRecentDetails();
    // A text bundled with the app (":/help/README.md" for F1's help).
    Q_INVOKABLE static QString bundledText(const QString &resource);
    static QVariantMap fileDetailsNow(const QString &path);
    // Label color presets (Preferences > Labels): the label names, colors
    // and defaults saved as a JSON file in the presets folder, listed by
    // name, applied by name or imported from any file.
    Q_INVOKABLE QString labelPresetFolder() const;
    Q_INVOKABLE QStringList labelPresets() const;
    Q_INVOKABLE bool saveLabelPreset(const QString &name);
    Q_INVOKABLE bool loadLabelPreset(const QString &pathOrName);
    Q_INVOKABLE bool deleteLabelPreset(const QString &name);

    // Memory: the machine's RAM in GB, and what A1Edit may use after
    // Preferences reserves some for other programs.
    Q_INVOKABLE static double installedRamGb();
    Q_INVOKABLE double availableRamGb() const;
    // Memory A1Edit is using now (resident), in GB.
    Q_INVOKABLE static double usedRamGb();
    // Memory the rest of the system could still give, in GB.
    Q_INVOKABLE static double freeSystemRamGb();
    // Startup checks (General > Show system compatibility issues): what
    // this system lacks that A1Edit uses, each {title, detail}.
    // `audio`: also check for an output device (GUI thread only).
    Q_INVOKABLE static QVariantList compatibilityIssues(bool audio = true, const QString &cachePath = {}, bool customCache = false);
    // The same on a worker, answered with compatibilityChecked: the GPU
    // memory read may run a program (nvidia-smi), which startup shouldn't
    // wait for. `always`: answered even with no issues (Help > System
    // Compatibility Report).
    Q_INVOKABLE void checkCompatibility(bool always = false);
    // The first-start benchmark (machinebench.h), half a minute from now on
    // a worker, unless this version of it has run on this machine. A slow
    // result goes into machineClass() and the compatibility check.
    Q_INVOKABLE void benchMachineLater();
    // What the report says of the machine: {os, cpus, ramGb, gpuMemoryMb}
    // (may run nvidia-smi: not for the GUI thread).
    static QVariantMap systemSummary();
    // Dedicated GPU memory in MB, the largest of the GPUs; -1 when the
    // system doesn't say (integrated or virtual GPUs, macOS's unified memory).
    // Linux reads `drmRoot` (amdgpu, Intel discrete) then asks nvidia-smi.
    static qint64 gpuMemoryMb(const QString &drmRoot = QStringLiteral("/sys/class/drm"), bool askNvidia = true);
    static qint64 gpuMemoryMbNow(const QString &drmRoot, bool askNvidia);
    // The issue for `mb` of GPU memory, or an empty map when it's enough
    // (or unknown): under 2 GB is below the minimum, under 4 GB short for 4K.
    static QVariantMap gpuMemoryIssue(qint64 mb);
    // The same for the adapter the interface draws with: integrated
    // graphics are judged by the system's RAM, not their own small slice.
    static QVariantMap gpuMemoryIssue(qint64 mb, bool integrated, double ramGb);
    // Facts other parts report for the summary and the system report:
    // "interface" (Direct3D 11, Vulkan, Software), "decode", "export".
    static void setSystemFact(const QString &key, const QString &value);
    static QVariantMap systemFacts();
    // The machine as plain text, for Copy in the report and for issues.
    Q_INVOKABLE static QString systemReport();
    // Preferences > Graphics > Try the GPU Again: forgets what the crash
    // guard blocked; the next start tries every backend afresh.
    Q_INVOKABLE static void retryGpu();
    Q_INVOKABLE static QStringList gpuBlockedSteps();
    // "low", "mid" or "high": what the CPU threads, the RAM and (once the
    // first frame is up) the drawing GPU amount to. Low is four threads or
    // fewer, under 7 GB, or a GPU with under 2 GB of its own; high is 12
    // threads, 15 GB and a GPU with 6 GB of its own. From the hardware's
    // figures, not a timed benchmark.
    Q_INVOKABLE static QString machineClass();
    static QString machineClassFor(int threads, double ramGb, qint64 gpuMb, bool gpuIntegrated);
    // Preferences > Graphics > Low-End Settings (and the compatibility
    // report's button): quarter-resolution playback, waveforms on demand,
    // the long audio buffer, fewer decoders and frames kept, proxies
    // offered. Returns what changed, one line each, for the interface.
    Q_INVOKABLE QStringList applyLowEndSettings();
    // Help > Save System Report: the report, the crash guard's state, the
    // encoder trials and this run's and the last run's log in one text
    // file to attach to an issue.
    Q_INVOKABLE bool saveSystemReport(const QString &path) const;
    // Preferences > Graphics > GPU: [{id, label}], "" for Automatic first.
    Q_INVOKABLE QVariantList gpuChoices() const;
    // A laptop running on its battery.
    Q_INVOKABLE static bool onBattery();
    // What a cache may hold out of `most`, its size on a machine with 12 GB
    // free for A1Edit: less in proportion on smaller ones (a quarter at
    // least), half of that under memory pressure. main() keeps the state.
    static qint64 memoryBudget(qint64 most);
    static void setMemoryState(double availableGb, bool pressure);
    // Whether the disk holding `path` is a spinning one (remembered by
    // volume; false when it can't be told). A1EDIT_ROTATIONAL=0/1 overrides.
    static bool isRotational(const QString &path);
    // Called with imported media: the first file found on a hard disk
    // drops the I/O pool to two threads and returns true, once. After it
    // rotationalMedia() holds for the session.
    static bool noteMediaDisk(const QString &path);
    static bool rotationalMedia();
    // Memory > RAM reserved for other applications, by default.
    static double defaultReservedGb(double installedGb);
    // The issue when the OS is older than A1Edit supports, else empty:
    // Windows 10 1809 (build 17763), macOS 12, Linux kernel 5.4.
    static QVariantMap osIssue(const QString &os, int major, int minor, int build);
    // Audio Hardware > Settings…: the desktop's sound settings, if one is
    // installed. False when none was found.
    Q_INVOKABLE static bool openSoundSettings();
    // Media Cache > Delete…: cache files for media not in `keep` (unused),
    // or all of them. Returns how many went.
    Q_INVOKABLE int deleteCacheFiles(bool unusedOnly, const QStringList &keep);
    // The same on a worker; cacheFilesDeleted(count) when done.
    Q_INVOKABLE bool deleteCacheFilesLater(bool unusedOnly, const QStringList &keep);
    // A program beside the A1Edit binary or on PATH, or empty.
    Q_INVOKABLE static QString findProgram(const QStringList &names);
    // General > Projects > Open in new window: a second A1Edit with
    // `path`. False if it couldn't start.
    Q_INVOKABLE static bool openInNewWindow(const QString &path);

    bool gpuPreparing() const { return m_gpuPreparing; }
    void setGpuPreparing(bool preparing)
    {
        if (m_gpuPreparing == preparing)
            return;
        m_gpuPreparing = preparing;
        emit gpuPreparingChanged();
    }

signals:
    void gpuPreparingChanged();
    void changed(const QString &key);
    void compatibilityChecked(const QVariantList &issues, bool always, const QVariantMap &summary);
    void cacheDirectoryChanged();
    void cacheBytesChanged();
    void audioDevicesChanged();
    void recentDetailsChanged();
    void cachePruned(int removed);
    void cacheFilesDeleted(int count);

protected:
    QVariant updateValue(const QString &key, const QVariant &input) override;

private:
    bool m_gpuPreparing = false;
    void load();
    void save();

    QString m_file;
    QTimer m_saveTimer;
    bool m_benchQueued = false;
    // Keys this window changed since its last save: only those are written
    // over what's on disk, so two windows don't revert each other's changes.
    QSet<QString> m_changedKeys;
    qint64 m_cacheBytes = -1;
    void watchAudioDevices() const;
    mutable class QMediaDevices *m_devices = nullptr;
    mutable QVariantList m_outputsList, m_inputsList;
    int m_audioDevicesRevision = 0;
    QVariantMap m_recentDetails;
    int m_recentRefresh = 0; // the latest refreshRecentDetails run
    bool m_pruning = false, m_measuring = false;
    // pruneCache's work, any thread.
    static int prune(const QString &directory, const QString &mode, int maxDays, double maxGb);
    static qint64 folderSize(const QString &directory);
    static int deleteCacheFilesIn(const QString &directory, bool unusedOnly, const QStringList &keep);
    // Per thread, so a worker reading a preference never touches the set.
    static inline thread_local QSet<QString> *m_reads = nullptr;
};

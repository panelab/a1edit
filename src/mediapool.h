#pragma once
#include "mediainfo.h"
#include "cards.h"
#include <QAbstractListModel>
#include <functional>
#include <QJsonObject>
#include <QPointF>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <memory>
class MediaPool : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(bool findingFaces READ findingFaces NOTIFY findFacesProgress)
    Q_PROPERTY(double findFacesDone READ findFacesDone NOTIFY findFacesProgress)
    Q_PROPERTY(double stillSeconds MEMBER m_stillSeconds NOTIFY countChanged)
    Q_PROPERTY(bool importFolders MEMBER m_importFolders NOTIFY countChanged)
    Q_PROPERTY(bool importImageSequence MEMBER m_importSequence NOTIFY countChanged)
    Q_PROPERTY(QString cardFolder MEMBER m_cardFolder NOTIFY countChanged)
    Q_PROPERTY(QVariantList bins READ bins NOTIFY organizationChanged)
    Q_PROPERTY(QVariantList subclips READ subclips NOTIFY organizationChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(int offlineRevision READ offlineRevision NOTIFY offlineChanged)
    Q_PROPERTY(double freeformTileSize READ freeformTileSize WRITE setFreeformTileSize NOTIFY viewStateRevisionChanged)
    Q_PROPERTY(int viewStateRevision READ viewStateRevision NOTIFY viewStateRevisionChanged)
public:
    enum Role {
        PathRole = Qt::UserRole + 1, NameRole, DurationUsRole, DurationTextRole, HasVideoRole, HasAudioRole,
        StillRole, WidthRole, HeightRole, FpsRole, SummaryRole, OfflineRole, InUsRole, OutUsRole, CodecRole,
        VideoInfoRole, AudioInfoRole, BinRole, LabelRole
    };
    explicit MediaPool(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return m_items.size(); }
    int pending() const { return m_pending; }
    const MediaInfo *info(const QString &path) const;
    Q_INVOKABLE QStringList paths() const;
    QHash<QString, QPair<qint64, qint64>> marks() const;
    void load(const QStringList &paths, const QHash<QString, QPair<qint64, qint64>> &marks, const QList<MediaInfo> *probed = nullptr);
    static QList<MediaInfo> probeAll(const QStringList &paths, const std::function<void()> &probedOne = {});
    void addLater(const QString &path, int bin, const std::function<void(bool)> &done); void clear();
    Q_INVOKABLE void importFiles(const QVariantList &pathsOrUrls, int bin = 0, int sequence = -1);
    Q_INVOKABLE static QString imageSequenceOf(const QString &file);
    Q_INVOKABLE static QVariantMap layeredFile(const QString &path);
    Q_INVOKABLE QVariantMap importLayered(const QString &path, const QString &mode, const QVariantList &layers, int bin = 0);
    Q_INVOKABLE bool importLayeredLater(const QString &path, const QString &mode, const QVariantList &layers, int bin = 0);
    Q_INVOKABLE void remove(const QString &path);
    Q_INVOKABLE bool addNow(const QString &path, int bin = 0);
    bool addProbed(const MediaInfo &info, int bin = 0);
    Q_INVOKABLE QVariantMap get(const QString &path) const;
    Q_INVOKABLE static QVariantMap probe(const QString &path);
    Q_INVOKABLE double keyframeGap(const QString &path) const;
    Q_INVOKABLE double seekCost(const QString &path) const;
    Q_INVOKABLE double durationSeconds(const QString &path) const;
    Q_INVOKABLE bool heavyForMachine(const QString &path) const;
    Q_INVOKABLE void setMarks(const QString &path, qint64 inUs, qint64 outUs);
    QPair<qint64, qint64> marksOf(const QString &path) const {
        const int row = rowOf(path);
        return row < 0 ? QPair<qint64, qint64>{-1, -1} : QPair<qint64, qint64>{m_items[row].inUs, m_items[row].outUs};
    }
    int rowOfPath(const QString &path) const { return rowOf(path); }
    Q_INVOKABLE QVariantList markers(const QString &path) const { return m_markers.value(path); }
    Q_INVOKABLE bool addMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool removeMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool clearMarkers(const QString &path);
    Q_PROPERTY(int markersRevision READ markersRevision NOTIFY markersChanged)
    int markersRevision() const { return m_markersRevision; }
    Q_INVOKABLE QStringList offlinePaths() const;
    Q_INVOKABLE bool isOffline(const QString &path) const { return m_offlineSet.contains(path); }
    int offlineRevision() const { return m_offlineRevision; }
    const QSet<QString> &offlineSet() const { return m_offlineSet; }
    bool relink(const QString &from, const QString &to);
    static const QStringList &mediaFilePatterns();
    bool relinkProbed(const QString &from, const MediaInfo &info);
    Q_INVOKABLE static QString formatDuration(qint64 us, double fps);
    Q_INVOKABLE QVariantList items() const;
    Q_INVOKABLE bool findFaces(const QStringList &paths = {});
    Q_INVOKABLE void cancelFindFaces();
    Q_INVOKABLE QVariantMap rawSdkStatus() const;
    bool findingFaces() const { return m_findingFaces; }
    double findFacesDone() const { return m_findFacesDone; }
    QVariantList bins() const;
    int revision() const { return m_revision; }
    Q_INVOKABLE int newBin(const QString &name, int parent = 0);
    Q_INVOKABLE bool renameBin(int id, const QString &name);
    Q_INVOKABLE bool deleteBin(int id);
    Q_INVOKABLE bool moveToBin(const QStringList &keys, int bin);
    Q_INVOKABLE bool moveBin(int id, int parent);
    Q_INVOKABLE int binOf(const QString &key) const { return m_binOf.value(key, 0); }
    Q_INVOKABLE QString binName(int id) const;
    Q_INVOKABLE int binParent(int id) const;
    Q_INVOKABLE bool isInside(int bin, int ancestor) const;
    Q_INVOKABLE int labelOf(const QString &key) const { return m_labelOf.value(key, -1); }
    Q_INVOKABLE void setLabel(const QStringList &keys, int label);
    Q_INVOKABLE bool isHidden(const QString &key) const { return m_hidden.contains(key); }
    Q_INVOKABLE void setHidden(const QStringList &keys, bool hidden);
    Q_INVOKABLE int hiddenCount() const { return int(m_hidden.size()); }
    Q_INVOKABLE void setColorOverride(const QStringList &paths, int transfer);
    Q_INVOKABLE int colorOverride(const QString &path) const { return m_colorOverrides.value(path, -1); }
    Q_INVOKABLE void setInputLut(const QStringList &paths, const QString &lut);
    Q_INVOKABLE QString inputLut(const QString &path) const { return m_inputLuts.value(path); }
    Q_INVOKABLE void setAudioFormat(const QStringList &paths, int format);
    Q_INVOKABLE int audioFormat(const QString &path) const { return m_audioFormats.value(path, -1); }
    Q_INVOKABLE QVariantList audioChannelMap(const QString &path) const { return m_channelMaps.value(path); }
    Q_INVOKABLE QVariantMap setAudioChannelMap(const QStringList &paths, const QVariantList &map);
    Q_INVOKABLE void setMasterSpeed(const QStringList &paths, double speed, bool reverse);
    Q_INVOKABLE double masterSpeed(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).first; }
    Q_INVOKABLE bool masterReverse(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).second; }
    Q_INVOKABLE int detectedLog(const QString &path) const;
    Q_PROPERTY(int logRevision READ logRevision NOTIFY logRevisionChanged)
    int logRevision() const { return m_logRevision; }
    Q_INVOKABLE QString logName(int transfer) const;
    Q_INVOKABLE QVariantList colorSpaceChoices() const;
    QVariantList subclips() const;
    Q_INVOKABLE QVariantList binList() const { return bins(); }
    Q_INVOKABLE QVariantList subclipList() const { return subclips(); }
    Q_INVOKABLE QString makeSubclip(const QString &path, const QString &name, qint64 inUs, qint64 outUs, int bin = 0);
    Q_INVOKABLE bool removeSubclip(const QString &key);
    Q_INVOKABLE bool renameSubclip(const QString &key, const QString &name);
    Q_INVOKABLE bool setSubclipRange(const QString &key, qint64 inUs, qint64 outUs);
    int repointSubclips(const QString &from, const QString &to);
    Q_INVOKABLE void makeOffline(const QStringList &paths);
    Q_INVOKABLE void interpret(const QStringList &paths, int num, int den);
    Q_INVOKABLE QVariantMap interpretation(const QString &path) const;
    Q_INVOKABLE bool isForcedOffline(const QString &path) const { return m_forcedOffline.contains(path); }
    Q_INVOKABLE void interpretFormat(const QStringList &paths, double pixelAspect, const QString &fieldOrder);
    Q_INVOKABLE void interpretAlpha(const QStringList &paths, const QString &mode);
    Q_INVOKABLE QString addOfflineFile(const QVariantMap &spec, int bin = 0);
    Q_INVOKABLE bool editOfflineFile(const QString &path, const QVariantMap &spec);
    Q_INVOKABLE QVariantMap offlineSpec(const QString &path) const;
    Q_INVOKABLE QVariantMap freeformPositions() const;
    Q_INVOKABLE void setFreeformPositions(const QVariantMap &positions);
    Q_INVOKABLE void clearFreeformPositions(const QStringList &keys);
    Q_INVOKABLE void alignFreeformToGrid(const QStringList &keys, double cellW, double cellH);
    Q_INVOKABLE void resetFreeformToGrid(const QStringList &keys, int columns, double cellW, double cellH);
    Q_INVOKABLE QVariant viewState(const QString &key) const { return m_viewState.value(key).toVariant(); }
    Q_INVOKABLE void setViewState(const QString &key, const QVariant &value);
    double freeformTileSize() const { return m_freeformTileSize; }
    int viewStateRevision() const { return m_viewStateRevision; }
    void setFreeformTileSize(double size);
    QJsonObject organization() const;
    void setOrganization(const QJsonObject &json, bool later = false);
    void beginBatch() { ++m_batch; }
    void endBatch();
    static QJsonObject remapOrganization(const QJsonObject &json, const QHash<QString, QString> &paths);
    void setGrowingRefresh(bool on, int seconds);
    Q_INVOKABLE int refreshGrowing();
    void refreshGrowingLater();
    Q_INVOKABLE bool reprobe(const QString &path);
    Q_INVOKABLE void reprobeLater(const QString &path);
    bool applyReprobe(const QString &path, const MediaInfo &info);
signals:
    void countChanged(); void pendingChanged(); void imported(const QStringList &paths); void edited();
    void message(const QString &text); void organizationChanged(); void viewStateChanged(const QString &key); void viewStateRevisionChanged();
    void logRevisionChanged(); void layeredImported(const QVariantMap &result); void revisionChanged(); void offlineChanged();
    void grown(const QString &path, qint64 durationUs); void sourceSettingsChanged(); void markersChanged(); void findFacesProgress();
    void facesFound(const QStringList &paths, int searched); void layeredFileImport(const QString &path, int bin);
private:
    struct Item {
        MediaInfo info;
        qint64 inUs = -1;
        qint64 outUs = -1;
        qint64 importedAt = 0;
        qint64 modifiedAt = 0;
        mutable size_t textsFor = 0; mutable QString durationText, videoText, audioText, codecText;
    };
    void add(const MediaInfo &info);
    int rowOf(const QString &path) const;
    void bump();
    struct Bin {
        int id = 0;
        QString name;
        int parent = 0;
    };
    QVector<Bin> m_bins;
    mutable QHash<int, int> m_binIndex;
    const Bin *findBin(int id) const;
    QHash<QString, int> m_binOf;
    QHash<QString, int> m_labelOf;
    int m_revision = 0;
    int m_batch = 0;
    bool m_bumpPending = false;
    struct Subclip { int id; QString name; QString path; qint64 inUs; qint64 outUs; };
    QVector<Subclip> m_subclips;
    QSet<QString> m_forcedOffline;
    QSet<QString> m_offlineSet;
    int m_offlineRevision = 0;
    void updateOffline(); void updateOfflineRows(int first, int last); void movePathState(const QString &from, const QString &to);
    QSet<QString> m_hidden;
    QHash<QString, int> m_colorOverrides;
    QHash<QString, QString> m_inputLuts;
    QHash<QString, QVariantList> m_markers;
    int m_markersRevision = 0;
    QHash<QString, int> m_audioFormats;
    QHash<QString, QVariantList> m_channelMaps;
    QHash<QString, QPair<double, bool>> m_masterSpeeds;
    QHash<QString, QPair<int, int>> m_interpreted;
    QHash<QString, double> m_aspects;
    QHash<QString, QString> m_fieldOrders;
    QHash<QString, QString> m_alphaModes;
    void clearInterpretations();
    QHash<QString, QPointF> m_freeform;
    double m_freeformTileSize = 150;
    QJsonObject m_viewState;
    int m_viewStateRevision = 0;
    mutable QSet<QString> m_logPending;
    QVariantMap placeLayered(const QString &source, const struct LayeredWrite &written, int bin);
    int m_logRevision = 0;
    void viewStateMoved(const QString &key);
    QHash<QString, QJsonObject> m_offlineFiles;
    static MediaInfo offlineInfo(const QString &path, const QJsonObject &spec);
    QJsonObject offlineFilesJson() const;
    void restoreOfflineFiles(const QJsonObject &json); void publishOffline();
    bool m_importFolders = true;
    bool m_importSequence = false;
    QString m_cardFolder;
    void importCard(const QString &root, int bin); void importCardClips(const QString &root, int bin, const QVector<cards::Clip> &clips);
    QHash<QString, QJsonObject> m_layered;
    static bool renderLayered(const QString &still, const QJsonObject &spec);
    QHash<QString, int> m_arrivingBin;
    struct FolderWalk {
        QString name;
        QStringList files;
        QVector<FolderWalk> subfolders;
    };
    static FolderWalk walkFolder(const QString &folder, int depth);
    void placeWalk(const FolderWalk &walk, int bin, QStringList *files);
    void importWalked(const QString &path, const FolderWalk &walk, int bin, bool asSequence); void startProbes(const QStringList &paths);
    QVector<Item> m_items;
    QVariantMap itemMap(int row) const;
    mutable QVariantList m_itemsCache; mutable int m_itemsCacheRev = -1; mutable int m_itemsCacheOfflineRev = -1; mutable int m_itemsCacheCount = -1;
    mutable QHash<QString, int> m_rowCache; mutable bool m_rowsIndexed = true;
    bool m_findingFaces = false;
    double m_findFacesDone = 0;
    std::shared_ptr<std::atomic<bool>> m_findFacesCancel;
    QSet<QString> m_inFlight;
    int m_pending = 0;
    int m_quietBins = 0;
    bool m_growBusy = false;
    int m_growTick = 0;
    QSet<QString> m_growCandidates;
    bool m_binsPending = false;
    QVector<MediaInfo> m_arrived;
    QTimer *m_arriveTimer = nullptr;
    void arrive(const MediaInfo &info); void flushArrived();
    double m_stillSeconds = 5;
    QTimer *m_growTimer = nullptr;
    QHash<QString, qint64> m_seenSize;
};

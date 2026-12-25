#pragma once

#include "mediainfo.h"

#include "cards.h"

#include <QAbstractListModel>
#include <functional>
#include <QJSValue>
#include <QJsonObject>
#include <QPointF>
#include <QSet>
#include <QTimer>

#include <atomic>
#include <memory>

// The Project panel's bin: every imported file with its probed details and
// the In and Out marks set on it in the Source monitor. Probing runs on the
// thread pool so a folder of footage doesn't freeze the window.
class MediaPool : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int pending READ pending NOTIFY pendingChanged)
    // Edit > Find Faces running, and how far along (0..1).
    Q_PROPERTY(bool findingFaces READ findingFaces NOTIFY findFacesProgress)
    Q_PROPERTY(double findFacesDone READ findFacesDone NOTIFY findFacesProgress)
    Q_PROPERTY(double stillSeconds MEMBER m_stillSeconds NOTIFY countChanged)
    // Importing a folder brings its media in as a bin of the same name,
    // with a bin for each folder inside, as Premiere does.
    Q_PROPERTY(bool importFolders MEMBER m_importFolders NOTIFY countChanged)
    // The Import dialog's Image Sequence option: a numbered still (or each
    // numbered run in an imported folder) comes in as one clip (imageseq.h).
    Q_PROPERTY(bool importImageSequence MEMBER m_importSequence NOTIFY countChanged)
    // Where clips from camera cards that need joining (P2) are written
    // before they import (cards.h); the media cache's "Card Clips" folder.
    Q_PROPERTY(QString cardFolder MEMBER m_cardFolder NOTIFY countChanged)
    // Bins as [{id, name, parent}], in creation order.
    Q_PROPERTY(QVariantList bins READ bins NOTIFY organizationChanged)
    // Subclips: a named stretch of a file, a project item of its own.
    Q_PROPERTY(QVariantList subclips READ subclips NOTIFY organizationChanged)
    // Bumps on any change to items, bins, placement or labels, so views
    // that build their own rows know to rebuild.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Bumps only when the set of offline items changes, for the timeline's
    // red Media Offline clips (isOffline()).
    Q_PROPERTY(int offlineRevision READ offlineRevision NOTIFY offlineChanged)
    // Tile width in the Project panel's Freeform view, saved with the project.
    Q_PROPERTY(double freeformTileSize READ freeformTileSize WRITE setFreeformTileSize NOTIFY viewStateRevisionChanged)
    // Bumped by setViewState and the freeform tile size, which no longer
    // say organizationChanged (that rebuilt every bin list and cell).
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

    // Used when opening a project: probes synchronously so the timeline can
    // be placed right after.
    // `probed`: the files' probes made already (on a worker, by
    // Project::openLater); otherwise they're made here.
    void load(const QStringList &paths, const QHash<QString, QPair<qint64, qint64>> &marks, const QList<MediaInfo> *probed = nullptr);
    // `probedOne` (when given) is called on a pool thread after each file.
    // `cancel`: stops remaining probes and interrupts active FFmpeg probes immediately.
    static QList<MediaInfo> probeAll(const QStringList &paths, const std::function<void()> &probedOne = {},
                                     const std::atomic<bool> *cancel = nullptr);
    // addNow with the probe on a worker; `done(ok)` on the GUI thread once
    // the row is in (a voice-over take, so the stop doesn't wait on it).
    void addLater(const QString &path, int bin, const std::function<void(bool)> &done);
    void clear();

    // `sequence`: -1 follows importImageSequence, 0 imports numbered stills
    // one by one, 1 as image sequences.
    Q_INVOKABLE void importFiles(const QVariantList &pathsOrUrls, int bin = 0, int sequence = -1);
    // The image sequence a numbered still belongs to, or "" (imageseq.h).
    Q_INVOKABLE static QString imageSequenceOf(const QString &file);
    // Import Layered File: a PSD's size and its pixel layers, bottom to top,
    // as {valid, error, width, height, depth, layers: [{index, name, folder,
    // visible, x, y, width, height, opacity}]}.
    Q_INVOKABLE static QVariantMap layeredFile(const QString &path);
    // Brings a PSD in the way the dialog chose. `mode` is "document" (Merge
    // All Layers: the file's flattened picture), "merged" (the chosen layers
    // as one still), "individual" (each chosen layer a still in a bin named
    // after the file) or "sequence" (the same bin, for a sequence stacking
    // them). Layer stills keep the document's size, the layer where it sits
    // and transparent around it. Returns {paths (bottom to top), bin, width,
    // height} or {error}.
    Q_INVOKABLE QVariantMap importLayered(const QString &path, const QString &mode, const QVariantList &layers, int bin = 0);
    // The same with the PSD read, merges and PNG writes on a worker;
    // layeredImported(result) with importLayered's map when it's in.
    Q_INVOKABLE bool importLayeredLater(const QString &path, const QString &mode, const QVariantList &layers, int bin = 0);
    Q_INVOKABLE void remove(const QString &path);
    // Probes and adds one file right away (recordings), into `bin`.
    Q_INVOKABLE bool addNow(const QString &path, int bin = 0);
    // Probes unknown files in `pathsOrUrls` in parallel off the GUI thread,
    // adds valid ones in one batch, and invokes `done(readyPaths)` on the GUI thread.
    Q_INVOKABLE void addBatchLater(const QVariantList &pathsOrUrls, int bin, const QJSValue &done);
    // addNow() with a probe already made (on a worker).
    bool addProbed(const MediaInfo &info, int bin = 0);
    Q_INVOKABLE QVariantMap get(const QString &path) const;
    // Everything a probe of the file says, imported or not (Properties).
    Q_INVOKABLE static QVariantMap probe(const QString &path);
    // A pooled file's longest keyframe gap in seconds (MediaInfo), 0 if unknown.
    Q_INVOKABLE double keyframeGap(const QString &path) const;
    // What a jump into the file costs to decode, roughly: keyframe gap (s) x
    // frame rate x megapixels (a phone's 8 s GOP at 1080p30 is ~500, a
    // small GIF clip ~10), and its length; for offering proxies.
    Q_INVOKABLE double seekCost(const QString &path) const;
    Q_INVOKABLE double durationSeconds(const QString &path) const;
    // Whether this file is more than a small machine (Settings::machineClass
    // "low") plays smoothly: H.265, AV1, 10-bit or larger than 1080p.
    Q_INVOKABLE bool heavyForMachine(const QString &path) const;
    Q_INVOKABLE void setMarks(const QString &path, qint64 inUs, qint64 outUs);
    // A file's In and Out (-1 for none) and its row (-1 when not in the
    // pool), without building get()'s map of every role.
    QPair<qint64, qint64> marksOf(const QString &path) const
    {
        const int row = rowOf(path);
        return row < 0 ? QPair<qint64, qint64>{-1, -1} : QPair<qint64, qint64>{m_items[row].inUs, m_items[row].outUs};
    }
    int rowOfPath(const QString &path) const { return rowOf(path); }
    // Markers on the media itself: the Source Monitor's, as Premiere's
    // master clip markers. Each {us, name, comment, color}, in time order.
    // A clip edited in from the media takes them as its clip markers.
    Q_INVOKABLE QVariantList markers(const QString &path) const { return m_markers.value(path); }
    Q_INVOKABLE bool addMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool removeMarker(const QString &path, qint64 us);
    Q_INVOKABLE bool clearMarkers(const QString &path);
    // The markers follow the project's read/write state, as master clip
    // markers do in Premiere: while the project is read-only (opened so,
    // locked by another editor, or its Project Read-Only lock) they can't be
    // added, removed or cleared. Opening a project still reads them.
    Q_PROPERTY(bool markersReadOnly READ markersReadOnly WRITE setMarkersReadOnly NOTIFY markersReadOnlyChanged)
    bool markersReadOnly() const { return m_markersReadOnly; }
    void setMarkersReadOnly(bool on)
    {
        if (on == m_markersReadOnly)
            return;
        m_markersReadOnly = on;
        emit markersReadOnlyChanged();
    }
    // Bumped on any marker change, for bindings.
    Q_PROPERTY(int markersRevision READ markersRevision NOTIFY markersChanged)
    int markersRevision() const { return m_markersRevision; }
    Q_INVOKABLE QStringList offlinePaths() const;
    Q_INVOKABLE bool isOffline(const QString &path) const { return m_offlineSet.contains(path); }
    int offlineRevision() const { return m_offlineRevision; }
    const QSet<QString> &offlineSet() const { return m_offlineSet; }
    // Replaces an item's file with another (Link Media), re-probing it.
    bool relink(const QString &from, const QString &to);
    // The file name patterns a folder import looks at (lower case).
    static const QStringList &mediaFilePatterns();
    // relink() with the new file already probed (off the interface thread).
    bool relinkProbed(const QString &from, const MediaInfo &info);
    Q_INVOKABLE static QString formatDuration(qint64 us, double fps);
    Q_INVOKABLE QVariantList items() const; // every item as get() returns it
    // Edit > Find Faces: looks through `paths` (all video and stills when
    // empty) for faces, a few frames each, in the background; facesFound
    // gives the ones with faces. False if a search is already running.
    Q_INVOKABLE bool findFaces(const QStringList &paths = {});
    Q_INVOKABLE void cancelFindFaces();
    // Preferences > Media > Camera RAW: per SDK {built, loaded, text}.
    Q_INVOKABLE QVariantMap rawSdkStatus() const;
    bool findingFaces() const { return m_findingFaces; }
    double findFacesDone() const { return m_findFacesDone; }

    // ---- Bins and labels ----
    // Items are keyed by media path, or "sequence:<id>" for sequences.
    QVariantList bins() const;
    int revision() const { return m_revision; }
    Q_INVOKABLE int newBin(const QString &name, int parent = 0);
    Q_INVOKABLE bool renameBin(int id, const QString &name);
    // Deleting a bin moves what's inside to its parent; nothing is lost.
    Q_INVOKABLE bool deleteBin(int id);
    Q_INVOKABLE bool moveToBin(const QStringList &keys, int bin);
    Q_INVOKABLE bool moveBin(int id, int parent);
    Q_INVOKABLE int binOf(const QString &key) const { return m_binOf.value(key, 0); }
    Q_INVOKABLE QString binName(int id) const;
    Q_INVOKABLE int binParent(int id) const;
    Q_INVOKABLE bool isInside(int bin, int ancestor) const;
    Q_INVOKABLE int labelOf(const QString &key) const { return m_labelOf.value(key, -1); }
    Q_INVOKABLE void setLabel(const QStringList &keys, int label);
    // Project panel Hide / View Hidden: hidden items stay in the project
    // but drop out of the bins until View Hidden is on.
    Q_INVOKABLE bool isHidden(const QString &key) const { return m_hidden.contains(key); }
    Q_INVOKABLE void setHidden(const QStringList &keys, bool hidden);
    Q_INVOKABLE int hiddenCount() const { return int(m_hidden.size()); }
    // Source Settings: the color space a file is taken to be (-1 detect,
    // 0 Rec. 709, 3.. a camera log), and what detection finds.
    Q_INVOKABLE void setColorOverride(const QStringList &paths, int transfer);
    Q_INVOKABLE int colorOverride(const QString &path) const { return m_colorOverrides.value(path, -1); }
    // Color Management > Source Clip > Input LUT: a .cube each use of the
    // file goes through first ("" for none).
    Q_INVOKABLE void setInputLut(const QStringList &paths, const QString &lut);
    Q_INVOKABLE QString inputLut(const QString &path) const { return m_inputLuts.value(path); }
    // Modify > Audio Channels: how the media's audio goes into a sequence,
    // over the Default Audio Tracks preference. -1 follows the preference,
    // 0 keeps it one clip, 1 is a mono clip per channel, 2 stereo pairs,
    // 3 mono played as stereo.
    Q_INVOKABLE void setAudioFormat(const QStringList &paths, int format);
    Q_INVOKABLE int audioFormat(const QString &path) const { return m_audioFormats.value(path, -1); }
    // #105: Custom source audio channel maps [{kind: "stereo"|"mono", left: int, right: int}] per file.
    Q_INVOKABLE QVariantList audioChannelMap(const QString &path) const { return m_channelMaps.value(path); }
    Q_INVOKABLE QVariantMap setAudioChannelMap(const QStringList &paths, const QVariantList &map);
    // Speed/Duration on master clips: the speed (1 normal) and direction new
    // instances of the media get when placed; ones already placed keep theirs.
    Q_INVOKABLE void setMasterSpeed(const QStringList &paths, double speed, bool reverse);
    Q_INVOKABLE double masterSpeed(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).first; }
    Q_INVOKABLE bool masterReverse(const QString &path) const { return m_masterSpeeds.value(path, {1.0, false}).second; }
    Q_INVOKABLE int detectedLog(const QString &path) const;
    // Bumped when a detectedLog() asked on a worker comes in.
    Q_PROPERTY(int logRevision READ logRevision NOTIFY logRevisionChanged)
    int logRevision() const { return m_logRevision; }
    Q_INVOKABLE QString logName(int transfer) const;
    // Every Color Space Override choice in menu order (0 is Rec. 709).
    Q_INVOKABLE QVariantList colorSpaceChoices() const;
    QVariantList subclips() const; // [{key, id, name, path, inUs, outUs}]
    // bins and subclips as calls, for views that rebuild on `revision`
    // (every organization change bumps it too): read as properties they
    // made a second dependency, and each change rebuilt those views twice.
    Q_INVOKABLE QVariantList binList() const { return bins(); }
    Q_INVOKABLE QVariantList subclipList() const { return subclips(); }
    Q_INVOKABLE QString makeSubclip(const QString &path, const QString &name, qint64 inUs, qint64 outUs, int bin = 0);
    Q_INVOKABLE bool removeSubclip(const QString &key);
    Q_INVOKABLE bool renameSubclip(const QString &key, const QString &name);
    // Clip > Edit Subclip: new start and end inside the file.
    Q_INVOKABLE bool setSubclipRange(const QString &key, qint64 inUs, qint64 outUs);
    // Subclips of `from` now cut from `to` (Consolidate Duplicates).
    int repointSubclips(const QString &from, const QString &to);
    // Make Offline: the file is left alone but the project stops using it
    // until it's linked again.
    Q_INVOKABLE void makeOffline(const QStringList &paths);
    // Interpret Footage: num 0 goes back to the file's own rate.
    Q_INVOKABLE void interpret(const QStringList &paths, int num, int den);
    Q_INVOKABLE QVariantMap interpretation(const QString &path) const; // {num, den, nativeNum, nativeDen}
    Q_INVOKABLE bool isForcedOffline(const QString &path) const { return m_forcedOffline.contains(path); }
    // Interpret Footage > Pixel Aspect Ratio (0 uses the file's) and Field
    // Order ("" uses the file's; "none", "upper" or "lower" otherwise).
    Q_INVOKABLE void interpretFormat(const QStringList &paths, double pixelAspect, const QString &fieldOrder);
    // Interpret Footage > Alpha Channel ("", "ignore", "invert", "premultiplied").
    Q_INVOKABLE void interpretAlpha(const QStringList &paths, const QString &mode);
    // New > Offline File: a placeholder for media I don't have yet, with the
    // format and length I give it ({name, folder, width, height, fpsNum, fpsDen,
    // durationUs, hasVideo, hasAudio, sampleRate, channels}). It stays
    // offline until Link Media finds the real file; returns its path.
    Q_INVOKABLE QString addOfflineFile(const QVariantMap &spec, int bin = 0);
    // Edit Offline: new settings for an offline item (an Offline File, or
    // media that went missing), and what they are now.
    Q_INVOKABLE bool editOfflineFile(const QString &path, const QVariantMap &spec);
    Q_INVOKABLE QVariantMap offlineSpec(const QString &path) const;

    // ---- Freeform view ----
    // Where each item sits on a bin's freeform canvas, in tile widths, so a
    // bigger tile size spreads the layout out instead of piling tiles up.
    Q_INVOKABLE QVariantMap freeformPositions() const;
    Q_INVOKABLE void setFreeformPositions(const QVariantMap &positions); // key -> {x, y}
    Q_INVOKABLE void clearFreeformPositions(const QStringList &keys);
    // Align to Grid: each item to the nearest free cell of a cellW x cellH grid.
    Q_INVOKABLE void alignFreeformToGrid(const QStringList &keys, double cellW, double cellH);
    // Reset to Grid: the items in order, `columns` to a row.
    Q_INVOKABLE void resetFreeformToGrid(const QStringList &keys, int columns, double cellW, double cellH);
    // View state that belongs to the project rather than to me, such as the
    // Program Monitor's guides per sequence ("guides:<id>"). Saved with the
    // organization; any JSON value.
    Q_INVOKABLE QVariant viewState(const QString &key) const { return m_viewState.value(key).toVariant(); }
    Q_INVOKABLE void setViewState(const QString &key, const QVariant &value);
    double freeformTileSize() const { return m_freeformTileSize; }
    int viewStateRevision() const { return m_viewStateRevision; }
    void setFreeformTileSize(double size);
    QJsonObject organization() const;
    // `later`: the files it re-probes (interpreted ones) and the PSD layer
    // stills it makes again go to workers (Project::openLater).
    void setOrganization(const QJsonObject &json, bool later = false);
    // Between these, `revision` still counts every change but says
    // revisionChanged once, at the end: opening a project (clear, load,
    // organization) rebuilt every view of the pool three times.
    void beginBatch() { ++m_batch; }
    void endBatch();
    // Rewrites keys after files move (Link Media, Project Manager).
    static QJsonObject remapOrganization(const QJsonObject &json, const QHash<QString, QString> &paths);
    // Growing files (Preferences > Media): files still being written are
    // probed again every `seconds` while their size changes. refreshGrowing
    // does one pass and returns how many grew.
    void setGrowingRefresh(bool on, int seconds);
    Q_INVOKABLE int refreshGrowing();
    // The same pass with the disk asked on an I/O thread: what the timer runs.
    void refreshGrowingLater();
    // A file changed on disk (an audio editor saved it): read it again.
    Q_INVOKABLE bool reprobe(const QString &path);
    // The same with the probe on a worker; the row updates when it's in.
    Q_INVOKABLE void reprobeLater(const QString &path);
    bool applyReprobe(const QString &path, const MediaInfo &info);

signals:
    void countChanged();
    void pendingChanged();
    void imported(const QStringList &paths);
    void edited(); // anything a save should keep
    void message(const QString &text);
    void organizationChanged();
    // `key` is the view state's key ("freeformTileSize" for the tile
    // size, "" when all of it came in at once with a project).
    void viewStateChanged(const QString &key);
    void viewStateRevisionChanged();
    void logRevisionChanged();
    void layeredImported(const QVariantMap &result);
    void revisionChanged();
    void offlineChanged();
    void grown(const QString &path, qint64 durationUs);
    void sourceSettingsChanged(); // pictures need decoding again
    void markersChanged();
    void markersReadOnlyChanged();
    void findFacesProgress();
    void facesFound(const QStringList &paths, int searched);
    // A PSD with layers was imported: the Import Layered File dialog asks
    // how to bring it in and calls importLayered.
    void layeredFileImport(const QString &path, int bin);

private:
    struct Item {
        MediaInfo info;
        qint64 inUs = -1;
        qint64 outUs = -1;
        // #84: timestamps for Date Imported / Date Modified sorting.
        qint64 importedAt = 0;
        qint64 modifiedAt = 0;
        // The display strings, made once per change of what they show
        // (they were rebuilt with arg() chains on every data() read).
        mutable size_t textsFor = 0;
        mutable QString durationText, videoText, audioText, codecText;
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
    mutable QHash<int, int> m_binIndex; // findBin(): id -> row, checked on use
    const Bin *findBin(int id) const;
    QHash<QString, int> m_binOf;
    QHash<QString, int> m_labelOf;
    int m_revision = 0;
    int m_batch = 0;            // beginBatch() depth
    bool m_bumpPending = false; // a bump() inside the batch, not said yet
    struct Subclip { int id; QString name; QString path; qint64 inUs; qint64 outUs; };
    QVector<Subclip> m_subclips;
    QSet<QString> m_forcedOffline;
    QSet<QString> m_offlineSet;
    int m_offlineRevision = 0;
    void updateOffline();
    void updateOfflineRows(int first, int last);
    void movePathState(const QString &from, const QString &to);
    QSet<QString> m_hidden;
    QHash<QString, int> m_colorOverrides;
    QHash<QString, QString> m_inputLuts;
    QHash<QString, QVariantList> m_markers;
    int m_markersRevision = 0;
    bool m_markersReadOnly = false;
    QHash<QString, int> m_audioFormats;
    QHash<QString, QVariantList> m_channelMaps;
    QHash<QString, QPair<double, bool>> m_masterSpeeds;
    QHash<QString, QPair<int, int>> m_interpreted;
    QHash<QString, double> m_aspects;      // Interpret Footage pixel aspect
    QHash<QString, QString> m_fieldOrders; // Interpret Footage field order
    QHash<QString, QString> m_alphaModes;  // Interpret Footage alpha channel
    void clearInterpretations();
    QHash<QString, QPointF> m_freeform;
    double m_freeformTileSize = 150;
    QJsonObject m_viewState;
    // Unknown keys inside "organization" from newer versions, preserved on save.
    QJsonObject m_unknownOrganization;
    int m_viewStateRevision = 0;
    mutable QSet<QString> m_logPending; // detectedLog() reads on a worker
    QVariantMap placeLayered(const QString &source, const struct LayeredWrite &written, int bin);
    int m_logRevision = 0;
    void viewStateMoved(const QString &key);
    QHash<QString, QJsonObject> m_offlineFiles; // New > Offline File: path -> spec
    static MediaInfo offlineInfo(const QString &path, const QJsonObject &spec);
    QJsonObject offlineFilesJson() const;
    void restoreOfflineFiles(const QJsonObject &json);
    void publishOffline();
    bool m_importFolders = true;
    bool m_importSequence = false;
    QString m_cardFolder;
    // A camera card: scanned on a worker; self-contained clips then
    // import as they are, the rest are joined on a worker first.
    void importCard(const QString &root, int bin);
    void importCardClips(const QString &root, int bin, const QVector<cards::Clip> &clips);
    // Stills made from PSD layers, which their PSD can make again when the
    // cache is cleared or the PSD changes: still path -> {psd, layers: [{index, name}]}.
    QHash<QString, QJsonObject> m_layered;
    static bool renderLayered(const QString &still, const QJsonObject &spec);
    QHash<QString, int> m_arrivingBin; // files on their way in, and the bin they go to
    QHash<quint64, QJSValue> m_batchCallbacks; // GUI-thread-only callbacks for addBatchLater
    quint64 m_nextBatchId = 1;
    // A folder's media files and subfolders, as walked on a worker.
    struct FolderWalk {
        QString name;
        QStringList files;
        QVector<FolderWalk> subfolders;
    };
    static FolderWalk walkFolder(const QString &folder, int depth);
    // On the GUI thread: bins for the walk's folders, its files headed for them.
    void placeWalk(const FolderWalk &walk, int bin, QStringList *files);
    void importWalked(const QString &path, const FolderWalk &walk, int bin, bool asSequence);
    void startProbes(const QStringList &paths);
    QVector<Item> m_items;
    QVariantMap itemMap(int row) const;
    mutable QVariantList m_itemsCache;
    mutable int m_itemsCacheRev = -1;
    mutable int m_itemsCacheOfflineRev = -1;
    mutable int m_itemsCacheCount = -1;
    mutable QHash<QString, int> m_rowCache; // path -> row of every item, verified on use (rowOf)
    mutable bool m_rowsIndexed = true;      // m_rowCache holds every row
    bool m_findingFaces = false;
    double m_findFacesDone = 0;
    std::shared_ptr<std::atomic<bool>> m_findFacesCancel;
    QSet<QString> m_inFlight;
    int m_pending = 0;
    int m_quietBins = 0;
    bool m_growBusy = false;          // a refreshGrowingLater pass is out
    int m_growTick = 0;               // refreshGrowing's ticks
    QSet<QString> m_growCandidates;   // files written lately, looked at every tick       // newBin holds its signals while above 0
    bool m_binsPending = false; // ...and one is owed
    // Probed files waiting to be added together (arrive, flushArrived).
    QVector<MediaInfo> m_arrived;
    QTimer *m_arriveTimer = nullptr;
    void arrive(const MediaInfo &info);
    void flushArrived();
    double m_stillSeconds = 5;
    QTimer *m_growTimer = nullptr;
    QHash<QString, qint64> m_seenSize; // file sizes at the last growing-files pass
};

#pragma once
#include "timelinestate.h"
#include "sequenceindex.h"
#include "objectmask.h"
#include <QAbstractListModel>
#include <QColor>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QImage>
#include <QTransform>
#include <QUndoStack>
#include <atomic>
#include <functional>
#include <memory>
class MediaPool;
class Compositor;
struct SequenceEntry {
    int id = 0;
    QString name;
    TimelineState state;
    bool operator==(const SequenceEntry &) const = default;
};
struct EditPrefs {
    bool restoreOpen = true;
    bool mismatchWarning = true;
    bool autoTracks = true;
    bool monoAsStereo = false;
    bool stereoAsMono = false;
    bool surroundAsMono = false;
    bool multiAsMono = false;
    bool multiAsStereo = false;
    bool setToFrame = false;
};
struct RemixCut;
class Timeline : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(double fps READ fps NOTIFY formatChanged)
    Q_PROPERTY(QString displayFormat READ displayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(QString audioDisplayFormat READ audioDisplayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY formatChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY formatChanged)
    Q_PROPERTY(int styleClipId READ styleClipId CONSTANT)
    Q_PROPERTY(QString formatText READ formatText NOTIFY formatChanged)
    Q_PROPERTY(qint64 duration READ shownDuration NOTIFY durationChanged)
    Q_PROPERTY(bool duplicateMarkers READ duplicateMarkers WRITE setDuplicateMarkers NOTIFY duplicateMarkersChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QVariantList captions READ captions NOTIFY captionsChanged)
    Q_PROPERTY(bool showCaptions READ showCaptions WRITE setShowCaptions NOTIFY showCaptionsChanged)
    Q_PROPERTY(bool maskTracking READ maskTracking NOTIFY maskTrackingChanged)
    Q_PROPERTY(bool readOnly MEMBER m_readOnly NOTIFY readOnlyChanged)
    Q_PROPERTY(double maskTrackProgress READ maskTrackProgress NOTIFY maskTrackingChanged)
    Q_PROPERTY(qint64 maskTrackFrame READ maskTrackFrame NOTIFY maskTrackingChanged)
    Q_PROPERTY(qint64 inPoint READ inPoint NOTIFY inOutChanged)
    Q_PROPERTY(qint64 outPoint READ outPoint NOTIFY inOutChanged)
    Q_PROPERTY(double masterVolume READ masterVolume NOTIFY masterVolumeChanged)
    Q_PROPERTY(QVariantList selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    Q_PROPERTY(int firstSelectedVideo READ firstSelectedVideo NOTIFY selectionChanged)
    Q_PROPERTY(int firstSelectedAudio READ firstSelectedAudio NOTIFY selectionChanged)
    Q_PROPERTY(int singleSelectedTitle READ singleSelectedTitle NOTIFY selectionChanged)
    Q_PROPERTY(int videoTarget READ videoTarget NOTIFY targetsChanged)
    Q_PROPERTY(bool videoTargeted READ videoTargeted NOTIFY targetsChanged)
    Q_PROPERTY(bool audioTargeted READ audioTargeted NOTIFY targetsChanged)
    Q_PROPERTY(int audioTarget READ audioTarget NOTIFY targetsChanged)
    Q_PROPERTY(QVariantList targetedTracks READ targetedTracksVariant NOTIFY targetsChanged)
    Q_PROPERTY(bool linkedSelection READ linkedSelection WRITE setLinkedSelection NOTIFY linkedSelectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY historyChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY historyChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    Q_PROPERTY(QVariantList historyEntries READ historyEntries NOTIFY historyChanged)
    Q_PROPERTY(int historyIndex READ historyIndex NOTIFY historyChanged)
    Q_PROPERTY(QVariantList sequences READ sequences NOTIFY sequencesChanged)
    Q_PROPERTY(QVariantList openSequences READ openSequences NOTIFY sequencesChanged)
    Q_PROPERTY(int activeSequence READ activeSequence NOTIFY sequencesChanged)
    Q_PROPERTY(QString activeName READ activeName NOTIFY sequencesChanged)
    Q_PROPERTY(QAbstractItemModel *visibleClips READ visibleClips CONSTANT)
public:
    bool duplicateMarkers() const { return m_duplicateMarkers; }
    void setDuplicateMarkers(bool on);
    enum Role {
        IdRole = Qt::UserRole + 1, NameRole, PathRole, KindRole, TrackRole, RowRole, StartRole, DurationRole, InRole,
        VideoRole, LinkRole, SelectedRole, SourceUsRole, InUsRole, PrevRole, NextRole, TransInRole, TransOutRole,
        TransInTypeRole, TransOutTypeRole, SpeedRole, ReverseRole, LabelRole, EnabledRole, EffectCountRole,
        VolumeRole, KeyframedRole, SequenceIdRole, BandRole, ThroughRole, SyncOffsetRole, DuplicatesRole,
        ClipMarkersRole, SourceNameRole, LayoutRole, ChannelModeRole, SoundTypeRole, FxStateRole, HoldRole, InViewRole, TransInLeadRole, TransOutLeadRole, TransInEaseRole, TransOutEaseRole, ShortfallInRole, ShortfallOutRole,
        OfflineRole,
        GapBeforeRole, GapAfterRole
    };
    explicit Timeline(MediaPool *pool = nullptr, QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE void setViewRange(double from, double to, double minFrames, double wideFrames = 0);
    Q_INVOKABLE void setRowsShown(const QString &rowsShown);
    Q_INVOKABLE void setPinnedClips(const QVariantList &ids, int trimLink = 0);
    Q_INVOKABLE void trimVisiblePool();
    QAbstractItemModel *visibleClips() const;
    struct ViewRange {
        double from = -1e18, to = 1e18, minFrames = 0, wideFrames = 0;
        bool contains(const Clip &clip) const {
            return clip.duration >= wideFrames && clip.start + std::max<double>(clip.duration, minFrames) >= from
                   && clip.start <= to;
        }
    };
    const TimelineState &state() const { return m_state; }
    quint64 revision() const { return m_revision; }
    bool hasSequence(int id) const { return entryIndex(id) >= 0; }
    void keepLockedClips(TimelineState &next) const; void patchHistory(const std::function<void(TimelineState &)> &fix); SequenceSet scene() const;
    struct ObjectGeometry {
        QPointF center, anchor;
        QSizeF size;
        double rotation = 0;
        QSize frame;
    };
    static bool objectPicture(SequenceSet set, int id, qint64 frame, int side, QImage *picture, ObjectGeometry *geometry);
    static QVariantMap objectMaskValues(const objectmask::Selection &selection, const ObjectGeometry &geometry, int maxPoints, QString *problem);
    QVariantMap applyObjectMask(int id, qint64 frame, QVariantMap values);
    Q_INVOKABLE QVariantMap pixelBlurStatus(int id) const;
    Q_INVOKABLE bool renderPixelBlur(int id);
    QVector<SequenceEntry> library() const;
    int activeSequence() const { return m_active; }
    QString activeName() const;
    QList<int> openIds() const { return m_open; }
    void reset(const QVector<SequenceEntry> &sequences, int active, const QList<int> &open = {}); void reset(const TimelineState &state);
    QUndoStack *undoStack() { return &m_undo; }
    void applyState(int sequenceId, const TimelineState &state, bool keepView = true);
    void applyLibrary(const QVector<SequenceEntry> &sequences, int active);
    bool editWith(const QString &label, const std::function<void(TimelineState &)> &apply, const QString &mergeKey = {});
    MediaPool *pool() const { return m_pool; }
    const TimelineState *sequenceState(int id) const;
    bool editAllWith(const QString &label, const std::function<void(QVector<SequenceEntry> &)> &apply);
    bool editMasterEffects(const QString &label, const std::function<bool(QVector<Effect> &)> &change, const QString &path, const QString &mergeKey = {});
    double fps() const { return m_state.fps(); }
    void touch() { emit stateChanged(); }
    int frameWidth() const { return m_state.width; }
    int frameHeight() const { return m_state.height; }
    QString formatText() const;
    qint64 duration() const { return m_state.duration(); }
    qint64 shownDuration() const {
        if (m_durationRevision != m_revision) { m_shownDuration = m_state.duration(); m_durationRevision = m_revision; }
        return m_shownDuration;
    }
    QVariantList tracks() const;
    QVariantList markers() const;
    Q_INVOKABLE QVariantList clipSummaries() const;
    Q_INVOKABLE QVariantMap searchClips(const QString &needle, const QString &kind, int limit) const;
    Q_INVOKABLE QVariantMap sequenceIndex(const QVariantMap &query) const;
    QVector<seqindex::Row> indexRows(int flashFrames) const;
    Q_INVOKABLE bool exportSequenceIndex(const QString &path, const QVariantMap &query, const QStringList &columns, const QStringList &headers) const;
    QVariantList captions() const;
    bool showCaptions() const { return m_state.showCaptions; }
    void setShowCaptions(bool on);
    Q_INVOKABLE int addCaption(qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool setCaption(int id, qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool removeCaption(int id);
    Q_INVOKABLE int importSrt(const QString &path, qint64 at = -1);
    static std::function<QString(const QString &)> &captionSource();
    static std::function<QString(const QString &)> &captionKindSource();
    Q_INVOKABLE int addClipCaptions(int id, const QString &srt, const QString &kind = QString());
    Q_INVOKABLE bool exportSrt(const QString &path) const;
    Q_INVOKABLE int splitCaption(int id, qint64 frame);
    Q_INVOKABLE int mergeCaptions(const QVariantList &ids);
    Q_INVOKABLE int shiftCaptions(const QVariantList &ids, qint64 frames);
    Q_INVOKABLE int replaceInCaptions(const QString &find, const QString &replace, bool caseSensitive = false, bool wholeWord = false, const QVariantList &ids = {});
    Q_INVOKABLE int countInCaptions(const QString &find, bool caseSensitive = false, bool wholeWord = false) const;
    Q_INVOKABLE QVariantList graphicTexts() const;
    Q_INVOKABLE int countInGraphics(const QString &find, bool caseSensitive = false, bool wholeWord = false) const;
    Q_INVOKABLE int replaceInGraphics(const QString &find, const QString &replace, bool caseSensitive = false, bool wholeWord = false);
    Q_INVOKABLE bool exportCaptionsText(const QString &path, const QString &format, bool timecodes = false) const;
    QString captionsText(const QString &format, bool timecodes = false) const;
    Q_INVOKABLE bool exportInterchange(const QString &kind, const QString &path) const;
    Q_INVOKABLE int importInterchange(const QString &path);
    qint64 inPoint() const { return m_state.inPoint; }
    qint64 outPoint() const { return m_state.outPoint; }
    double masterVolume() const { return m_state.masterVolume; }
    Q_INVOKABLE double masterVolumeAt(qint64 frame) const { return m_state.masterAt(double(frame)); }
    Q_INVOKABLE QString masterAutomation() const { return m_state.masterAutomation; }
    Q_INVOKABLE QVariantList masterAutomationKeys() const;
    int selectionCount() const { return int(m_selection.size()); }
    int firstSelectedVideo() const;
    int firstSelectedAudio() const;
    int singleSelectedTitle() const;
    QVariantList selection() const;
    int videoTarget() const { return m_videoTarget; }
    bool videoTargeted() const { return m_videoTargeted; }
    bool audioTargeted() const { return m_audioTargeted; }
    Q_INVOKABLE void setTargeted(bool video, bool on);
    int targetOf(bool video) const;
    QList<int> targetedTracks() const;
    QVariantList targetedTracksVariant() const;
    Q_INVOKABLE bool isTrackTargeted(int track) const;
    Q_INVOKABLE void setTrackTargeted(int track, bool on);
    int audioTarget() const { return m_audioTarget; }
    bool linkedSelection() const { return m_linkedSelection; }
    void setLinkedSelection(bool on);
    bool canUndo() const { return m_undo.canUndo(); }
    bool canRedo() const { return m_undo.canRedo(); }
    QString undoText() const { return m_undo.undoText(); }
    QString redoText() const { return m_undo.redoText(); }
    QStringList history() const;
    QVariantList historyEntries() const;
    int historyIndex() const { return m_undo.index(); }
    QVariantList sequences() const;
    QVariantList openSequences() const;
    Q_INVOKABLE int newSequence(const QString &name, int width, int height, int fpsNum, int fpsDen, int videoTracks = 3, int audioTracks = 3);
    Q_INVOKABLE void openSequence(int id);
    Q_INVOKABLE void closeSequence(int id);
    Q_INVOKABLE void moveOpenSequence(int from, int to);
    Q_INVOKABLE bool renameSequence(int id, const QString &name);
    Q_INVOKABLE bool deleteSequence(int id);
    Q_INVOKABLE int duplicateSequence(int id);
    QHash<int, int> addSequences(const QVector<SequenceEntry> &entries, const QString &undoText);
    Q_INVOKABLE bool setSequenceFormat(int width, int height, int fpsNum, int fpsDen);
    Q_PROPERTY(QVariantMap sequenceSettings READ sequenceSettings NOTIFY formatChanged)
    QVariantMap sequenceSettings() const { return m_state.settings.toMap(); }
    Q_INVOKABLE bool applySequenceDialog(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings,
                                         bool scaleMotion, bool dropFrame, const QString &name);
    Q_INVOKABLE bool applySequenceSettings(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings, bool scaleMotion = false);
    Q_INVOKABLE int newSequenceFrom(const QVariantMap &spec);
    Q_INVOKABLE int nestSelection();
    Q_INVOKABLE int makeSubsequence();
    Q_INVOKABLE int sequenceFromRanges(const QVariantList &ranges, const QString &name = QString());
    Q_INVOKABLE int copySequenceRanges(const QVariantList &ranges);
    Q_INVOKABLE bool pasteSequenceRanges(qint64 frame);
    Q_PROPERTY(bool hasRangeClipboard READ hasRangeClipboard NOTIFY rangeClipboardChanged)
    bool hasRangeClipboard() const { return !m_rangeClipboard.isEmpty(); }
    Q_INVOKABLE bool addFrameHold(qint64 frame);
    Q_INVOKABLE bool insertFrameHold(qint64 frame, qint64 frames = -1);
    Q_INVOKABLE bool setToFrameSize(const QVariantList &ids);
    Q_INVOKABLE bool fitToFrame(const QVariantList &ids, bool fill);
    Q_INVOKABLE bool setClipColor(const QVariantList &ids, const QVariantMap &values, bool allInstances);
    Q_INVOKABLE bool setFrameHold(const QVariantList &ids, const QVariantList &holds, bool holdFilters);
    Q_INVOKABLE qint64 reverseMatchFrame(const QString &path, qint64 sourceFrame) const;
    bool remapMedia(const QHash<QString, QString> &moves, bool undoable);
    static bool lacksChannels(const Clip &clip, int channels);
    Q_INVOKABLE int orphanedAudioClips(const QString &path, int channels) const;
    bool remapMediaChannels(const QString &from, const QString &to, int channels, const QString &orphans);
    void updateSourceLength(const QString &path, qint64 durationUs);
    Q_INVOKABLE QVariantMap sequenceInfo(int id) const;
    Q_INVOKABLE QVariantList placeMedia(const QString &path, qint64 frame, int track = -1, bool insert = false,
                                        qint64 inUs = -1, qint64 outUs = -1, qint64 fitLength = 0, int streams = 0);
    Q_INVOKABLE QVariantList placePunchIn(const QString &path, int track, qint64 takeFrame, qint64 in, qint64 out, double takeSeconds = -1);
    Q_INVOKABLE QVariantList dropEdit(const QString &zone, const QString &path, qint64 frame, qint64 inUs = -1, qint64 outUs = -1, int streams = 0);
    Q_PROPERTY(bool nestSequences MEMBER m_nestSequences NOTIFY nestSequencesChanged)
    Q_INVOKABLE int addTitle(qint64 frame, const QString &text, qint64 frames = -1);
    Q_INVOKABLE QVariantList addSynthetic(const QString &kind, qint64 frame, qint64 frames, const QVariantMap &item = {});
    Q_INVOKABLE bool setItemSettings(int id, const QVariantMap &item);
    Q_INVOKABLE bool slideClip(int id, qint64 delta);
    Q_INVOKABLE bool rateStretch(int id, bool head, qint64 delta);
    Q_INVOKABLE bool setAudioLevel(const QVariantList &ids, double db, bool relative);
    Q_INVOKABLE double peakDb(int id) const;
    Q_INVOKABLE int measurePeakLater(const QVariantList &ids, const QStringList &paths);
    Q_INVOKABLE void beginGesture();
    Q_INVOKABLE void endGesture();
    bool inGesture() const { return m_gesture != 0; }
    Q_INVOKABLE bool setMasterAudioGain(const QStringList &paths, double db, bool relative);
    Q_INVOKABLE double masterAudioGain(const QString &path) const;
    Q_INVOKABLE double mediaPeakDb(const QString &path) const;
    Q_INVOKABLE bool moveClips(const QVariantList &ids, qint64 frames, int rows, bool mirror = false);
    Q_INVOKABLE bool duplicateClips(const QVariantList &ids, qint64 frames, int rows);
    Q_INVOKABLE bool insertMoveClips(const QVariantList &ids, qint64 frames, int rows, bool copy);
    Q_INVOKABLE bool rearrangeClips(const QVariantList &ids, qint64 frames, int rows);
    Q_INVOKABLE bool nudgeSelection(qint64 frames);
    Q_INVOKABLE bool trimClip(int id, bool head, qint64 delta, bool ripple = false, bool alone = false);
    Q_INVOKABLE QVariantMap rollLimits(int id, bool head) const;
    Q_INVOKABLE QVariantMap rippleFollowers(int id, bool head) const;
    Q_INVOKABLE bool trimAudioToSample(int id, bool head, double sourceSec);
    Q_INVOKABLE QVariantList clipAudioEdges(int id) const {
        const Clip *clip = m_state.find(id);
        if (!clip) return {};
        const auto [head, tail] = clip->audioEdges(m_state.fps());
        return {head, tail};
    }
    Q_INVOKABLE bool rollEdit(int id, bool head, qint64 delta);
    Q_INVOKABLE bool rollTransitionCut(int id, bool head, qint64 delta);
    Q_INVOKABLE QVariantMap editPointAt(qint64 frame, int track = -1) const;
    Q_INVOKABLE bool trimEdit(int outgoing, int incoming, const QString &mode, qint64 delta);
    Q_INVOKABLE bool canTrimEdit(int outgoing, int incoming, const QString &mode, qint64 delta) const;
    Q_INVOKABLE bool slipClips(const QVariantList &ids, qint64 delta);
    Q_INVOKABLE bool moveIntoSync(int id);
    Q_INVOKABLE bool rotateClips(const QVariantList &ids, double degrees);
    Q_INVOKABLE bool kenBurns(const QVariantList &ids, const QString &style);
    Q_INVOKABLE bool flipClips(const QVariantList &ids, bool horizontal);
    Q_INVOKABLE bool slipIntoSync(int id);
    Q_INVOKABLE bool splitClip(int id, qint64 frame);
    Q_INVOKABLE bool splitClipOnly(int id, qint64 frame);
    Q_INVOKABLE bool splitAt(qint64 frame, bool allTracks = false);
    Q_INVOKABLE bool deleteSelection(bool ripple);
    Q_INVOKABLE bool rippleDeleteGap(int track, qint64 frame);
    Q_INVOKABLE QVariantMap gapAt(int track, qint64 frame) const;
    Q_INVOKABLE bool liftInOut(bool extract);
    Q_INVOKABLE bool addTransition(qint64 frame, bool video, bool audio, const QString &type = {}, qint64 frames = -1, bool useSelection = true);
    Q_INVOKABLE bool applyTransitionToClip(int id, qint64 frame, const QString &type, qint64 frames = -1);
    Q_INVOKABLE bool removeTransitions();
    Q_INVOKABLE bool setClipTransition(int id, bool head, qint64 frames, const QString &type);
    Q_INVOKABLE bool setClipFades(const QVariantList &ids, bool head, qint64 frames, const QString &type);
    Q_INVOKABLE bool setClipTransitionSetting(int id, bool head, const QString &key, const QVariant &value);
    Q_INVOKABLE bool setClipTransitionCenter(int id, bool head, double x, double y);
    Q_INVOKABLE QVariantList transitionSettings(const QString &type) const;
    Q_INVOKABLE QVariantList transitionCurve(const QString &type, double easeIn, double easeOut, int points) const;
    Q_INVOKABLE bool transitionEases(const QString &type) const;
    Q_INVOKABLE double transitionEaseDefault(const QString &type) const;
    Q_INVOKABLE qint64 transitionLead(int id, bool head) const;
    Q_INVOKABLE QVariantMap transitionHandles(int id, bool head) const;
    Q_INVOKABLE QVariantMap transitionShortfall(int id, bool head) const;
    Q_INVOKABLE QString transitionPreview(int id, bool head, double at, bool actual, const QString &type = {}, int alignment = -1) const;
    Q_INVOKABLE QString transitionPreviewUrl(int id, bool head, double at, bool actual, const QString &type = {}, int alignment = -1) const;
    Q_INVOKABLE void requestTransitionPreview(int id, bool head, double at);
    Q_INVOKABLE QString effectPreview(const QString &type, bool transition, int clipId, qint64 frame, double at) const;
    Q_INVOKABLE QString effectPreviewUrl(const QString &type, bool transition, int clipId, qint64 frame, double at) const;
    static QImage renderEffectPreviewJob(const QString &token);
    static QImage clipEffectPreview(SequenceSet set, const QString &type, bool transition, int clipId, qint64 frame, double at, QSize size);
    static QImage builtInPreview(const QString &type, bool transition, double at, QSize size);
    Q_INVOKABLE bool setSpeed(const QVariantList &ids, double speed, bool reverse, bool ripple);
    Q_INVOKABLE bool setClipPitch(const QVariantList &ids, double semitones);
    Q_INVOKABLE double clipPitch(const QVariantList &ids) const;
    Q_INVOKABLE bool setClipValue(const QVariantList &ids, const QString &key, const QVariant &value);
    Q_INVOKABLE bool setLinked(bool linked);
    Q_INVOKABLE bool setTrackFlag(int track, const QString &flag, const QVariant &value);
    Q_INVOKABLE bool toggleTargetedFlag(bool video, const QString &flag);
    Q_INVOKABLE void setTrackHeight(int track, int height);
    Q_INVOKABLE QVariantList trackEffects(int track, double frame = 0) const;
    Q_INVOKABLE QVariantMap effectChannels(int clipId, int track, int index) const;
    Q_INVOKABLE bool setTrackEffect(int track, int slot, const QString &type);
    Q_INVOKABLE bool setTrackEffectEnabled(int track, int slot, bool enabled);
    Q_INVOKABLE bool moveTrackEffect(int fromTrack, int fromSlot, int toTrack, int toSlot, bool copy);
    Q_INVOKABLE bool setTrackEffectParam(int track, int slot, const QString &key, double value);
    Q_INVOKABLE bool setTrackEffectParams(int track, int slot, const QVariantMap &values, const QString &undoText = QString());
    Q_INVOKABLE bool setTrackEffectString(int track, int slot, const QString &key, const QString &value);
    Q_INVOKABLE QJsonArray trackEffectsJson(int track) const;
    Q_INVOKABLE QJsonArray clipAudioEffectsJson(int id) const;
    Q_INVOKABLE bool pasteTrackEffects(int track, const QJsonArray &effects, bool replace);
    Q_INVOKABLE bool setTrackAutomation(int track, const QString &mode);
    Q_INVOKABLE bool writeTrackAutomation(int track, const QString &key, double value, qint64 frame);
    void setAutomationThinning(bool linear, int minIntervalMs) { m_thinLinear = linear; m_thinIntervalMs = minIntervalMs; }
    static void writeThinned(Param &param, double frame, double value, bool linear, double tolerance, double minFrames);
    Q_INVOKABLE bool clearTrackAutomation(int track, qint64 frame = 0);
    Q_INVOKABLE bool writeTrackEffectAutomation(int track, int slot, const QString &key, double value, qint64 frame);
    Q_INVOKABLE bool trackSafe(int track, const QString &id) const;
    Q_INVOKABLE bool setTrackSafe(int track, const QString &id, bool on);
    Q_INVOKABLE QVariantList trackValues(qint64 frame) const;
    Q_INVOKABLE QVariantList audioEffectCatalog() const;
    Q_INVOKABLE double measureLoudness(int id);
    Q_INVOKABLE void measureLoudnessLater(int id);
    Q_INVOKABLE double captureNoiseProfile(int id, int index);
    Q_INVOKABLE bool captureNoiseProfileLater(int id, int index);
    Q_INVOKABLE int matchLoudness(const QVariantList &ids, double target);
    Q_INVOKABLE void matchLoudnessLater(const QVariantList &ids, double target);
    Q_INVOKABLE bool remix(int id, qint64 frames, int segments = 1, int variation = 0);
    Q_INVOKABLE void remixAsync(int id, qint64 frames, int segments, int variation);
    Q_INVOKABLE bool remixBusy() const { return m_remixBusy; }
    Q_INVOKABLE int duck(const QVariantList &ids, double reduceDb, int fadeFrames,
                         const QStringList &against = {"dialogue"}, double sensitivity = -1, bool autoUpdate = false);
    Q_INVOKABLE int clearAutoDuck(const QVariantList &ids);
    Q_INVOKABLE bool autoDucked(int id) const;
    Q_INVOKABLE int followEnvelope(const QVariantList &ids, double amountDb, bool invert, int releaseFrames = 6);
    Q_INVOKABLE int separateCrosstalk(const QVariantList &ids, double reduceDb = 18, double marginDb = 6, int fadeFrames = 2);
    Q_INVOKABLE bool separateCrosstalkLater(const QVariantList &ids, double reduceDb = 18, double marginDb = 6, int fadeFrames = 2);
    Q_INVOKABLE bool followEnvelopeLater(const QVariantList &ids, double amountDb, bool invert, int releaseFrames = 6);
    static QVector<QPair<int, int>> crosstalkSpans(const QVector<QVector<float>> &levelsDb, int index, double marginDb,
                                                   double floorDb = -45, int minFrames = 3, int fillFrames = 6);
    Q_INVOKABLE bool breakoutToMono(int id, int channels = 0);
    Q_INVOKABLE bool breakoutToStereoPairs(int id, int channels);
    Q_INVOKABLE int createMulticam(const QStringList &paths, const QString &name, bool syncByAudio);
    Q_INVOKABLE bool createMulticamLater(const QStringList &paths, const QString &name, bool syncByAudio);
    Q_INVOKABLE QVariantList multicamAngles(int id, qint64 frame) const;
    Q_INVOKABLE bool switchAngle(int id, qint64 frame, int angle);
    Q_INVOKABLE bool setMulticamEnabled(const QVariantList &ids, bool on);
    Q_INVOKABLE bool multicamEnabled(int id) const;
    Q_INVOKABLE bool isMulticamClip(int id) const;
    Q_INVOKABLE int flattenMulticam(const QVariantList &ids);
    Q_INVOKABLE int multicamClipAt(qint64 frame) const;
    Q_PROPERTY(QVariantList submixes READ submixes NOTIFY tracksChanged)
    QVariantList submixes() const;
    Q_INVOKABLE int addSubmix();
    Q_INVOKABLE bool removeSubmix(int index);
    Q_INVOKABLE bool setTrackSend(int track, int slot, int target, double level, bool preFader);
    Q_INVOKABLE QVariantList trackSends(int track) const;
    Q_INVOKABLE void setTrackHeights(int kind, int height);
    Q_INVOKABLE bool setMasterVolume(double db);
    Q_INVOKABLE bool addTrack(bool video);
    Q_INVOKABLE bool addTracks(int videoCount, int videoAfter, int audioCount, int audioAfter, int submixCount, const QString &audioKind = {},
                               int submixAfter = -1, const QString &submixKind = {});
    Q_INVOKABLE bool deleteTracks(const QVariantList &tracks);
    Q_INVOKABLE bool deleteEmptyTracks();
    Q_INVOKABLE void setTrackKeyframes(int track, const QString &mode);
    Q_INVOKABLE bool setSyncLockAll(bool video, bool on);
    Q_INVOKABLE bool setFlagAll(bool video, const QString &flag, bool on);
    Q_INVOKABLE bool joinThroughEdits(const QVariantList &ids);
    Q_INVOKABLE int throughEditCount(const QVariantList &ids) const;
    Q_PROPERTY(qint64 workIn READ workIn NOTIFY workAreaChanged)
    Q_PROPERTY(qint64 workOut READ workOut NOTIFY workAreaChanged)
    qint64 workIn() const { return m_state.workIn; }
    qint64 workOut() const { return m_state.workOut; }
    Q_INVOKABLE bool setWorkArea(qint64 in, qint64 out);
    Q_INVOKABLE bool addClipMarker(int id, qint64 frame);
    Q_INVOKABLE bool removeClipMarker(int id, qint64 sourceFrame);
    Q_INVOKABLE qint64 moveClipMarker(int id, qint64 sourceFrame, qint64 to);
    Q_INVOKABLE bool editClipMarker(int id, qint64 sourceFrame, const QString &name, const QString &comment, int color);
    Q_INVOKABLE QVariantList clipMarkerList(int id) const;
    Q_INVOKABLE QVariantList trackAutomationKeys(int track, const QString &key) const;
    Q_INVOKABLE bool removeTrackAutomationKey(int track, const QString &key, double frame);
    Q_INVOKABLE bool moveTrackAutomationKey(int track, const QString &key, double fromFrame, double toFrame, double value);
    Q_PROPERTY(bool videoPatched READ videoPatched WRITE setVideoPatched NOTIFY targetsChanged)
    Q_PROPERTY(bool audioPatched READ audioPatched WRITE setAudioPatched NOTIFY targetsChanged)
    bool videoPatched() const { return m_videoPatched; }
    bool audioPatched() const { return m_audioPatched; }
    void setVideoPatched(bool on) { if (on != m_videoPatched) { m_videoPatched = on; emit targetsChanged(); } }
    void setAudioPatched(bool on) { if (on != m_audioPatched) { m_audioPatched = on; emit targetsChanged(); } }
    Q_INVOKABLE bool removeTrack(int track);
    Q_INVOKABLE bool toggleMarker(qint64 frame);
    Q_INVOKABLE bool addMarker(qint64 frame);
    Q_INVOKABLE bool editMarker(qint64 frame, qint64 newFrame, qint64 duration, const QString &name, const QString &comment, int color);
    Q_INVOKABLE bool removeMarker(qint64 frame);
    Q_INVOKABLE bool setMarkerType(qint64 frame, const QString &type, const QString &url, const QString &target);
    Q_INVOKABLE bool addTypedMarker(qint64 frame, const QString &type);
    Q_INVOKABLE bool clearMarkers();
    Q_INVOKABLE int importLabels(const QString &path);
    Q_INVOKABLE bool addLabel(qint64 frame, qint64 duration, const QString &name);
    Q_INVOKABLE bool exportLabels(const QString &path) const;
    Q_INVOKABLE int markerIndexAt(qint64 frame) const;
    Q_INVOKABLE bool setInPoint(qint64 frame);
    Q_INVOKABLE bool setOutPoint(qint64 frame);
    Q_INVOKABLE bool setInOutRange(qint64 in, qint64 out);
    Q_INVOKABLE bool clearInOut();
    Q_INVOKABLE bool markClip(qint64 frame);
    Q_INVOKABLE bool copySelection();
    Q_INVOKABLE bool cutSelection(bool ripple);
    Q_INVOKABLE bool paste(qint64 frame, bool insert, bool toTargets = false);
    Q_INVOKABLE bool pasteAttributes();
    Q_INVOKABLE QVariantList clipboardAttributes() const;
    Q_INVOKABLE bool copyEffects(int clipId, const QVariantList &indices);
    Q_INVOKABLE bool hasEffectClipboard() const { return !m_effectClipboard.isEmpty(); }
    Q_INVOKABLE bool pasteEffects(const QVariantList &ids);
    Q_INVOKABLE bool applyEffectsFrom(int sourceId, const QVariantList &indices, const QVariantList &ids);
    Q_INVOKABLE bool pasteAttributesWith(const QStringList &keys, bool scaleTimes);
    Q_INVOKABLE QVariantList attributesOf(const QVariantList &ids) const;
    Q_INVOKABLE bool removeAttributes(const QVariantList &ids, const QStringList &types);
    Q_INVOKABLE QStringList usedMedia() const;
    Q_INVOKABLE void selectLabelGroup();
    Q_INVOKABLE bool hasClipboard() const { return !m_clipboard.isEmpty(); }
    Q_INVOKABLE void undo() { m_undo.undo(); }
    Q_INVOKABLE void redo() { m_undo.redo(); }
    Q_INVOKABLE void jumpToHistory(int index) { m_undo.setIndex(index); }
    Q_INVOKABLE bool addEffect(const QVariantList &ids, const QString &type);
    Q_INVOKABLE QVariantList masterEffects(const QString &path) const;
    Q_INVOKABLE QString masterEffectsKey(const QString &path) const;
    Q_INVOKABLE bool addMasterEffect(const QString &path, const QString &type);
    Q_INVOKABLE bool removeMasterEffect(const QString &path, int index);
    Q_INVOKABLE bool setMasterParam(const QString &path, int index, const QString &key, double value);
    Q_INVOKABLE bool setMasterEffectEnabled(const QString &path, int index, bool enabled);
    Q_INVOKABLE bool setMasterEffectsEnabled(const QStringList &paths, bool enabled);
    Q_INVOKABLE bool masterEffectsEnabled(const QString &path) const;
    void applyMasterEffects(const QHash<QString, QVector<Effect>> &map);
    Q_INVOKABLE bool removeEffect(int id, int index);
    Q_INVOKABLE bool moveEffect(int id, int index, int to);
    Q_INVOKABLE bool setEffectEnabled(int id, int index, bool enabled);
    Q_INVOKABLE bool setAudioEffectsEnabled(const QVariantList &ids, bool enabled);
    Q_INVOKABLE bool audioEffectsEnabled(const QVariantList &ids) const;
    Q_INVOKABLE bool setParam(int id, int index, const QString &key, double value, qint64 frame);
    Q_INVOKABLE bool setParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText = QString());
    Q_INVOKABLE int addPuppetPin(int id, int index, double x, double y, qint64 frame);
    Q_INVOKABLE bool removePuppetPin(int id, int index, int slot);
    Q_INVOKABLE QList<qreal> puppetMesh(int id, int index, qint64 frame, double frameWidth = 0, double frameHeight = 0) const;
    Q_INVOKABLE QVariantMap objectMask(int id, qint64 frame, double fx, double fy);
    Q_INVOKABLE bool objectMaskLater(int id, qint64 frame, double fx, double fy);
    Q_INVOKABLE bool matchColorLater(int id, qint64 frame, const QString &referencePath, bool faces);
    Q_INVOKABLE QVariantMap layerGeometry(int id, qint64 frame) const;
    Q_INVOKABLE QString layerPlaceKey(int id, qint64 frame) const;
    Q_INVOKABLE QVariantMap effectValues(int id, int effect, const QStringList &keys, qint64 frame = -1) const;
    Q_INVOKABLE QVariantMap maskOutline(int id, qint64 frame, double w = 1000, double h = 1000, int effect = -1, int mask = 1) const;
    Q_INVOKABLE bool setMaskShape(int id, qint64 frame, int shape, int effect = -1, int mask = 1);
    Q_INVOKABLE bool setMaskPoints(int id, qint64 frame, const QVariantList &points, int shape, int effect = -1, int mask = 1);
    Q_INVOKABLE bool moveMaskPoint(int id, qint64 frame, int point, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    Q_INVOKABLE bool insertMaskPoint(int id, qint64 frame, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    Q_INVOKABLE bool removeMaskPoint(int id, qint64 frame, int point, int effect = -1, int mask = 1);
    Q_INVOKABLE bool setMaskHandle(int id, qint64 frame, int point, int side, double u, double v, double w = 1000, double h = 1000,
                                   int effect = -1, int mask = 1, int mode = 0);
    Q_INVOKABLE bool convertMaskPoint(int id, qint64 frame, int point, int effect = -1, int mask = 1);
    Q_INVOKABLE int addMask(int id, qint64 frame, int shape, int effect = -1);
    Q_INVOKABLE bool offsetParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText = {});
    Q_INVOKABLE int unassignedMasks(int id) const;
    Q_INVOKABLE bool effectTakesMasks(int id, int effect) const;
    Q_INVOKABLE QVariantMap drawMask(int id, int effect, qint64 frame, int shape, const QVariantMap &box = {});
    Q_INVOKABLE QVariantList masksOf(int id, int effect = -1) const;
    Q_INVOKABLE QString maskName(int id, int effect, int mask) const;
    Q_INVOKABLE int maskTrackMethod(int id, int effect, int mask) const;
    Q_INVOKABLE bool setMaskTrackMethod(int id, int effect, int mask, int method);
    Q_INVOKABLE bool renameMask(int id, int effect, int mask, const QString &name);
    Q_INVOKABLE bool deleteMask(int id, int effect, int mask);
    Q_INVOKABLE int duplicateMask(int id, int effect, int mask);
    Q_INVOKABLE bool copyMask(int id, int effect, int mask);
    Q_INVOKABLE int pasteMask(int id, int effect);
    Q_INVOKABLE QVariantMap moveMask(int id, int effect, int mask, int toEffect);
    Q_INVOKABLE QVariantMap assignMask(int id, int effect, int mask, const QVariant &target);
    Q_INVOKABLE bool hasCopiedMask() const { return !m_maskClipParams.isEmpty(); }
    Q_INVOKABLE int pasteMaskOnClips(const QVariantList &ids);
    Q_INVOKABLE int objectMaskTarget(qint64 frame) const;
    Q_INVOKABLE int addColorAdjustment(int id);
    Q_INVOKABLE bool removeColorAdjustment(int id, int index);
    Q_INVOKABLE bool addColorMaskLater(int id, int adjustment, int kind, qint64 frame, double fx = -1, double fy = -1, const QVariantMap &box = {});
    bool colorMaskCheck(int id, int adjustment, qint64 *frame);
    static bool colorMaskFor(const SequenceSet &set, int id, int adjustment, int kind, qint64 frame, double fx, double fy,
                             const QVariantMap &box, Effect &mask, QString &name, QString *problem);
    int insertColorMask(int id, int adjustment, Effect mask, const QString &name);
    Q_INVOKABLE int addColorMask(int id, int adjustment, int kind, qint64 frame, double fx = -1, double fy = -1, const QVariantMap &box = {});
    int styleClipId() const { return TimelineState::kStyleClip; }
    Q_INVOKABLE QVariantList clipGrid(const QVariantMap &options = {}) const;
    Q_INVOKABLE int addColorStyle(int id, const QVariantMap &preset = {});
    Q_INVOKABLE int duplicateColorOperation(int id, int index);
    Q_INVOKABLE bool moveColorOperation(int id, int from, int to);
    Q_INVOKABLE int moveColorOperationTo(int id, int index, int targetId, bool copy = false);
    Q_INVOKABLE bool resetColorOperations(int id, const QVariantList &indexes);
    Q_INVOKABLE bool setColorOperationsEnabled(int id, const QVariantList &indexes, bool on);
    Q_INVOKABLE bool removeColorOperations(int id, const QVariantList &indexes);
    Q_INVOKABLE QVariantList colorGroups() const;
    Q_INVOKABLE QVariantList colorGroupsOf(int clipId) const;
    Q_INVOKABLE int addColorGroup(const QString &name, const QVariantList &ids);
    Q_INVOKABLE bool renameColorGroup(int groupId, const QString &name);
    Q_INVOKABLE bool addToColorGroups(const QVariantList &groupIds, const QVariantList &ids);
    Q_INVOKABLE bool removeFromColorGroup(int groupId, const QVariantList &ids);
    Q_INVOKABLE bool removeColorGroup(int groupId);
    Q_INVOKABLE QVariantMap copyGrade(int id, int operation = -1) const;
    Q_INVOKABLE bool pasteGrade(const QVariantList &ids, const QVariantMap &grade, const QString &mode);
    Q_INVOKABLE bool pasteColorValues(const QVariantList &ids, const QVariantMap &values, const QString &undoText);
    Q_INVOKABLE QVariantList sharedProperties(const QVariantList &ids, qint64 frame) const;
    Q_INVOKABLE QString propertiesKey(const QVariantList &ids, qint64 frame) const;
    Q_INVOKABLE QVariantList maskCards(int id, qint64 frame) const;
    Q_INVOKABLE bool setSharedProperty(const QVariantList &ids, const QString &type, const QString &key, double value, qint64 frame);
    Q_INVOKABLE bool resetSharedProperties(const QVariantList &ids, const QString &type);
    Q_INVOKABLE bool setSharedAnimated(const QVariantList &ids, const QString &type, const QString &key, bool animated, qint64 frame);
    Q_INVOKABLE bool setSharedEffectEnabled(const QVariantList &ids, const QString &type, bool enabled);
    Q_INVOKABLE bool whiteBalanceColorMode(const QVariantList &ids, const QColor &picked, qint64 frame);
    Q_INVOKABLE QVariantMap matchColor(int id, qint64 frame, const QString &referencePath, bool faces);
    Q_INVOKABLE bool trackMask(int id, qint64 frame, int direction, bool all, int method, int effect = -1, int mask = 1);
    Q_INVOKABLE void cancelMaskTracking() { *m_maskCancel = true; }
    bool maskTracking() const { return m_maskTracking; }
    double maskTrackProgress() const { return m_maskProgress; }
    qint64 maskTrackFrame() const { return m_maskFrame; }
    Q_INVOKABLE bool setAnimated(int id, int index, const QString &key, bool animated, qint64 frame);
    Q_INVOKABLE bool toggleKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool setString(int id, int index, const QString &key, const QString &value);
    Q_INVOKABLE bool setColor(int id, int index, const QString &key, const QString &value, qint64 frame);
    Q_INVOKABLE bool setColorAnimated(int id, int index, const QString &key, bool on, qint64 frame);
    Q_INVOKABLE bool removeColorKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool resetEffect(int id, int index);
    Q_INVOKABLE bool canSurprise(const QString &type) const;
    Q_INVOKABLE bool surpriseEffect(int id, int index, qint64 frame);
    Q_INVOKABLE bool surpriseTransition(int id, bool head);
    Q_INVOKABLE QJsonArray effectsJson(int id, const QVariantList &indexes) const;
    Q_INVOKABLE bool applyEffects(const QVariantList &ids, const QJsonArray &effects, const QString &label, const QString &anchor = {}, double span = 0);
    Q_INVOKABLE int addGraphic(const QJsonArray &layers, qint64 frame, qint64 frames, const QString &name, const QVariantMap &item = {});
    Q_INVOKABLE bool addLayer(int id, const QString &type);
    Q_INVOKABLE qint64 nextKey(int id, qint64 frame, bool forward) const;
    Q_INVOKABLE QString lookPreviewId(int id, qint64 frame, const QString &look) const;
    Q_INVOKABLE bool moveKey(int id, int index, const QString &key, double fromFrame, double toFrame, double value);
    Q_INVOKABLE double moveKeys(const QVariantList &keys, double delta);
    Q_INVOKABLE bool setKeyInterpolation(int id, int index, const QString &key, double frame, int interpolation);
    Q_INVOKABLE QVariantMap paramGraph(int id, int index, const QString &key, int samples, double from = 0, double length = 0) const;
    Q_INVOKABLE bool setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed,
                                   double inInfluence, double outSpeed, double outInfluence, int interpolation = -1);
    Q_INVOKABLE bool setKeySpatial(int id, int index, const QString &key, double frame, int spatial);
    Q_INVOKABLE bool moveMotionHandle(int id, double frame, bool outHandle, double x, double y, bool broken);
    Q_INVOKABLE bool setKeyRove(int id, int index, const QStringList &keys, double frame, bool rove);
    Q_INVOKABLE bool toggleKeyLinear(int id, int index, const QVariantList &keys, double frame);
    Q_INVOKABLE bool removeAllEffects(const QVariantList &ids);
    Q_PROPERTY(QVariantList textStyles READ textStyles NOTIFY textStylesChanged)
    QVariantList textStyles() const;
    Q_INVOKABLE int createTextStyle(int id, int index, const QString &name, qint64 frame = -1);
    Q_INVOKABLE bool setLayerTextStyle(int id, const QVariantList &indexes, int styleId);
    Q_INVOKABLE bool pushTextStyle(int id, int index, qint64 frame = -1);
    Q_INVOKABLE bool syncTextStyle(int id, int index);
    Q_INVOKABLE bool renameTextStyle(int styleId, const QString &name);
    Q_INVOKABLE bool deleteTextStyle(int styleId);
    int importTextStyle(const QString &name, const Effect &look);
    Q_INVOKABLE bool textStyleMatches(int id, int index) const;
    Q_INVOKABLE bool pinLayer(int id, int index, int target, const QString &edges, qint64 frame);
    Q_INVOKABLE bool setTextPath(int id, int index, const QString &kind, int target = -1);
    Q_INVOKABLE QVariantList textAnimatorPresets() const;
    Q_INVOKABLE bool applyTextAnimator(int id, int index, const QString &preset, qint64 frame, double seconds = 1.0);
    Q_INVOKABLE bool groupLayers(int id, const QVariantList &indexes, const QString &name);
    Q_INVOKABLE bool setLayerGroupEnabled(int id, const QString &group, bool enabled);
    Q_INVOKABLE bool renameLayerGroup(int id, const QString &from, const QString &to);
    Q_INVOKABLE double keySpan(int id) const;
    Q_INVOKABLE int arrangeLayer(int id, int index, const QString &how);
    Q_INVOKABLE bool alignLayers(int id, const QVariantList &indexes, const QString &how, qint64 frame);
    Q_INVOKABLE double rollSpeed(int id) const;
    Q_INVOKABLE QVariantMap rollRange(int id, bool measure = false) const;
    Q_INVOKABLE QVariantMap readDataTable(const QString &path) const;
    Q_INVOKABLE QVariantList templateFields(int id) const;
    Q_INVOKABLE bool setTemplateField(int id, const QString &field, const QString &value);
    Q_INVOKABLE bool linkDataTable(int id, const QString &path, int row, const QVariantMap &mapping = {});
    Q_INVOKABLE int graphicsFromDataTable(int id, const QString &path, const QVariantMap &mapping = {});
    Q_INVOKABLE int addDataChart(const QString &path, int labelColumn, int valueColumn, bool line, qint64 frame);
    Q_INVOKABLE bool setRollSpeed(int id, double pixelsPerSecond);
    Q_INVOKABLE QStringList fontsInUse() const;
    Q_INVOKABLE int replaceFont(const QString &from, const QString &to);
    Q_INVOKABLE int obsoleteAudioEffects() const;
    Q_INVOKABLE QVariantMap missingEffects() const;
    Q_INVOKABLE int replaceObsoleteAudioEffects();
    Q_PROPERTY(QVariantList captionTracks READ captionTracks NOTIFY captionTracksChanged)
    Q_PROPERTY(int activeCaptionTrack READ activeCaptionTrack NOTIFY captionTracksChanged)
    Q_PROPERTY(QVariantList captionStyles READ captionStyles NOTIFY captionStylesChanged)
    QVariantList captionTracks() const;
    int activeCaptionTrack() const { return m_state.activeCaptionTrack; }
    QVariantList captionStyles() const;
    Q_INVOKABLE int addCaptionTrack(const QString &name, const QString &format = QString(), const QString &stream = QString());
    Q_INVOKABLE QVariantMap captionFormatInfo(const QString &format) const;
    Q_INVOKABLE bool removeCaptionTrack(int index);
    Q_INVOKABLE bool renameCaptionTrack(int index, const QString &name);
    Q_INVOKABLE bool setActiveCaptionTrack(int index);
    Q_INVOKABLE bool activateCaptionTrack(int step);
    Q_INVOKABLE int newCaptionStyle(const QString &name, const QVariantMap &values);
    Q_INVOKABLE bool updateCaptionStyle(int id, const QVariantMap &values);
    Q_INVOKABLE bool deleteCaptionStyle(int id);
    Q_INVOKABLE bool setCaptionTrackStyle(int index, int styleId);
    Q_INVOKABLE bool setCaptionTrackShown(int index, bool shown);
    Q_INVOKABLE bool setStyleOnAllCaptionTracks(int styleId);
    Q_INVOKABLE bool setCaptionsStyle(const QVariantList &ids, int styleId);
    Q_INVOKABLE QVariantMap captionStyleOf(int captionId) const;
    Q_INVOKABLE QVariantList upgradeCaptionsToGraphics(const QVariantList &ids);
    Q_INVOKABLE QVariantList restoreCaptionsFromGraphics(const QVariantList &ids);
    Q_INVOKABLE bool pasteKeys(int id, const QVariantList &keys, qint64 atFrame);
    Q_INVOKABLE bool deleteKeys(int id, const QVariantList &keys);
    Q_INVOKABLE bool setBand(int id, double value, qint64 frame, bool addKey);
    Q_INVOKABLE bool moveBandKey(int id, double fromFrame, double toFrame, double value);
    Q_INVOKABLE bool shiftBandKeys(int id, const QVariantList &times, const QVariantList &startLevels, double deltaBand);
    Q_INVOKABLE double dragSpeedKey(int id, double time, double toFrame, bool whole);
    Q_INVOKABLE QVariantMap bandCurve(int id, int samples) const;
    QVariantMap bandCurveNow(const Clip &clip, int samples) const;
    Q_INVOKABLE bool setBandHandle(int id, double keyFrame, bool outSide, double handleFrame, double handleBand, bool broken);
    struct BandTarget {
        QString type, key, kind;
        int index = -1;
        double lo = 0, hi = 1;
        double toBand(double value) const;
        double fromBand(double band) const;
    };
    BandTarget bandTarget(const Clip &clip) const;
    static constexpr int BandTimeRemap = -2;
    Q_INVOKABLE bool setClipBand(int id, int index, const QString &key);
    Q_INVOKABLE QVariantList bandChoices(int id) const;
    Q_INVOKABLE QVariantList trackBandChoices(int track) const;
    Q_INVOKABLE QVariantMap bandOf(int id) const;
    static double bandFromValue(bool video, double value);
    static double valueFromBand(bool video, double band);
    Q_INVOKABLE void select(int id, bool additive);
    Q_INVOKABLE void selectIds(const QVariantList &ids);
    Q_INVOKABLE void selectForward(qint64 frame, int track);
    Q_INVOKABLE void selectBackward(qint64 frame, int track);
    Q_INVOKABLE void selectSingle(int id, bool additive);
    Q_INVOKABLE void selectAllMatching();
    Q_INVOKABLE bool groupSelection(bool grouped);
    Q_INVOKABLE bool selectionGrouped() const;
    Q_INVOKABLE bool closeGaps();
    Q_INVOKABLE bool closeGapsOnTrack(int track);
    Q_INVOKABLE qint64 nextGap(qint64 frame) const;
    Q_INVOKABLE qint64 previousGap(qint64 frame) const;
    Q_INVOKABLE qint64 gapOnTrack(int track, qint64 frame, bool forward) const;
    Q_INVOKABLE QVariantMap gapAtPlayhead(qint64 frame) const;
    Q_INVOKABLE QVariantMap stepGap(qint64 frame, bool forward, int track = -1) const;
    Q_INVOKABLE int selectTrack(int track);
    Q_INVOKABLE int selectAllVideo();
    Q_INVOKABLE int selectAllAudio();
    Q_INVOKABLE QVariantList transitionsOnTrack(int track = -1) const;
    Q_INVOKABLE int clearTransitions(const QVariantList &transitions);
    Q_INVOKABLE int setTransitionsDuration(const QVariantList &transitions, qint64 frames);
    Q_INVOKABLE bool selectAtPlayhead(qint64 frame);
    Q_INVOKABLE bool selectAdjacent(qint64 frame, bool forward);
    Q_INVOKABLE qint64 nextTargetedEdit(qint64 frame, bool forward) const;
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void selectRange(qint64 from, qint64 to, int rowFrom, int rowTo, bool additive);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(int id) const { return m_selection.contains(id); }
    Q_INVOKABLE bool undoSelection();
    Q_INVOKABLE bool redoSelection();
    Q_INVOKABLE bool canUndoSelection() const { return !m_selectionUndo.isEmpty(); }
    Q_INVOKABLE bool canRedoSelection() const { return !m_selectionRedo.isEmpty(); }
    Q_INVOKABLE QVariantList dragGroup(int id) const;
    Q_INVOKABLE void setTarget(int track);
    Q_INVOKABLE QVariantMap clip(int id, qint64 frame = -1) const;
    Q_INVOKABLE QVariantMap clipColorInfo(int id) const;
    Q_INVOKABLE int sequenceRevision(int id) const;
    Q_INVOKABLE int clipRevision(int id) const;
    Q_INVOKABLE bool setViewStateUndoable(const QString &key, const QVariant &value, const QString &label, const QString &mergeKey = {});
    Q_INVOKABLE int sampleRate() const { return m_state.sampleRate(); }
    Q_INVOKABLE QStringList clipJson(int id, qint64 frame = -1, const QStringList &types = {}) const;
    Q_INVOKABLE QVariantMap clipParts(int id, qint64 frame, const QStringList &known) const;
    Q_INVOKABLE qint64 snap(qint64 frame, qint64 threshold, const QVariantList &exclude, qint64 playhead) const;
    Q_INVOKABLE qint64 nextEdit(qint64 frame) const { return m_state.nextEdit(frame); }
    Q_INVOKABLE qint64 previousEdit(qint64 frame) const { return m_state.previousEdit(frame); }
    Q_INVOKABLE qint64 nextMarker(qint64 frame) const;
    Q_INVOKABLE qint64 previousMarker(qint64 frame) const;
    Q_INVOKABLE QString timecode(qint64 frame) const { return m_state.displayTime(frame); }
    Q_PROPERTY(bool audioUnits READ audioUnits NOTIFY audioUnitsChanged)
    bool audioUnits() const { return m_state.settings.audioSamples; }
    Q_INVOKABLE bool setAudioUnits(bool on);
    Q_INVOKABLE QString audioTimecode(double frame) const;
    QString displayFormat() const { return TimelineState::displayOptions().video; }
    QString audioDisplayFormat() const { return TimelineState::displayOptions().audio; }
    void setDisplayOptions(const QString &video, int frameStart, const QString &audio);
    Q_INVOKABLE QString smpteTimecode(qint64 frame) const { return m_state.timecode(frame); }
    Q_PROPERTY(bool dropFrame READ dropFrame WRITE setDropFrame NOTIFY formatChanged)
    Q_PROPERTY(bool dropFrameRate READ dropFrameRate NOTIFY formatChanged)
    bool dropFrame() const { return m_state.dropFrame; }
    bool dropFrameRate() const { return m_state.fpsDen == 1001 && (qRound64(m_state.fps()) == 30 || qRound64(m_state.fps()) == 60); }
    void setDropFrame(bool on);
    Q_INVOKABLE qint64 parseTimecode(const QString &text, qint64 fallback) const;
    Q_INVOKABLE bool setStartTimecode(const QString &text);
    Q_INVOKABLE QString startTimecodeText() const { return m_state.timecode(m_state.startTimecode); }
    Q_INVOKABLE int trackAtRow(int row) const;
    Q_INVOKABLE int clipAt(int track, qint64 frame) const;
    Q_INVOKABLE int topVideoClipAt(qint64 frame) const;
    Q_INVOKABLE bool clipIsVideo(int id) const { const Clip *c = m_state.find(id); return c && c->video; }
    Q_INVOKABLE QString clipKind(int id) const { const Clip *c = m_state.find(id); return c ? c->kind : QString(); }
    Q_INVOKABLE QString clipPath(int id) const { const Clip *c = m_state.find(id); return c ? c->path : QString(); }
    Q_INVOKABLE QVariantList effectCatalog() const;
    Q_INVOKABLE QVariantList transitionCatalog() const;
    Q_INVOKABLE QVariantList colorAwareEffects() const;
    Q_INVOKABLE int scanAudioPlugins(const QStringList &extra);
    Q_INVOKABLE void scanAudioPluginsLater(const QStringList &extra);
    void scanVideoPluginsLater();
    Q_PROPERTY(bool scanningPlugins READ scanningPlugins NOTIFY scanningPluginsChanged)
    bool scanningPlugins() const { return m_pluginScans > 0; }
    Q_INVOKABLE QVariantList audioPlugins() const;
    Q_INVOKABLE QVariantList audioPluginFailures() const;
    Q_INVOKABLE bool isAudioPluginMissing(const QString &type) const;
    Q_INVOKABLE QStringList audioPluginFolders(const QStringList &extra) const;
    bool breakoutToChannelMap(int id, int sourceChannels, const QVariantList &map);
    Q_INVOKABLE QVariantList videoPlugins() const;
    Q_INVOKABLE bool setVideoPluginEnabled(const QString &file, bool enabled);
    Q_INVOKABLE QString videoPluginCrash();
    Q_PROPERTY(int pluginRevision READ pluginRevision NOTIFY pluginsChanged)
    int pluginRevision() const { return m_pluginRevision; }
    Q_INVOKABLE QVariantMap clipBounds(int id, qint64 frame, bool fitToFrame, int effect = -1) const;
    Q_INVOKABLE QString effectTypeAt(int id, int index) const {
        const Clip *clip = m_state.find(id);
        return clip && index >= 0 && index < clip->effects.size() ? clip->effects[index].type : QString();
    }
    Q_INVOKABLE bool hasEffectOf(int id, const QStringList &types) const {
        const Clip *clip = m_state.find(id);
        if (clip)
            for (const Effect &effect : clip->effects)
                if (types.contains(effect.type)) return true;
        return false;
    }
    Q_INVOKABLE int pictureClipAt(qint64 frame, double x, double y, bool fitToFrame) const;
    Q_INVOKABLE QVariant clipBoundsIfChanged(int id, qint64 frame, bool fitToFrame, const QVariantMap &previous, int effect = -1) const;
    Q_INVOKABLE QVariantList graphicLayers(int id, qint64 frame) const;
    Q_INVOKABLE QVariantMap motionPath(int id) const;
    void setEditPrefs(const EditPrefs &prefs) { m_prefs = prefs; }
signals:
    void remixFinished(bool ok, int variations); void rangeClipboardChanged(); void audioUnitsChanged(); void captionStylesChanged();
    void captionTracksChanged(); void captionsChanged(); void durationChanged(); void duplicateMarkersChanged();
    void transitionPreviewReady(int id, bool head, double at, const QString &url); void inOutChanged();
    void markersChanged(); void masterVolumeChanged(); void showCaptionsChanged(); void textStylesChanged();
    void workAreaChanged(); void pluginsChanged(); void pluginsScanned(int added); void scanningPluginsChanged();
    void nestSequencesChanged(); void maskTrackingChanged(); void readOnlyChanged(); void maskTracked(int id, int frames);
    void loudnessMeasured(int id, double lufs); void loudnessMatched(int count);
    void linkedSelectionChanged(); void clipMismatch(const QString &name, int width, int height, int fpsNum, int fpsDen);
    void colorSetupFromClip(const QString &name, const QString &space); void changed(); void stateChanged(); void displayFormatChanged();
    void formatChanged(); void tracksChanged(); void selectionChanged(); void targetsChanged();
    void historyChanged(); void sequencesChanged(); void viewEdited(); void message(const QString &text);
    void levelEditDone(int changed); void peakMeasured(int token, double db);
    void multicamReady(int id); void noiseProfileCaptured(int id, int index, double seconds);
    void objectMaskReady(int id, const QVariantMap &values); void colorMatched(int id, const QVariantMap &values);
    void colorMaskAdded(int id, int kind, int index);
private:
    mutable QVector<Marker> m_markersKey; mutable QString m_markersFormat; mutable QVariantList m_markersCache; mutable bool m_markersCached = false;
    bool updateAutoDuck(TimelineState &next);
    void measureForDuck(const QVector<Clip> &clips, double thresholdDb);
    bool m_measuringDuck = false;
    bool m_forceDuck = false;
    bool m_skipAutoDuck = false;
    QString remixProblem(const Clip *clip, qint64 frames) const;
    bool applyRemix(int id, qint64 frames, const QVector<RemixCut> &cuts);
    quint64 m_remixGeneration = 0;
    bool m_remixBusy = false;
    bool refuseLevelOperation(int id, int index, const QString &what);
    bool trackShape(int id, int index, int mask, qint64 frame, const QVector<qint64> &back, const QVector<qint64> &forward);
    using TrackedShapes = QVector<QPair<double, QVariantMap>>;
    bool applyTrackedShapes(int id, int index, int mask, double startTime, const TrackedShapes &found, int sequence,
                            const QString &effectType, const QString &mergeKey);
    int m_trackSerial = 0;
    const Clip *holdTarget(qint64 frame) const;
    QVariantMap objectOutline(int id, qint64 frame, double fx, double fy);
    template <typename Edit>
    bool edit(const QString &label, Edit &&apply, const QString &mergeKey = {});
    bool editLibrary(const QString &label, QVector<SequenceEntry> next, int active);
    void switchTo(int id); void loadActive(const TimelineState &state); void setSelection(QSet<int> ids);
    QList<int> idList(const QVariantList &ids) const;
    QList<int> expand(const QList<int> &ids) const;
    void fixTargets();
    double keyTime(const Clip &clip, qint64 frame) const;
    QTransform graphicMotion(const Clip &clip, qint64 frame) const;
    int entryIndex(int id) const;
    const TimelineState &stateOf(const SequenceEntry &entry) const;
    MediaPool *m_pool;
    QSet<QString> m_offlineSeen;
    QVector<SequenceEntry> m_sequences;
    mutable QHash<const QUndoCommand *, quint64> m_historySerials; mutable quint64 m_historySerial = 0;
    QHash<int, quint64> m_sequenceRevisions;
    mutable QHash<int, int> m_entryIndex;
    struct GapCache {
        QVector<Clip> clips;
        QVector<Track> tracks;
        QVector<QPair<qint64, qint64>> gaps;
        QHash<int, QVector<qint64>> trackStarts;
        bool valid = false;
    };
    mutable GapCache m_gapCache;
    struct TrackValuesMemo {
        QVector<Track> tracks, submixes;
        QVariantList list;
        bool automated = false, valid = false;
    };
    mutable TrackValuesMemo m_trackValues;
    struct BandMemo { Clip clip; int samples = 0; QString trackMode; QVariantMap curve; };
    mutable QHash<int, BandMemo> m_bandMemo;
    const GapCache &gapCache() const;
    mutable QVariantList m_snapExcludeList; mutable QSet<int> m_snapExclude;
    mutable QVariantList m_targetsCache; mutable QVector<Track> m_targetsCacheTracks;
    mutable bool m_targetsCacheValid = false; quint64 m_allSequencesRevision = 0;
    struct ClipSeen { Clip clip; int revision = 0; };
    mutable QHash<int, ClipSeen> m_clipSeen; mutable int m_clipRevisionCounter = 0;
    int m_peakToken = 0;
    bool multicamCameras(const QStringList &paths, QVector<MediaInfo> *cameras, QVector<qint64> *ins);
    int buildMulticam(const QVector<MediaInfo> &cameras, const QVector<qint64> &ins, const QVector<qint64> &starts, const QString &name);
    QList<int> m_open;
    int m_active = 1;
    QVector<Clip> m_rangeClipboard;
    qint64 m_rangeClipboardLength = 0;
    int m_nextSequence = 2;
    TimelineState m_state; ViewRange m_view;
    class VisibleClipsModel;
    VisibleClipsModel *m_visibleModel = nullptr;
    QString m_rowsShown;
    QSet<int> m_pinnedClipIds;
    int m_pinnedTrimLink = 0;
    bool m_hasAutoDuck = false;
    struct Derived {
        bool prev = false, next = false, through = false;
        qint64 syncOffset = 0;
        qint64 gapBefore = -1, gapAfter = -1;
        struct Duplicate {
            double from = 0, to = 0;
            int color = 0;
            bool operator==(const Duplicate &o) const { return from == o.from && to == o.to && color == o.color; }
        };
        QVector<Duplicate> duplicates;
        qint64 inStart = 0, inEnd = 0, outStart = 0, outEnd = 0;
        bool operator==(const Derived &o) const {
            return prev == o.prev && next == o.next && through == o.through && syncOffset == o.syncOffset && gapBefore == o.gapBefore
                   && gapAfter == o.gapAfter && duplicates == o.duplicates
                   && inStart == o.inStart && inEnd == o.inEnd && outStart == o.outStart && outEnd == o.outEnd;
        }
    };
    QHash<int, Derived> computeDerived(const QSet<int> *only = nullptr) const;
    struct MeasuredLevels {
        qint64 from = 0, to = 0;
        QVector<QVector<float>> levels;
    };
    struct NoiseCaptureResult {
        std::shared_ptr<const void> data;
    };
    static QVariantMap outlineIn(SequenceSet set, int id, qint64 frame, double fx, double fy, QString *problem);
    static QVariantMap matchColorIn(SequenceSet set, int id, qint64 frame, const QString &referencePath, bool faces);
    bool noiseCaptureScene(int id, int index, SequenceSet *set, qint64 *from, qint64 *frames, int *rate, bool *hum) const;
    double applyNoiseCapture(int id, int index, const NoiseCaptureResult &result);
    int separateCrosstalkWith(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames, const MeasuredLevels *measured);
    int followEnvelopeWith(const QVariantList &ids, double amountDb, bool invert, int releaseFrames, const MeasuredLevels *measured);
    qint64 parseTimecodeIn(const QString &text, qint64 fallback, bool relative) const;
    static QList<int> movedRoles(const Clip &was, const Clip &now);
    static bool samePlacement(const Clip &a, const Clip &b);
    const Derived &derived(int clipId) const;
    mutable QHash<int, Derived> m_derived; mutable bool m_derivedValid = false;
    bool m_duplicateMarkers = true;
    bool m_applying = false;
    struct Announced {
        qint64 duration = -1, inPoint = -2, outPoint = -2, workIn = -2, workOut = -2;
        double masterVolume = -1e9;
        bool showCaptions = false, audioUnits = false;
        int activeCaptionTrack = -2;
        QVariantList markers, captions, textStyles, captionTracks, captionStyles;
        QVector<Caption> captionsKey;
        QVector<CaptionTrack> captionTracksKey;
        QVector<CaptionStyle> captionStylesKey;
        int captionTrackKey = -2;
        QString formatKey;
        bool valid = false;
    } m_announced;
    QVariantList m_announcedSequences;
    void checkProperties();
    QUndoStack m_undo;
    std::atomic<int> m_loudnessRequest{0};
    std::shared_ptr<std::atomic<int>> m_loudnessLatest = std::make_shared<std::atomic<int>>(0);
    int m_pluginRevision = 0;
    int m_pluginScans = 0;
    int m_gesture = 0;
    int m_gestureDepth = 0;
    int m_gestureSerial = 0;
    QSet<int> m_selection;
    mutable QStringList m_effectFilter;
    QHash<int, QSet<int>> m_selections;
    QSet<int> m_duckPending;
    mutable QVariantList m_selectionList; mutable bool m_selectionSummaryValid = false;
    mutable int m_firstSelVideo = 0; mutable int m_firstSelAudio = 0; mutable int m_singleSelTitle = 0; void ensureSelectionSummary() const;
    quint64 m_revision = 0; mutable QHash<QString, QVariant> m_memo; mutable quint64 m_memoRevision = ~0ull;
    template <typename F>
    QVariant memo(const QString &key, F make) const {
        if (m_memoRevision != m_revision) { m_memo.clear(); m_memoRevision = m_revision; }
        if (const auto it = m_memo.constFind(key); it != m_memo.constEnd()) return *it;
        const QVariant value = make();
        m_memo.insert(key, value);
        return value;
    }
    double rollDistanceOf(const Clip &clip) const;
    bool textStyleMatchesNow(int id, int index) const;
    QVariantList templateFieldsNow(int id) const;
    static QVariantMap readDataTableNow(const QString &path);
    mutable QVariantList m_textStylesList; mutable size_t m_textStylesPrint = 0;
    mutable bool m_textStylesKnown = false; mutable qint64 m_shownDuration = 0; mutable quint64 m_durationRevision = ~quint64(0);
    bool anyAnimated(const QVariantList &ids) const;
    bool refuseReadOnly();
    bool sequenceContains(int outer, int target) const;
    int rowOfTrack(int track) const;
    mutable QVector<Track> m_rowOfTrackKey; mutable QVector<int> m_rowOfTrack; mutable std::shared_ptr<Compositor> m_previewCompositor;
    int applyLoudnessMatch(const QHash<int, double> &measured, double target);
    QStringList clipPartTexts(int id, qint64 frame) const;
    bool keyedPartsAt(int id, qint64 frame, QStringList &texts) const;
    struct PropertiesMemo {
        quint64 revision = ~quint64(0);
        qint64 frame = 0;
        QVariantList ids;
        QString key;
    };
    mutable PropertiesMemo m_propertiesMemo;
    struct PartsMemo {
        quint64 revision;
        int pluginRevision;
        int id;
        qint64 frame;
        QStringList texts;
    };
    mutable QVector<PartsMemo> m_partsMemo;
    struct EffectTextsMemo {
        int id = 0;
        qint64 frame = 0;
        int pluginRevision = 0;
        QString head;
        QVector<Effect> effects;
        QVector<QStringList> texts;
    };
    mutable QVector<EffectTextsMemo> m_effectTexts; mutable QVariantList m_tracksCache;
    mutable QVector<Track> m_tracksKey; mutable QVector<bool> m_tracksUsed; mutable int m_tracksRate = 0; mutable bool m_tracksCacheValid = false;
    mutable bool m_selectionListValid = false;
    QVector<QSet<int>> m_selectionUndo, m_selectionRedo;
    QElapsedTimer m_selectionPushed;
    bool m_restoringSelection = false;
    bool restoreSelection(QVector<QSet<int>> &from, QVector<QSet<int>> &to);
    QVector<Clip> m_clipboard;
    QVector<Effect> m_effectClipboard;
    Clip m_effectSource;
    int m_videoTarget = 0;
    bool m_videoTargeted = true;
    QSet<int> m_extraTargets;
    bool m_audioTargeted = true;
    int m_audioTarget = 0;
    bool m_linkedSelection = true;
    bool m_thinLinear = true;
    int m_thinIntervalMs = 0;
    bool m_videoPatched = true;
    bool m_nestSequences = true;
    QVariantList placeSequenceClips(const TimelineState &source, qint64 frame, int track, bool insert, qint64 inUs, qint64 outUs, int streams);
    EditPrefs m_prefs;
    bool m_audioPatched = true;
    bool m_maskTracking = false;
    bool m_readOnly = false;
    qint64 m_readOnlyToldMs = 0;
    qint64 m_maskFrame = -1;
    double m_maskProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    QMap<QString, Param> m_maskClipParams;
    Clip m_maskClipSource;
    QString m_maskClipType;
    QVariantMap m_maskClipStrings;
};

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

// The project's sequences as QML sees them. The list model holds the clips
// of the active sequence (the open Timeline tab); edits copy its state,
// apply one TimelineState operation and push before and after onto a single
// undo stack, so undo can also reach back into other sequences. Rows are
// diffed by clip id, so delegates survive edits.
// Timeline preferences the edits follow, set from Preferences.
struct EditPrefs {
    bool restoreOpen = true;    // reopen every sequence tab a project had
    bool mismatchWarning = true; // ask about a first clip unlike the sequence
    bool autoTracks = true;     // add the partner track an edit needs
    bool monoAsStereo = false;  // Default Audio Tracks: mono media as a stereo clip (both sides)
    bool stereoAsMono = false;  // stereo media as two mono clips
    bool surroundAsMono = false;  // 5.1 media as six mono clips
    bool multiAsMono = false;     // other multichannel media as a mono clip per channel
    bool multiAsStereo = false;   // ...or as stereo clips, channels paired 1+2, 3+4...
    // Media > Default Media Scaling: Set to Frame Size. Placed media fits
    // the frame through Motion > Scale, so it keeps its full resolution and
    // scales back up sharp; Scale to Frame Size instead renders it at frame size.
    bool setToFrame = false;
};

struct RemixCut; // Timeline::remix's cuts (timeline.cpp)

class Timeline : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(double fps READ fps NOTIFY formatChanged)
    // Project Settings > Display Format, for bindings that show times:
    // "timecode", "frames", "feet16" or "feet35"; and audio units.
    Q_PROPERTY(QString displayFormat READ displayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(QString audioDisplayFormat READ audioDisplayFormat NOTIFY displayFormatChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY formatChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY formatChanged)
    // The Sequence Style's clip id (TimelineState::kStyleClip): the effect,
    // key and mask calls take it like a clip's.
    Q_PROPERTY(int styleClipId READ styleClipId CONSTANT)
    Q_PROPERTY(QString formatText READ formatText NOTIFY formatChanged)
    Q_PROPERTY(qint64 duration READ shownDuration NOTIFY durationChanged)
    // Whether clips carry their duplicate-frame stretches (DuplicatesRole):
    // the app follows Show Duplicate Frame Markers (off by default), so an
    // edit skips comparing every clip with the others from its file.
    Q_PROPERTY(bool duplicateMarkers READ duplicateMarkers WRITE setDuplicateMarkers NOTIFY duplicateMarkersChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QVariantList captions READ captions NOTIFY captionsChanged)
    Q_PROPERTY(bool showCaptions READ showCaptions WRITE setShowCaptions NOTIFY showCaptionsChanged)
    Q_PROPERTY(bool maskTracking READ maskTracking NOTIFY maskTrackingChanged)
    // Project > Project Read-Only: no edits at all until it's lifted.
    Q_PROPERTY(bool readOnly MEMBER m_readOnly NOTIFY readOnlyChanged)
    Q_PROPERTY(double maskTrackProgress READ maskTrackProgress NOTIFY maskTrackingChanged)
    // The sequence frame tracking last reached (Mask Path > Preview follows it).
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
    // Ctrl+0 / Ctrl+9 untarget (or retarget) every video / audio track.
    Q_PROPERTY(bool videoTargeted READ videoTargeted NOTIFY targetsChanged)
    Q_PROPERTY(bool audioTargeted READ audioTargeted NOTIFY targetsChanged)
    Q_PROPERTY(int audioTarget READ audioTarget NOTIFY targetsChanged)
    // Every lit target cell: the primary target of each kind plus any
    // extra tracks lit with Ctrl-click or Ctrl-drag.
    Q_PROPERTY(QVariantList targetedTracks READ targetedTracksVariant NOTIFY targetsChanged)
    Q_PROPERTY(bool linkedSelection READ linkedSelection WRITE setLinkedSelection NOTIFY linkedSelectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY historyChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY historyChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    // The same as [{serial, text}]: a step keeps its serial while it lives
    // ("Open" is 0), so the History panel's rows stay keyed to their steps
    // when the 500-step cap drops the oldest.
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
        OfflineRole, // the media is missing or made offline (red, "Media Offline")
        GapBeforeRole, GapAfterRole // frames of empty track before and after the clip, -1 for none
    };

    explicit Timeline(MediaPool *pool = nullptr, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    // The timeline view's span (frames), for the inView role: a clip ending
    // at or after `from` (at least `minFrames` long, its drawn width) and
    // starting at or before `to`, and at least `wideFrames` long (narrower
    // ones are drawn together by a ClipStrip). A zoom or scroll step
    // announces only the clips that came in or went out, so off-screen
    // clips do no work. Until it is set every clip is in view.
    Q_INVOKABLE void setViewRange(double from, double to, double minFrames, double wideFrames = 0);
    // The same for a zoom or scroll step: the clip items follow a batch a
    // frame (the clip strips draw the rest meanwhile), so one step never
    // switches hundreds of them at once.
    Q_INVOKABLE void setViewRangeSpread(double from, double to, double minFrames, double wideFrames = 0);
    // Visible-row bitstring ("1"/"0" per display row) and pinned clip ids
    // (currently dragged/trimmed/rippled) for the slot-recycled visibleClips model.
    Q_INVOKABLE void setRowsShown(const QString &rowsShown);
    Q_INVOKABLE void setPinnedClips(const QVariantList &ids, int trimLink = 0);
    Q_INVOKABLE void trimVisiblePool();
    // A clip item says it's drawn (made, placed and shown) or no longer is;
    // the clip strips draw the clips in view that have none drawn yet (one
    // being made, or a zoom running ahead of the items), so the lanes never
    // show a gap where a clip is.
    Q_INVOKABLE void noteDrawn(int id, bool drawn);
    bool isDrawn(int id) const { return m_drawnClips.contains(id); }
    QAbstractItemModel *visibleClips() const;
    struct ViewRange {
        double from = -1e18, to = 1e18, minFrames = 0, wideFrames = 0;
        bool contains(const Clip &clip) const
        {
            // The compact strip handles clicks only. Keep nests draggable even at overview zoom.
            return (clip.duration >= wideFrames || clip.kind == "sequence") && clip.start + std::max<double>(clip.duration, minFrames) >= from
                   && clip.start <= to;
        }
    };

    const TimelineState &state() const { return m_state; }
    quint64 revision() const { return m_revision; }
    bool hasSequence(int id) const { return entryIndex(id) >= 0; }
    void keepLockedClips(TimelineState &next) const;
    // Applies `fix` to every state the undo history holds.
    void patchHistory(const std::function<void(TimelineState &)> &fix);
    SequenceSet scene() const;
    // The Object Mask's picture and where the clip sits in it: clip `id`
    // alone at `frame`, unmasked, the sequence frame at `side` pixels on its
    // longer side. Any thread, on a copy of the scene.
    struct ObjectGeometry {
        QPointF center, anchor;
        QSizeF size;
        double rotation = 0;
        QSize frame; // the picture's size
    };
    static bool objectPicture(SequenceSet set, int id, qint64 frame, int side, QImage *picture, ObjectGeometry *geometry);
    // A selection over that picture as Opacity mask values ({maskShape,
    // maskX, ..., maskPoints}, a polygon of at most `maxPoints`); empty, and
    // why, when it is too small or the whole picture.
    static QVariantMap objectMaskValues(const objectmask::Selection &selection, const ObjectGeometry &geometry, int maxPoints,
                                        QString *problem);
    // Sets clip `id`'s Opacity mask to `values` at `frame`, as one undo step
    // named "Object Mask"; returns the values, or {} when nothing changed.
    QVariantMap applyObjectMask(int id, qint64 frame, QVariantMap values);
    // Pixel Motion Blur's status line in Effect Controls for clip `id`:
    // {state, progress}, state one of off, idle (not asked for yet: the
    // clip hasn't been shown), stabilizing (waits for Warp Stabilizer),
    // waiting (queued, or letting a setting rest), rendering, ready, failed.
    Q_INVOKABLE QVariantMap pixelBlurStatus(int id) const;
    // Render Now: starts clip `id`'s render (or what it waits for) without
    // waiting, retrying one that failed or was stopped.
    Q_INVOKABLE bool renderPixelBlur(int id);
    QVector<SequenceEntry> library() const;
    int activeSequence() const { return m_active; }
    // Bumped whenever a project (or a fresh timeline) is loaded: work begun
    // on a worker checks it, with the sequence, before writing back, as
    // sequence and clip ids repeat from one project to the next.
    quint64 projectSerial() const { return m_projectSerial; }
    QString activeName() const;
    QList<int> openIds() const { return m_open; }

    // A whole project: replaces every sequence and clears undo.
    void reset(const QVector<SequenceEntry> &sequences, int active, const QList<int> &open = {});
    void reset(const TimelineState &state);
    QUndoStack *undoStack() { return m_undo.get(); }
    std::shared_ptr<QUndoStack> swapHistory(std::shared_ptr<QUndoStack> stack = {});
    // keepView: the tracks keep the heights and keyframe lines I've set
    // since (undo/redo of the open sequence); off when showing another one.
    void applyState(int sequenceId, const TimelineState &state, bool keepView = true);
    void applyLibrary(const QVector<SequenceEntry> &sequences, int active);
    // One undoable edit of the open sequence made outside this class (the
    // Clip and Sequence menu commands in ClipOps, code in other files);
    // false if nothing changed.
    bool editWith(const QString &label, const std::function<void(TimelineState &)> &apply, const QString &mergeKey = {});
    MediaPool *pool() const { return m_pool; }
    const TimelineState *sequenceState(int id) const;
    // One undoable edit across every sequence at once; false if nothing changed.
    bool editAllWith(const QString &label, const std::function<void(QVector<SequenceEntry> &)> &apply);
    bool editMasterEffects(const QString &label, const std::function<bool(QVector<Effect> &)> &change, const QString &path,
                           const QString &mergeKey = {});

    double fps() const { return m_state.fps(); }
    // The sequence is the same but its media changed on disk: players draw and
    // mix it again.
    void touch() { emit stateChanged(); }
    int frameWidth() const { return m_state.width; }
    int frameHeight() const { return m_state.height; }
    QString formatText() const;
    qint64 duration() const { return m_state.duration(); }
    // The duration property: QML reads it in dozens of bindings, so it's
    // worked out once per change of the sequence (m_revision), not per read.
    qint64 shownDuration() const
    {
        if (m_durationRevision != m_revision) {
            m_shownDuration = m_state.duration();
            m_durationRevision = m_revision;
        }
        return m_shownDuration;
    }
    QVariantList tracks() const;
    QVariantList markers() const;
    // Every clip of the open sequence in brief, for the Search panel:
    // [{id, name, start, track, video, kind, effects: [names]}].
    Q_INVOKABLE QVariantList clipSummaries() const;
    // Search panel: clips whose name holds `needle` and clips with an effect
    // whose name does (any case), at most `limit` of each, video or audio
    // only when `kind` says so: {clips: [{id, name, start, timecode, video,
    // path, in, sourceDuration}], effects: [{id, name (the effect), clip,
    // start, timecode}]}. Only matches are built, not a map per clip.
    Q_INVOKABLE QVariantMap searchClips(const QString &needle, const QString &kind, int limit) const;
    // Sequence Index panel: {rows, total, flash, offline}, each row a clip
    // of the open sequence with its columns' text ({id, name, track,
    // trackName, type, label, start, end, duration, startText, endText,
    // durationText, sourceInText, labelName, effects, effectsText,
    // transition, speedText, status, flash}). `query`: search, offline,
    // flash, transitions, effects (bools), label, type, status, sortKey,
    // descending, flashFrames, labelDefaults {kind: index}, labelNames.
    Q_INVOKABLE QVariantMap sequenceIndex(const QVariantMap &query) const;
    // The same rows as CSV, `columns` (keys) in that order under `headers`.
    // Every clip of the open sequence as a Sequence Index row (offline
    // media checked with the media pool), for SequenceIndexModel.
    QVector<seqindex::Row> indexRows(int flashFrames) const;
    Q_INVOKABLE bool exportSequenceIndex(const QString &path, const QVariantMap &query, const QStringList &columns, const QStringList &headers) const;
    QVariantList captions() const; // [{id, start, duration, text, timecode, endTimecode}]
    bool showCaptions() const { return m_state.showCaptions; }
    void setShowCaptions(bool on);
    Q_INVOKABLE int addCaption(qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool setCaption(int id, qint64 start, qint64 duration, const QString &text);
    Q_INVOKABLE bool removeCaption(int id);
    // `at` >= 0 (a caption file dropped on the timeline): the first caption
    // starts there and the rest keep their spacing.
    Q_INVOKABLE int importSrt(const QString &path, qint64 at = -1);
    // Media > Include captions on import: where a placed file's own captions
    // come from (SubRip text, or empty). Set by main.
    static std::function<QString(const QString &)> &captionSource();
    // Where a file's captions came from: "" (subtitles), "cea608", or
    // "cea708" (closed captions brought in at the wide aspect, Preferences
    // > Graphics/Captions). Closed captions land on a track of that standard.
    static std::function<QString(const QString &)> &captionKindSource();
    // Adds `srt` (times in the clip's source) under clip `id`, as far as it
    // reaches; returns how many.
    Q_INVOKABLE int addClipCaptions(int id, const QString &srt, const QString &kind = QString());
    Q_INVOKABLE bool exportSrt(const QString &path) const;
    // An effect's file (a particle sprite, an image layer, an impulse) set
    // but gone from disk: Effect Controls says so and offers to relink it.
    Q_INVOKABLE bool fileMissing(const QString &path) const;
    // Text panel caption edits (Premiere's Captions tab menu), one undo
    // step each, on the active caption track:
    // Split Caption at `frame`: two captions, the words shared out by time.
    // Returns the new (second) caption's id, 0 when nothing is under it.
    Q_INVOKABLE int splitCaption(int id, qint64 frame);
    // Merge Captions: the picked ones become one, from the first's start to
    // the last's end, their text joined. Returns the kept id.
    Q_INVOKABLE int mergeCaptions(const QVariantList &ids);
    // Shifts these captions (all of the active track when empty) by
    // `frames`, never before 0. Returns how many moved.
    Q_INVOKABLE int shiftCaptions(const QVariantList &ids, qint64 frames);
    // Find and replace in caption text: every match of `find` on the
    // active track (caseSensitive, wholeWord), or only `ids` when given.
    // Returns how many were replaced; an empty `replace` deletes.
    Q_INVOKABLE int replaceInCaptions(const QString &find, const QString &replace, bool caseSensitive = false, bool wholeWord = false,
                                      const QVariantList &ids = {});
    // How many matches replaceInCaptions would change.
    Q_INVOKABLE int countInCaptions(const QString &find, bool caseSensitive = false, bool wholeWord = false) const;
    // Export Captions as plain text ("txt": each caption on its own lines,
    // `timecodes` adds its times) or "csv" (Start, End, Duration, Text).
    // The Text panel's Graphics tab: every text layer on the sequence in
    // time order ({key "id:index", id, index, start, timecode, track,
    // clipName, text}), and find and replace across them all
    // (one undo step).
    Q_INVOKABLE QVariantList graphicTexts() const;
    Q_INVOKABLE int countInGraphics(const QString &find, bool caseSensitive = false, bool wholeWord = false) const;
    Q_INVOKABLE int replaceInGraphics(const QString &find, const QString &replace, bool caseSensitive = false, bool wholeWord = false);
    Q_INVOKABLE bool exportCaptionsText(const QString &path, const QString &format, bool timecodes = false) const;
    // The same text, for the tests and the agent.
    QString captionsText(const QString &format, bool timecodes = false) const;
    // File > Export > EDL ("edl"), Final Cut Pro XML ("xml") or Markers
    // ("markers", CSV or HTML by the file's extension) for the open sequence.
    Q_INVOKABLE bool exportInterchange(const QString &kind, const QString &path) const;
    // File > Import of an EDL (.edl) or Final Cut Pro XML (.xml): a new
    // sequence with its clips, found by the source file the list names,
    // else by clip name or reel among the project's media. Returns the new
    // sequence's id, or 0 with a message.
    Q_INVOKABLE int importInterchange(const QString &path);
    qint64 inPoint() const { return m_state.inPoint; }
    qint64 outPoint() const { return m_state.outPoint; }
    double masterVolume() const { return m_state.masterVolume; }
    // The Mix track's automation (track kMasterBus, -2, in the automation calls).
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
    // The targeted track of a kind, or -1 while that kind is untargeted.
    int targetOf(bool video) const;
    // All targeted tracks of both kinds (primary first per kind).
    QList<int> targetedTracks() const;
    QVariantList targetedTracksVariant() const;
    Q_INVOKABLE bool isTrackTargeted(int track) const;
    // Lights or darkens one track's target cell without moving the primary
    // target, unless it is the primary being switched off.
    Q_INVOKABLE void setTrackTargeted(int track, bool on);
    int audioTarget() const { return m_audioTarget; }
    bool linkedSelection() const { return m_linkedSelection; }
    void setLinkedSelection(bool on);
    bool canUndo() const { return m_undo->canUndo(); }
    bool canRedo() const { return m_undo->canRedo(); }
    QString undoText() const { return m_undo->undoText(); }
    QString redoText() const { return m_undo->redoText(); }
    QStringList history() const;
    QVariantList historyEntries() const;
    int historyIndex() const { return m_undo->index(); }
    QVariantList sequences() const;
    QVariantList openSequences() const;

    // Sequences
    Q_INVOKABLE int newSequence(const QString &name, int width, int height, int fpsNum, int fpsDen,
                                int videoTracks = 3, int audioTracks = 3);
    Q_INVOKABLE void openSequence(int id);
    Q_INVOKABLE void closeSequence(int id);
    // Sequence tabs dragged into a new order.
    Q_INVOKABLE void moveOpenSequence(int from, int to);
    Q_INVOKABLE bool renameSequence(int id, const QString &name);
    Q_INVOKABLE bool deleteSequence(int id);
    Q_INVOKABLE int duplicateSequence(int id);
    // Import Project: another project's sequences join this one under new
    // ids, nests pointing at their new ids. Returns old id -> new id.
    QHash<int, int> addSequences(const QVector<SequenceEntry> &entries, const QString &undoText);
    Q_INVOKABLE bool setSequenceFormat(int width, int height, int fpsNum, int fpsDen);
    // New Sequence > Settings beyond size and rate (SequenceSettings) as a
    // map, and Sequence Settings changing them with the format in one undo
    // step; `scaleMotion` scales Motion's position and scale with the frame.
    Q_PROPERTY(QVariantMap sequenceSettings READ sequenceSettings NOTIFY formatChanged)
    QVariantMap sequenceSettings() const { return m_state.settings.toMap(); }
    // Sequence Settings' OK: format, settings, drop-frame and the name in
    // one undo step (they were three: the rename is a library edit).
    Q_INVOKABLE bool applySequenceDialog(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings,
                                         bool scaleMotion, bool dropFrame, const QString &name);
    Q_INVOKABLE bool applySequenceSettings(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings,
                                           bool scaleMotion = false);
    // A sequence from the New Sequence dialog: name, width, height, fpsNum,
    // fpsDen, settings, videoTracks, and audioTracks as [{name, kind, pan}].
    Q_INVOKABLE int newSequenceFrom(const QVariantMap &spec);
    Q_INVOKABLE int nestSelection();
    // Make Subsequence (Shift+U): the selected clips copied into a new
    // sequence; the open one doesn't change.
    Q_INVOKABLE int makeSubsequence();
    // Paper Edit's Create Sequence: the stretches of this sequence in
    // `ranges` ([[start, end]...] or [{start, end}...] frames, in the order
    // given) laid end to end in a new sequence, every track's clips cut at
    // the edges; this one doesn't change. The new sequence's id, or 0.
    Q_INVOKABLE int sequenceFromRanges(const QVariantList &ranges, const QString &name = QString());
    // Text-based editing's Copy and Paste: the clips under `ranges` (every
    // track, cut at the edges) kept, then pasted at `frame` as a ripple
    // insert on every track, one undo step. Copy returns how many pieces.
    Q_INVOKABLE int copySequenceRanges(const QVariantList &ranges);
    Q_INVOKABLE bool pasteSequenceRanges(qint64 frame);
    Q_PROPERTY(bool hasRangeClipboard READ hasRangeClipboard NOTIFY rangeClipboardChanged)
    bool hasRangeClipboard() const { return !m_rangeClipboard.isEmpty(); }
    // Clip > Video Options. Add Frame Hold turns the video from the playhead
    // on into a hold of that frame; Insert Frame Hold Segment opens a gap
    // (two seconds unless told) holding it; Set to Frame Size scales the
    // media to fill the frame through Motion's Scale.
    Q_INVOKABLE bool addFrameHold(qint64 frame);
    Q_INVOKABLE bool insertFrameHold(qint64 frame, qint64 frames = -1);
    Q_INVOKABLE bool setToFrameSize(const QVariantList &ids);
    Q_INVOKABLE bool fitToFrame(const QVariantList &ids, bool fill);
    Q_INVOKABLE bool setClipColor(const QVariantList &ids, const QVariantMap &values, bool allInstances);
    // Frame Hold Options: per clip the held source frame (-1 for none).
    Q_INVOKABLE bool setFrameHold(const QVariantList &ids, const QVariantList &holds, bool holdFilters);
    // Reverse Match Frame (Shift+R): the sequence frame where a source
    // frame of `path` plays, or -1.
    Q_INVOKABLE qint64 reverseMatchFrame(const QString &path, qint64 sourceFrame) const;
    // Points clips at media that moved: {old path: new path}, in every sequence.
    bool remapMedia(const QHash<QString, QString> &moves, bool undoable);
    // Relinking `from` to a file with `channels` audio channels: the audio
    // clips that use a channel it lacks (a picked channel, a pair, 5.1, the
    // right side), in every sequence.
    static bool lacksChannels(const Clip &clip, int channels);
    Q_INVOKABLE int orphanedAudioClips(const QString &path, int channels) const;
    // remapMedia for one file with fewer channels, as one undo step: each
    // clip learns the new count, and the clips it orphans are removed
    // ("remove") or disabled ("disable").
    bool remapMediaChannels(const QString &from, const QString &to, int channels, const QString &orphans);
    // A growing file got longer: its clips may now trim out further.
    void updateSourceLength(const QString &path, qint64 durationUs);
    Q_INVOKABLE QVariantMap sequenceInfo(int id) const;

    // Editing
    // fitLength > 0 is Fit to Fill: the marked source plays at whatever
    // speed fills that many frames.
    // `streams`: 0 places video and audio as patched, 1 the video only and
    // 2 the audio only (the Source monitor's Drag Video/Audio Only).
    Q_INVOKABLE QVariantList placeMedia(const QString &path, qint64 frame, int track = -1, bool insert = false,
                                        qint64 inUs = -1, qint64 outUs = -1, qint64 fitLength = 0, int streams = 0);
    // A punch-in voice-over take: the file began at sequence frame
    // `takeFrame` (in the preroll); it's imported and its clip goes on audio
    // track `track` exactly from `in` to `out` (Out exclusive), overwriting
    // that range of that track only. With `takeSeconds` (the file's length)
    // a take stopped early ends where its sound does, and one stopped
    // before In is deleted and places nothing.
    Q_INVOKABLE QVariantList placePunchIn(const QString &path, int track, qint64 takeFrame, qint64 in, qint64 out,
                                          double takeSeconds = -1);
    // Dropping media on the Program Monitor's edit overlay: `zone` is
    // "insert" or "overwrite" (at `frame`, on the targeted tracks),
    // "placeOnTop" (at `frame`, on the first track above every clip in the
    // way), "appendAbove" (after the topmost clip under `frame`, one track
    // up) or "append" (at the sequence's end). Returns the placed clips.
    Q_INVOKABLE QVariantList dropEdit(const QString &zone, const QString &path, qint64 frame, qint64 inUs = -1,
                                      qint64 outUs = -1, int streams = 0);
    // Timeline's "Insert and overwrite sequences as nests or individual
    // clips": on (the default) a sequence goes in as one nested clip, off
    // as its own clips.
    Q_PROPERTY(bool nestSequences MEMBER m_nestSequences NOTIFY nestSequencesChanged)
    Q_INVOKABLE int addTitle(qint64 frame, const QString &text, qint64 frames = -1);
    // New Item: a synthetic clip with the dialog's settings (Clip::item).
    Q_INVOKABLE QVariantList addSynthetic(const QString &kind, qint64 frame, qint64 frames, const QVariantMap &item = {});
    // Re-editing one (double-clicking a counting leader): its settings, on
    // it and on the clips linked to it.
    Q_INVOKABLE bool setItemSettings(int id, const QVariantMap &item);
    Q_INVOKABLE QVariantMap slidePreview(int id) const;
    Q_INVOKABLE bool slideClip(int id, qint64 delta);
    Q_INVOKABLE bool rateStretch(int id, bool head, qint64 delta);
    Q_INVOKABLE bool setAudioLevel(const QVariantList &ids, double db, bool relative);
    Q_INVOKABLE double peakDb(int id) const;
    // Audio Gain's peak on a worker: the loudest of the clips `ids` and of
    // the master clips `paths` (with their gain); peakMeasured(token, dB).
    Q_INVOKABLE int measurePeakLater(const QVariantList &ids, const QStringList &paths);
    // A gesture (a mouse press to its release; main.cpp watches for them):
    // every edit made inside it is one undo step.
    Q_INVOKABLE void beginGesture();
    Q_INVOKABLE void endGesture();
    bool inGesture() const { return m_gesture != 0; }
    // Atomic batch editing (used by edit.batch / CLI bulk edits): coalesces
    // many Timeline::edit() mutations into a single StateCommand and a single
    // UI/model update on endBatch(), preventing UI lag during AI bursts.
    void beginBatch(const QString &label = {});
    void endBatch();
    void flushBatch();
    bool inBatch() const { return m_batchDepth > 0; }
    // Audio Gain on master clips (the Project panel): a master Amplify
    // named Audio Gain, so every instance of the media plays at that gain;
    // relative adds to what it had. 0 dB set removes it.
    Q_INVOKABLE bool setMasterAudioGain(const QStringList &paths, double db, bool relative);
    Q_INVOKABLE double masterAudioGain(const QString &path) const;
    // The loudest sample in the whole file, in dB (-96 when silent).
    Q_INVOKABLE double mediaPeakDb(const QString &path) const;
    // `mirror` (a drag): the linked other kind moves `rows` the other way,
    // as in Premiere (video V1 -> V2 takes its audio A1 -> A2).
    Q_INVOKABLE bool moveClips(const QVariantList &ids, qint64 frames, int rows, bool mirror = false);
    // Alt-drag: copies of the clips, moved by `frames` and `rows`.
    Q_INVOKABLE bool duplicateClips(const QVariantList &ids, qint64 frames, int rows);
    // Ctrl-drag: an insert edit at the drop point, pushing later clips on
    // the receiving tracks right; with `copy` the originals stay.
    Q_INVOKABLE bool insertMoveClips(const QVariantList &ids, qint64 frames, int rows, bool copy);
    // Ctrl+Alt-drag, Premiere's rearrange edit: the clips are extracted
    // (the gap closes on their tracks) and inserted where they're dropped,
    // so a clip dropped past its neighbor swaps places with it.
    Q_INVOKABLE bool rearrangeClips(const QVariantList &ids, qint64 frames, int rows);
    Q_INVOKABLE bool nudgeSelection(qint64 frames);
    // `alone`: just this clip, not its linked partners (Alt on the edge).
    Q_INVOKABLE bool trimClip(int id, bool head, qint64 delta, bool ripple = false, bool alone = false);
    Q_INVOKABLE QVariantMap selectionTrimLimits(int id, bool head) const;
    Q_INVOKABLE bool trimSelection(int id, bool head, qint64 delta);
    // A roll's reach as {min, max} frames, from both clips' handles; {}
    // when there's no neighbour to roll against.
    Q_INVOKABLE QVariantMap rollLimits(int id, bool head) const;
    // Live Ripple Edit: the clips a ripple trim of `id`'s edge moves along,
    // as {clip id: true}; found once when the drag starts (a one-frame trial
    // on a copy), so the timeline can show them moving with the drag.
    Q_INVOKABLE QVariantMap rippleFollowers(int id, bool head) const;
    // Trims an audio clip's head or tail to a sample: `sourceSec` seconds
    // into its media. The frame edge moves to the frame holding that
    // sample and the sound starts (or stops) on it; linked clips stay put.
    // Normal-speed audio only; false when the edge can't go there.
    Q_INVOKABLE bool trimAudioToSample(int id, bool head, double sourceSec);
    // [head, tail]: where a clip's sound starts and stops, in fractional
    // sequence frames (its sample-accurate edges, else its frame edges).
    Q_INVOKABLE QVariantList clipAudioEdges(int id) const
    {
        const Clip *clip = m_state.find(id);
        if (!clip)
            return {};
        const auto [head, tail] = clip->audioEdges(m_state.fps());
        return {head, tail};
    }
    Q_INVOKABLE bool rollEdit(int id, bool head, qint64 delta);
    // A transition's box dragged along: the cut and its transition move
    // together (a rolling edit); a drag's steps merge into one undo step.
    Q_INVOKABLE bool rollTransitionCut(int id, bool head, qint64 delta);
    // The edit point nearest `frame` on `track` (-1: the video target):
    // {frame, outgoing, incoming} with clip ids, 0 where there's no clip.
    Q_INVOKABLE QVariantMap editPointAt(qint64 frame, int track = -1) const;
    // Trim an edit point: mode "roll", "out" (ripple the outgoing tail) or
    // "in" (ripple the incoming head), by `delta` frames.
    Q_INVOKABLE bool trimEdit(int outgoing, int incoming, const QString &mode, qint64 delta);
    // Whether trimEdit would change anything (dynamic trimming finds how far it can go).
    Q_INVOKABLE bool canTrimEdit(int outgoing, int incoming, const QString &mode, qint64 delta) const;
    Q_INVOKABLE bool slipClips(const QVariantList &ids, qint64 delta);
    // The out-of-sync badge's menu: Move into Sync slides the clip back
    // into line with its linked partner; Slip into Sync keeps it in place
    // and slips its source instead. The partner stays put.
    Q_INVOKABLE bool moveIntoSync(int id);
    // Clip > Rotate 90° Clockwise / Counterclockwise and Flip Horizontal /
    // Vertical, without Effect Controls: Motion's rotation turns (keys
    // and all); a flip adds the Flip effect, or takes it off again.
    Q_INVOKABLE bool rotateClips(const QVariantList &ids, double degrees);
    // Ken Burns: Motion keys from the clip's first frame to its last that
    // slowly zoom ("zoomIn", "zoomOut") or pan across ("panLeft", "panRight",
    // "panUp", "panDown": the way the view travels) a photo or any clip.
    Q_INVOKABLE bool kenBurns(const QVariantList &ids, const QString &style);
    Q_INVOKABLE bool flipClips(const QVariantList &ids, bool horizontal);
    Q_INVOKABLE bool slipIntoSync(int id);
    Q_INVOKABLE bool splitClip(int id, qint64 frame);
    // The clip alone, not its linked partner (the Razor with Alt).
    Q_INVOKABLE bool splitClipOnly(int id, qint64 frame);
    // Add Edit: the selected clips, else the targeted tracks' (Premiere's
    // Ctrl+K); allTracks cuts every track (Ctrl+Shift+K, Shift-click razor).
    Q_INVOKABLE bool splitAt(qint64 frame, bool allTracks = false);
    Q_INVOKABLE bool deleteSelection(bool ripple);
    Q_INVOKABLE bool rippleDeleteGap(int track, qint64 frame);
    // The empty span around frame on track, bounded by its neighbouring
    // clips: {start, end}, or an empty map over a clip or past the last one.
    Q_INVOKABLE QVariantMap gapAt(int track, qint64 frame) const;
    Q_INVOKABLE bool liftInOut(bool extract);
    // With `useSelection` and clips of that kind selected, at every cut of
    // those (Apply Default Transitions to Selection, and Apply Video or
    // Audio Transition on its kind alone); otherwise at the cut nearest
    // `frame` on the targeted tracks, as a double-click in Effects.
    Q_INVOKABLE bool addTransition(qint64 frame, bool video, bool audio, const QString &type = {}, qint64 frames = -1,
                                   bool useSelection = true);
    Q_INVOKABLE bool applyTransitionToClip(int id, qint64 frame, const QString &type, qint64 frames = -1);
    Q_INVOKABLE bool removeTransitions();
    Q_INVOKABLE bool setClipTransition(int id, bool head, qint64 frames, const QString &type);
    // A fade handle dragged on one of several selected clips: each takes the
    // same fade in (or out) of `type`, 0 frames clearing it; where two of
    // them meet, the cut cross-fades. Merges with the drag's other steps.
    Q_INVOKABLE bool setClipFades(const QVariantList &ids, bool head, qint64 frames, const QString &type);
    // A transition's custom setting, for both clips at the cut; an undefined
    // value restores the default.
    Q_INVOKABLE bool setClipTransitionSetting(int id, bool head, const QString &key, const QVariant &value);
    // Center X and Y together (the handle on the A and B preview), one undo step.
    Q_INVOKABLE bool setClipTransitionCenter(int id, bool head, double x, double y);
    Q_INVOKABLE QVariantList transitionSettings(const QString &type) const;
    // The curve a transition runs along, as `points` + 1 heights from 0 to
    // 1: a video transition's progress through Ease In and Ease Out (in
    // percent), an audio one's incoming gain (the outgoing side mirrors
    // it). Effect Controls' Curve Graph and the timeline's box draw it.
    Q_INVOKABLE QVariantList transitionCurve(const QString &type, double easeIn, double easeOut, int points) const;
    // Whether Ease In and Ease Out apply to it, and their value when not set.
    Q_INVOKABLE bool transitionEases(const QString &type) const;
    Q_INVOKABLE double transitionEaseDefault(const QString &type) const;
    // Frames of a clip's transition before its cut (see transitionLead()).
    Q_INVOKABLE qint64 transitionLead(int id, bool head) const;
    // The media a transition between two clips needs past each clip's edge
    // and what the clips have ({frames, lead, outgoing: {name, needed,
    // available, repeated}, incoming: {...}}), for Effect Controls' handle
    // diagram and the Insufficient Media warning; empty for a transition on
    // one clip.
    Q_INVOKABLE QVariantMap transitionHandles(int id, bool head) const;
    // Insufficient media under a transition: {start, end}, the frames at
    // its start the incoming clip lacks (its first frame repeats) and at
    // its end the outgoing clip lacks (its last frame repeats).
    Q_INVOKABLE QVariantMap transitionShortfall(int id, bool head) const;
    // Effect Controls' A or B preview of a clip's transition `at` (0..1) of
    // its way, from the clips' own pictures when `actual`, else A and B
    // stand-ins: a PNG data URL.
    // `type` / `alignment` (0 center, 1 start, 2 end) preview a choice not
    // made yet (the Transition dialog's); empty / -1 use the clip's own.
    Q_INVOKABLE QString transitionPreview(int id, bool head, double at, bool actual, const QString &type = {}, int alignment = -1) const;
    // The same as an image://fxpreview/clip/… URL rendered on the provider's
    // worker (the Transition dialog's preview).
    Q_INVOKABLE QString transitionPreviewUrl(int id, bool head, double at, bool actual, const QString &type = {}, int alignment = -1) const;
    // The same off the GUI thread: renders on a worker that keeps its
    // decoders open (the call above opened both clips' files and decoded
    // from a keyframe on every slider step, freezing the window on long-GOP
    // media), newest request first; transitionPreviewReady() brings it back.
    Q_INVOKABLE void requestTransitionPreview(int id, bool head, double at);
    // The Effects panel's hover preview (Premiere 27): an effect or
    // transition `at` 0..1 through its animation, 192 x 108 as a PNG data
    // URL, on built-in pictures or, with `clipId`, on that clip at `frame`
    // (Preview from Source). The built-in ones are kept in a small cache.
    Q_INVOKABLE QString effectPreview(const QString &type, bool transition, int clipId, qint64 frame, double at) const;
    // The same as an image://fxpreview/clip/… URL: the composite runs on the
    // provider's worker, not here (EffectsPanel's Preview from Source).
    Q_INVOKABLE QString effectPreviewUrl(const QString &type, bool transition, int clipId, qint64 frame, double at) const;
    static QImage renderEffectPreviewJob(const QString &token);
    static QImage clipEffectPreview(SequenceSet set, const QString &type, bool transition, int clipId, qint64 frame, double at, QSize size);
    // The built-in preview alone (bars for effects, letter A and B frames
    // for transitions) at `size`: thread-safe, for image://fxpreview.
    static QImage builtInPreview(const QString &type, bool transition, double at, QSize size);
    Q_INVOKABLE bool setSpeed(const QVariantList &ids, double speed, bool reverse, bool ripple);
    // Speed/Duration's Pitch (Premiere 27): the audio of these clips (and
    // the audio linked to them) shifted by `semitones` through a Pitch
    // Shifter, added when missing and taken off at 0; one undo step.
    Q_INVOKABLE bool setClipPitch(const QVariantList &ids, double semitones);
    // The pitch shift the first of these clips' audio has, in semitones.
    Q_INVOKABLE double clipPitch(const QVariantList &ids) const;
    Q_INVOKABLE bool setClipValue(const QVariantList &ids, const QString &key, const QVariant &value);
    Q_INVOKABLE bool setLinked(bool linked);
    Q_INVOKABLE bool setTrackFlag(int track, const QString &flag, const QVariant &value);
    // Toggle Mute / Solo / Track Output for All Targeted Tracks: `flag` on
    // the targeted tracks of a kind, turned on unless all of them have it
    // already. One undo step.
    Q_INVOKABLE bool toggleTargetedFlag(bool video, const QString &flag);
    // Track heights are how I look at the sequence, not edits: they save
    // with the project but stay out of undo.
    Q_INVOKABLE void setTrackHeight(int track, int height);
    // Audio Track Mixer: insert effects in five slots per track, and
    // volume/pan automation.
    // [{slot, type, name, enabled, params, strings}], each param's value at
    // sequence frame `frame` and whether it's automated.
    Q_INVOKABLE QVariantList trackEffects(int track, double frame = 0) const;
    // The channels an audio effect takes in and gives out, {in, out}, for
    // the "In: 2 | Out: 2" footers: a clip's effect when `clipId` is set
    // (`index` into its effects), else track `track`'s insert `index`.
    Q_INVOKABLE QVariantMap effectChannels(int clipId, int track, int index) const;
    Q_INVOKABLE bool setTrackEffect(int track, int slot, const QString &type); // empty type clears the slot
    Q_INVOKABLE bool setTrackEffectEnabled(int track, int slot, bool enabled);
    // Dragging an insert in the Audio Track Mixer: the effect at
    // `fromTrack`/`fromSlot` moves (or with `copy`, a copy goes) to
    // `toTrack`'s `toSlot`, keeping its settings and automation; the chain
    // closes up behind it. A full target track (five inserts) refuses a
    // copy or a move from another track. One undo step.
    Q_INVOKABLE bool moveTrackEffect(int fromTrack, int fromSlot, int toTrack, int toSlot, bool copy);
    Q_INVOKABLE bool setTrackEffectParam(int track, int slot, const QString &key, double value);
    // Several values at once (a preset), as one undo step.
    Q_INVOKABLE bool setTrackEffectParams(int track, int slot, const QVariantMap &values, const QString &undoText = QString());
    Q_INVOKABLE bool setTrackEffectString(int track, int slot, const QString &key, const QString &value); // a file an effect reads
    // Effect chains: a track's inserts as JSON (static values; track
    // automation stays with the track), a clip's audio effects (not the
    // intrinsic Volume, Channel Volume and Panner) the same way, and a chain
    // pasted onto a track, replacing its inserts or filling the free slots
    // (five at most). Keys a clip effect had are dropped on a track.
    Q_INVOKABLE QJsonArray trackEffectsJson(int track) const;
    Q_INVOKABLE QJsonArray clipAudioEffectsJson(int id) const;
    Q_INVOKABLE bool pasteTrackEffects(int track, const QJsonArray &effects, bool replace);
    Q_INVOKABLE bool setTrackAutomation(int track, const QString &mode);
    // Writes a volume ("volume", dB) or pan ("pan") automation point at `frame`.
    Q_INVOKABLE bool writeTrackAutomation(int track, const QString &key, double value, qint64 frame);
    // Preferences > Audio > Automation Keyframe Optimization: drop points
    // that sit on the line between their neighbors, and points closer than
    // `minIntervalMs` to the one before (0 is off).
    void setAutomationThinning(bool linear, int minIntervalMs) { m_thinLinear = linear; m_thinIntervalMs = minIntervalMs; }
    static void writeThinned(Param &param, double frame, double value, bool linear, double tolerance, double minFrames);
    Q_INVOKABLE bool clearTrackAutomation(int track, qint64 frame = 0);
    // Writes an automation point for an insert effect's parameter.
    Q_INVOKABLE bool writeTrackEffectAutomation(int track, int slot, const QString &key, double value, qint64 frame);
    // Safe During Write: `id` is "volume", "pan" or "fx:<slot>:<key>"; the
    // Mix track (kMasterBus) has its volume only.
    Q_INVOKABLE bool trackSafe(int track, const QString &id) const;
    Q_INVOKABLE bool setTrackSafe(int track, const QString &id, bool on);
    Q_INVOKABLE QVariantList trackValues(qint64 frame) const; // [{index, volume, pan, automated}]
    Q_INVOKABLE QVariantList audioEffectCatalog() const;
    // Audio Studio. Loudness of a clip as it plays (its effects, not its
    // volume), in LUFS, approximated by K-weighting and 400 ms gated blocks.
    Q_INVOKABLE double measureLoudness(int id);
    // measureLoudness off the GUI thread: a long clip mixes for a few hundred
    // milliseconds. loudnessMeasured() answers the latest request only.
    Q_INVOKABLE void measureLoudnessLater(int id);
    // Noise Reduction's Get Noise Profile: listens to clip `id` (through the
    // effects before slot `index`) between the In and Out points, or over
    // the whole clip when they don't cover part of it, and stores the noise
    // spectrum in that effect as one undo step. Returns the seconds heard,
    // 0 when there was nothing to learn from. On a DeHummer it learns the
    // hum instead: 50 or 60 Hz and how many harmonics stand out.
    Q_INVOKABLE double captureNoiseProfile(int id, int index);
    // The same with the render and analysis on a worker; the edit lands on
    // the GUI thread, then noiseProfileCaptured(id, index, seconds heard;
    // 0 when nothing was captured).
    Q_INVOKABLE bool captureNoiseProfileLater(int id, int index);
    // Sets each clip's volume so it plays at `target` LUFS; returns how many.
    Q_INVOKABLE int matchLoudness(const QVariantList &ids, double target);
    // The same, measured on a worker; loudnessMatched(count) when applied.
    Q_INVOKABLE void matchLoudnessLater(const QVariantList &ids, double target);
    // Music and ambience dip under dialogue: volume keyframes `reduceDb`
    // down wherever a dialogue clip plays, fading over `fadeFrames`.
    // Audio Studio's Duration > Remix: makes a music clip `frames` long
    // by cutting it where it jumps to a moment that sounds the same, with a
    // short crossfade over the join. False (with a message) when the clip
    // can't take it: sped up, too short, or with no room to grow.
    // `segments` (1-4) splits the change over that many cuts; `variation`
    // picks another ranked first cut (0 the best). Each seam gets a clip
    // marker "Remix" with how well the two sides match, so the cuts can be
    // checked by ear. Runs on the calling thread (tests, the command line).
    Q_INVOKABLE bool remix(int id, qint64 frames, int segments = 1, int variation = 0);
    // The same, the listening done on a worker thread; remixFinished says
    // how it went and how many variations the music offered. A newer call
    // replaces one still listening, and an edit to the clip meanwhile
    // drops the result.
    Q_INVOKABLE void remixAsync(int id, qint64 frames, int segments, int variation);
    Q_INVOKABLE bool remixBusy() const { return m_remixBusy; }
    // Audio Studio's Ducking: dips the clips' volume wherever a clip of
    // a type in `against` plays ("dialogue", "music", "sfx", "ambience",
    // "" for untagged). With a sensitivity (0-10) it listens to them and
    // dips only where they're loud enough, more often the higher it is.
    // With `autoUpdate` (Premiere 27's Auto-update keyframes) the clips
    // keep these settings and their dips are drawn again inside every
    // later edit that adds, moves, trims, mutes or retags what they duck
    // under; ducking again without it, or Clear Auto Ducking, stops that.
    Q_INVOKABLE int duck(const QVariantList &ids, double reduceDb, int fadeFrames,
                         const QStringList &against = {"dialogue"}, double sensitivity = -1, bool autoUpdate = false);
    Q_INVOKABLE int clearAutoDuck(const QVariantList &ids);
    // Whether a clip keeps auto-updating ducking settings.
    Q_INVOKABLE bool autoDucked(int id) const;
    // Envelope follower to automation: the selected audio clip on the top
    // track is the key; every other selected audio clip gets volume keys
    // from its smoothed loudness, dipping by up to amountDb where the key
    // is loud (invert false) or where it is quiet (invert true).
    Q_INVOKABLE int followEnvelope(const QVariantList &ids, double amountDb, bool invert, int releaseFrames = 6);
    // Clip > Separate Crosstalk: two or more dialogue mics recorded at
    // once each pick up the other speakers. Wherever another mic is
    // `marginDb` louder than this one (and someone is speaking), this
    // one's volume dips `reduceDb`, with `fadeFrames` fades, as volume
    // keyframes (replacing any it had). Returns how many clips it changed.
    Q_INVOKABLE int separateCrosstalk(const QVariantList &ids, double reduceDb = 18, double marginDb = 6, int fadeFrames = 2);
    // separateCrosstalk() and followEnvelope() with the level analysis (a
    // decode of every clip) on a worker; the edit lands on the GUI thread,
    // then levelEditDone(count).
    Q_INVOKABLE bool separateCrosstalkLater(const QVariantList &ids, double reduceDb = 18, double marginDb = 6, int fadeFrames = 2);
    Q_INVOKABLE bool followEnvelopeLater(const QVariantList &ids, double amountDb, bool invert, int releaseFrames = 6);
    // The frames (indexes into the level lists, which line up) where mic
    // `index` hears crosstalk: another mic is `marginDb` louder and above
    // `floorDb`. Runs shorter than `minFrames` are dropped and gaps
    // shorter than `fillFrames` closed, so it doesn't flutter.
    static QVector<QPair<int, int>> crosstalkSpans(const QVector<QVector<float>> &levelsDb, int index, double marginDb,
                                                   double floorDb = -45, int minFrames = 3, int fillFrames = 6);
    // A stereo clip becomes two: left on its track, right on the next audio track.
    Q_INVOKABLE bool breakoutToMono(int id, int channels = 0);
    // Multichannel mono media as stereo clips: channels 1+2, 3+4..., each
    // pair on its own stereo track (an odd last channel stays mono).
    Q_INVOKABLE bool breakoutToStereoPairs(int id, int channels);
    // Multi-camera: a source sequence from media, one camera per video track,
    // lined up by their In points or by their sound. Returns its id.
    Q_INVOKABLE int createMulticam(const QStringList &paths, const QString &name, bool syncByAudio);
    // The same with the sound compared on a worker; multicamReady(id, 0
    // when it couldn't be made) once the sequence is in.
    Q_INVOKABLE bool createMulticamLater(const QStringList &paths, const QString &name, bool syncByAudio);
    // The cameras of a multicam clip and where each is at `frame`:
    // [{angle, name, path, us}] (us < 0 where that camera has no picture).
    Q_INVOKABLE QVariantList multicamAngles(int id, qint64 frame) const;
    // Cut to `angle` at `frame`: splits the multicam clip there (unless at
    // its start) and switches the part from `frame` on.
    Q_INVOKABLE bool switchAngle(int id, qint64 frame, int angle);
    // Clip > Multi-Camera > Enable: off, a multicam nest shows every camera
    // composited like any nest; on again, the angle it had.
    Q_INVOKABLE bool setMulticamEnabled(const QVariantList &ids, bool on);
    Q_INVOKABLE bool multicamEnabled(int id) const;
    Q_INVOKABLE bool isMulticamClip(int id) const;
    // Flatten: each multicam clip becomes the clips of its showing camera
    // (and the sound it plays), so the edit no longer needs the source.
    Q_INVOKABLE int flattenMulticam(const QVariantList &ids);
    Q_INVOKABLE int multicamClipAt(qint64 frame) const; // on the video target, else the topmost
    // Submix tracks: buses addressed as 1000 + index in the calls above.
    Q_PROPERTY(QVariantList submixes READ submixes NOTIFY tracksChanged)
    QVariantList submixes() const;
    Q_INVOKABLE int addSubmix();
    Q_INVOKABLE bool removeSubmix(int index);
    Q_INVOKABLE bool setTrackSend(int track, int slot, int target, double level, bool preFader);
    Q_INVOKABLE QVariantList trackSends(int track) const;     // [{type, name, category}] for the slot menus
    Q_INVOKABLE void setTrackHeights(int kind, int height); // kind: 0 video, 1 audio, 2 all
    Q_INVOKABLE bool setMasterVolume(double db);
    Q_INVOKABLE bool addTrack(bool video);
    // Add Tracks dialog: counts, and after which track of the kind (0
    // before the first, a large number after the last).
    // submixAfter: where the submixes go among those there (0 before the
    // first, n after the n-th; -1 after the last); submixKind as audioKind.
    Q_INVOKABLE bool addTracks(int videoCount, int videoAfter, int audioCount, int audioAfter, int submixCount, const QString &audioKind = {},
                               int submixAfter = -1, const QString &submixKind = {});
    // Delete Tracks: these tracks with their clips (one of each kind stays).
    Q_INVOKABLE bool deleteTracks(const QVariantList &tracks);
    Q_INVOKABLE bool deleteEmptyTracks();
    // The track header's keyframe button: "" clip keyframes, "track", "none".
    // A way of looking, like track heights: saved but not undone.
    Q_INVOKABLE void setTrackKeyframes(int track, const QString &mode);
    // Shift-click on a header button: every track of the kind at once.
    Q_INVOKABLE bool setSyncLockAll(bool video, bool on);
    Q_INVOKABLE bool setFlagAll(bool video, const QString &flag, bool on);
    // Through edits: join those touching `ids` (every one when empty).
    Q_INVOKABLE bool joinThroughEdits(const QVariantList &ids);
    Q_INVOKABLE int throughEditCount(const QVariantList &ids) const;
    // Work area bar; -1 follows the sequence's start or end.
    Q_PROPERTY(qint64 workIn READ workIn NOTIFY workAreaChanged)
    Q_PROPERTY(qint64 workOut READ workOut NOTIFY workAreaChanged)
    qint64 workIn() const { return m_state.workIn; }
    qint64 workOut() const { return m_state.workOut; }
    Q_INVOKABLE bool setWorkArea(qint64 in, qint64 out);
    // Clip markers, kept on the clip in source frames; `frame` is a sequence frame.
    Q_INVOKABLE bool addClipMarker(int id, qint64 frame);
    Q_INVOKABLE bool removeClipMarker(int id, qint64 sourceFrame);
    // Drags clip `id`'s marker at `sourceFrame` to sequence frame `to`
    // (kept inside the clip); repeated calls in one drag merge into one undo
    // step. Returns the marker's new source frame, or -1.
    Q_INVOKABLE qint64 moveClipMarker(int id, qint64 sourceFrame, qint64 to);
    // The Marker dialog on a clip marker: name, comment and color.
    Q_INVOKABLE bool editClipMarker(int id, qint64 sourceFrame, const QString &name, const QString &comment, int color);
    // The clip's markers: {frame (source), at (sequence frame), name, comment, color}.
    Q_INVOKABLE QVariantList clipMarkerList(int id) const;
    // Track keyframes in the timeline: the volume ("volume") or pan ("pan")
    // automation points of a track, [{frame, value}], and taking one away.
    Q_INVOKABLE QVariantList trackAutomationKeys(int track, const QString &key) const;
    Q_INVOKABLE bool removeTrackAutomationKey(int track, const QString &key, double frame);
    Q_INVOKABLE bool moveTrackAutomationKey(int track, const QString &key, double fromFrame, double toFrame, double value);
    // Source patching on or off per kind (Ctrl+Alt+0 / Ctrl+Alt+9, Alt-click
    // the patch): Insert and Overwrite leave an unpatched kind out.
    Q_PROPERTY(bool videoPatched READ videoPatched WRITE setVideoPatched NOTIFY targetsChanged)
    Q_PROPERTY(bool audioPatched READ audioPatched WRITE setAudioPatched NOTIFY targetsChanged)
    bool videoPatched() const { return m_videoPatched; }
    bool audioPatched() const { return m_audioPatched; }
    void setVideoPatched(bool on) { if (on != m_videoPatched) { m_videoPatched = on; emit targetsChanged(); } }
    void setAudioPatched(bool on) { if (on != m_audioPatched) { m_audioPatched = on; emit targetsChanged(); } }
    Q_INVOKABLE bool removeTrack(int track);
    Q_INVOKABLE bool toggleMarker(qint64 frame);
    Q_INVOKABLE bool addMarker(qint64 frame);
    Q_INVOKABLE bool editMarker(qint64 frame, qint64 newFrame, qint64 duration, const QString &name,
                                const QString &comment, int color);
    Q_INVOKABLE bool removeMarker(qint64 frame);
    // Marker types (Comment, Chapter, Segmentation, Web Link, Flash Cue);
    // a Web Link carries a URL and a frame target.
    Q_INVOKABLE bool setMarkerType(qint64 frame, const QString &type, const QString &url, const QString &target);
    // Add Chapter Marker, Add Flash Cue Marker: a marker of that type at frame.
    Q_INVOKABLE bool addTypedMarker(qint64 frame, const QString &type);
    Q_INVOKABLE bool clearMarkers();
    // Audacity label files: lines of start, end (seconds from the sequence
    // start) and text, tab-separated. Import makes a marker per label (a
    // range marker where end > start), replacing any on the same frame;
    // one undo step. Returns how many.
    Q_INVOKABLE int importLabels(const QString &path);
    // A named marker over `duration` frames (a label), one undo step.
    Q_INVOKABLE bool addLabel(qint64 frame, qint64 duration, const QString &name);
    Q_INVOKABLE bool exportLabels(const QString &path) const;
    Q_INVOKABLE int markerIndexAt(qint64 frame) const;
    Q_INVOKABLE bool setInPoint(qint64 frame);
    Q_INVOKABLE bool setOutPoint(qint64 frame);
    // Both at once, one undo step: the In/Out bar dragged on the ruler.
    Q_INVOKABLE bool setInOutRange(qint64 in, qint64 out);
    Q_INVOKABLE bool clearInOut();
    Q_INVOKABLE bool markClip(qint64 frame);
    Q_INVOKABLE bool copySelection();
    Q_INVOKABLE bool cutSelection(bool ripple);
    // With toTargets (Premiere's way, Preferences > Timeline) the copied
    // clips land on the lowest targeted track of their kind, keeping their
    // spacing across tracks; otherwise on the tracks they came from.
    Q_INVOKABLE bool paste(qint64 frame, bool insert, bool toTargets = false);
    Q_INVOKABLE bool pasteAttributes();
    // The Paste Attributes dialog: [{key, name, video}] the copied clips
    // offer (Motion, Opacity, Time Remapping, Volume, Channel Volume,
    // Panner, then each added effect), and pasting the checked ones. With
    // scaleTimes (Scale Attribute Times) keyframes stretch to the target's
    // length; without, they keep their distance from the clip's start.
    Q_INVOKABLE QVariantList clipboardAttributes() const;
    // One effect (or a few) copied in Effect Controls, then pasted onto
    // every selected clip of the same kind; copying clips clears it. And
    // the same straight from one clip to others, for an effect dragged out
    // of Effect Controls onto a clip.
    Q_INVOKABLE bool copyEffects(int clipId, const QVariantList &indices);
    Q_INVOKABLE bool hasEffectClipboard() const { return !m_effectClipboard.isEmpty(); }
    Q_INVOKABLE bool pasteEffects(const QVariantList &ids);
    Q_INVOKABLE bool applyEffectsFrom(int sourceId, const QVariantList &indices, const QVariantList &ids);
    Q_INVOKABLE bool pasteAttributesWith(const QStringList &keys, bool scaleTimes);
    // Edit > Remove Attributes: [{type, name, video}] the clips carry, and
    // taking the chosen ones off (fixed effects go back to defaults).
    Q_INVOKABLE QVariantList attributesOf(const QVariantList &ids) const;
    Q_INVOKABLE bool removeAttributes(const QVariantList &ids, const QStringList &types);
    // Media files any sequence uses, for Edit > Remove Unused.
    Q_INVOKABLE QStringList usedMedia() const;
    // Edit > Label > Select Label Group.
    Q_INVOKABLE void selectLabelGroup();
    Q_INVOKABLE bool hasClipboard() const { return !m_clipboard.isEmpty(); }
    Q_INVOKABLE void undo() { m_undo->undo(); }
    Q_INVOKABLE void redo() { m_undo->redo(); }
    Q_INVOKABLE void jumpToHistory(int index) { m_undo->setIndex(index); }

    // Effects and keyframes; `frame` is the playhead, turned into source time.
    Q_INVOKABLE bool addEffect(const QVariantList &ids, const QString &type);
    // Master clip effects (TimelineState::masterEffects), by media path, the
    // same in every sequence; each change is one undo step across them.
    Q_INVOKABLE QVariantList masterEffects(const QString &path) const;
    // A short key that changes whenever `path`'s master clip effects do
    // ("" with none): the Project panel's Source Clip Effects tiles ask again.
    Q_INVOKABLE QString masterEffectsKey(const QString &path) const;
    Q_INVOKABLE bool addMasterEffect(const QString &path, const QString &type);
    Q_INVOKABLE bool removeMasterEffect(const QString &path, int index);
    Q_INVOKABLE bool setMasterParam(const QString &path, int index, const QString &key, double value);
    Q_INVOKABLE bool setMasterEffectEnabled(const QString &path, int index, bool enabled);
    // Project panel > Disable/Enable Masterclip Effects: every master effect
    // of those media off or on.
    Q_INVOKABLE bool setMasterEffectsEnabled(const QStringList &paths, bool enabled);
    Q_INVOKABLE bool masterEffectsEnabled(const QString &path) const;
    // MasterCommand's undo and redo: the map into every sequence.
    void applyMasterEffects(const QHash<QString, QVector<Effect>> &map);
    Q_INVOKABLE bool removeEffect(int id, int index);
    Q_INVOKABLE bool moveEffect(int id, int index, int to);
    Q_INVOKABLE bool setEffectEnabled(int id, int index, bool enabled);
    // Every audio effect of the audio clips among `ids` on or off at once
    // (not Volume, Channel Volume or Panner), as one undo step; and whether
    // any of a clip's are on.
    Q_INVOKABLE bool setAudioEffectsEnabled(const QVariantList &ids, bool enabled);
    Q_INVOKABLE bool audioEffectsEnabled(const QVariantList &ids) const;
    Q_INVOKABLE bool setParam(int id, int index, const QString &key, double value, qint64 frame);
    // Several of one effect's values in one undo step.
    Q_INVOKABLE bool setParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText = QString());
    // Puppet's pins (fx_puppet.h), each one undo step: a pin put at x, y
    // (the clip's frame pixels) in the first free slot, keyed at the
    // playhead so moving it later keys it there (the slot, or 0 when all
    // are taken); a pin taken off; and the mesh's edges as Show Mesh draws
    // them, x1, y1, x2, y2 each, in frame pixels (an opaque frame of that
    // size until the clip has been drawn).
    Q_INVOKABLE int addPuppetPin(int id, int index, double x, double y, qint64 frame);
    Q_INVOKABLE bool removePuppetPin(int id, int index, int slot);
    Q_INVOKABLE QList<qreal> puppetMesh(int id, int index, qint64 frame, double frameWidth = 0, double frameHeight = 0) const;
    // Properties panel: the properties of the clips in `ids` (Motion,
    // Opacity, Volume, Panner, and graphic layers' own), each over the clips
    // that have it, with its value or `mixed` where they differ, as
    // [{type, name, clips, params:[...]}].
    // The Object Mask tool: masks the object under (fx, fy) (fractions of
    // the sequence frame) in clip `id`'s Opacity, with an ellipse or a
    // rectangle fitted to it and turned to match, as one undo step. Returns
    // the mask set ({maskShape, maskX, ...}), empty when nothing stood out.
    Q_INVOKABLE QVariantMap objectMask(int id, qint64 frame, double fx, double fy);
    // objectMask() and matchColor() with the render, segmentation or face
    // detection on a worker: objectMaskReady(id, values; {} when nothing
    // was masked) after the edit, colorMatched(id, wheel values).
    Q_INVOKABLE bool objectMaskLater(int id, qint64 frame, double fx, double fy);
    Q_INVOKABLE bool matchColorLater(int id, qint64 frame, const QString &referencePath, bool faces);
    // Program Monitor mask editing. Where clip `id`'s picture sits at
    // `frame`, in sequence pixels: {cx, cy, w, h, rotation, ax, ay}.
    Q_INVOKABLE QVariantMap layerGeometry(int id, qint64 frame) const;
    // What layerGeometry() depends on, as a short key: the clip's place,
    // speed and its effects' values but their masks' (at the clip's start,
    // plus `frame` when one of those is keyed). The mask overlay asks it on
    // every edit instead of reading the whole clip into JS.
    Q_INVOKABLE QString layerPlaceKey(int id, qint64 frame) const;
    // Some of one effect's values at `frame` (-1: the clip's start, as
    // clip() reads them), {index, values: {key: value}}; `effect` -1 or
    // gone is the clip's Opacity. Missing keys read 0.
    Q_INVOKABLE QVariantMap effectValues(int id, int effect, const QStringList &keys, qint64 frame = -1) const;
    // The Opacity mask's outline and handles in the layer's fractions:
    // {shape, outline: [{x, y}], points: [{x, y}], center: {x, y}}.
    // `w` and `h` are the layer's size (layerGeometry), so turns keep shape.
    Q_INVOKABLE QVariantMap maskOutline(int id, qint64 frame, double w = 1000, double h = 1000, int effect = -1, int mask = 1) const;
    // Picks a mask shape (1 ellipse, 2 rectangle, 3 polygon, 4 path, 0
    // none), polygons and paths starting from the box's corners.
    Q_INVOKABLE bool setMaskShape(int id, qint64 frame, int shape, int effect = -1, int mask = 1);
    // A drawn path: `points` in the layer's fractions ({x, y}, with the
    // Pen's handles as offsets: `hx, hy` out and `ix, iy` in, the in the
    // out mirrored when left out); the mask's box is fitted around them.
    // One undo step.
    Q_INVOKABLE bool setMaskPoints(int id, qint64 frame, const QVariantList &points, int shape, int effect = -1, int mask = 1);
    // Moves one polygon or path point to (u, v), layer fractions.
    Q_INVOKABLE bool moveMaskPoint(int id, qint64 frame, int point, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    // A vertex added on the mask's path where it's nearest (u, v), layer
    // fractions; an ellipse or rectangle becomes a path of points first, as
    // in Premiere. Removing one keeps at least three.
    Q_INVOKABLE bool insertMaskPoint(int id, qint64 frame, double u, double v, double w = 1000, double h = 1000, int effect = -1, int mask = 1);
    Q_INVOKABLE bool removeMaskPoint(int id, qint64 frame, int point, int effect = -1, int mask = 1);
    // Pen handles, as in Illustrator: point `point`'s in (side 0) or out
    // (side 1) handle with its tip dragged to (u, v), layer fractions.
    // `mode` 0 keeps a smooth point smooth (the other handle turns to stay
    // in line), 1 moves this handle alone (Alt), 2 pulls both out alike
    // (dragging handles out of a corner). A drag merges into one undo step.
    Q_INVOKABLE bool setMaskHandle(int id, qint64 frame, int point, int side, double u, double v, double w = 1000, double h = 1000,
                                   int effect = -1, int mask = 1, int mode = 0);
    // Alt-click a point: a smooth point becomes a corner, a corner smooth.
    Q_INVOKABLE bool convertMaskPoint(int id, qint64 frame, int point, int effect = -1, int mask = 1);
    // Mask Path keyframes (Premiere's Mask Path stopwatch): the frames of
    // the path's keys (sequence frames), its stopwatch, a key added or
    // removed at `frame`, and a key moved in time. With keys on, moving a
    // point keys the path where the playhead is; between keys the points
    // move in straight lines. An ellipse or rectangle becomes a path of
    // points when keyed, as in Premiere. Each is one undo step.
    Q_INVOKABLE QVariantList maskPathKeys(int id, int effect = -1, int mask = 1) const;
    Q_INVOKABLE bool setMaskPathAnimated(int id, qint64 frame, bool on, int effect = -1, int mask = 1);
    Q_INVOKABLE bool toggleMaskPathKey(int id, qint64 frame, int effect = -1, int mask = 1);
    Q_INVOKABLE bool moveMaskPathKey(int id, double fromFrame, double toFrame, int effect = -1, int mask = 1);
    // `effect` in the mask calls: the effect whose mask (an index; -1 for
    // Opacity's). Color Studio has one too. `mask`: which of its masks,
    // 1 to effects::kMaxMasks (Mask (1), (2)...).
    // A new mask of `shape` in the effect's first free mask (Premiere's mask
    // buttons add one); returns its number, or 0 when all are taken.
    Q_INVOKABLE int addMask(int id, qint64 frame, int shape, int effect = -1);
    // Clip-level adjustment (Premiere 26, after tracking): each value in
    // `values` as setParams would set it at `frame`, but an animated one
    // moves all its keys by the same amount, so a tracked mask shifts,
    // grows or turns as a whole. Not animated: set as usual.
    Q_INVOKABLE bool offsetParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText = {});
    // Unassigned masks (Premiere 26): the clip's Masks holder, where masks
    // drawn with no effect picked wait until assigned; -1 when it has none.
    Q_INVOKABLE int unassignedMasks(int id) const;
    // True when effect `effect` of clip `id` takes masks.
    Q_INVOKABLE bool effectTakesMasks(int id, int effect) const;
    // The toolbar mask tools: a new mask on effect `effect` (an index, or
    // -2 for an unassigned mask, the Masks holder added in the same undo
    // step), of `shape` (1 ellipse, 2 rectangle; 0 only finds the slot,
    // for the Pen to draw into) in `box` {x, y, width, height} (mask
    // percentages: center and size). {effect, slot}, or {} when full.
    Q_INVOKABLE QVariantMap drawMask(int id, int effect, qint64 frame, int shape, const QVariantMap &box = {});
    // The masks with a shape, by number ([1, 3] when (2) was deleted).
    Q_INVOKABLE QVariantList masksOf(int id, int effect = -1) const;
    // The mask's name: its own, or "Mask (n)".
    Q_INVOKABLE QString maskName(int id, int effect, int mask) const;
    // Each mask's own Track Method (0 Location, 1 and Scale, 2 Scale and
    // Rotation), kept with the mask; -1 when it hasn't one (the last
    // picked, Preferences' maskTrackMethod, applies).
    Q_INVOKABLE int maskTrackMethod(int id, int effect, int mask) const;
    Q_INVOKABLE bool setMaskTrackMethod(int id, int effect, int mask, int method);
    Q_INVOKABLE bool renameMask(int id, int effect, int mask, const QString &name);
    // Deletes the mask: every value and key of it. One undo step.
    Q_INVOKABLE bool deleteMask(int id, int effect, int mask);
    // A copy in the next free mask; returns its number.
    Q_INVOKABLE int duplicateMask(int id, int effect, int mask);
    // Copy / Paste on the mask's heading: the mask's values and keys, pasted
    // as a new mask on any masked effect.
    Q_INVOKABLE bool copyMask(int id, int effect, int mask);
    Q_INVOKABLE int pasteMask(int id, int effect);
    // Moves mask `mask` of effect `effect` to effect `toEffect` of the same
    // clip (Premiere 26's Assign to Effect, or a mask card dragged onto an
    // effect), one undo step: {effect, slot} where it landed, or {} when
    // the target takes no masks or has no room.
    Q_INVOKABLE QVariantMap moveMask(int id, int effect, int mask, int toEffect);
    // The mask card's Assign to Opacity and Assign to Blur: "opacity" or
    // "blur" (a Gaussian Blur added for it when the clip has none), or an
    // effect index. As moveMask.
    Q_INVOKABLE QVariantMap assignMask(int id, int effect, int mask, const QVariant &target);
    Q_INVOKABLE bool hasCopiedMask() const { return !m_maskClipParams.isEmpty(); }
    // Edit > Paste Mask: the copied mask onto each video clip in `ids`, on
    // the same kind of effect when the clip has it, else unassigned (the
    // Masks holder, added when needed). One undo step; how many took it.
    Q_INVOKABLE int pasteMaskOnClips(const QVariantList &ids);
    // The clip the tool works on at `frame`: a selected video clip there,
    // else the topmost one. 0 if none.
    Q_INVOKABLE int objectMaskTarget(qint64 frame) const;
    // The Color panel. An Adjustment is a Color Mode effect named Adjust 1,
    // Adjust 2... (Sequence Style 1... on the style clip); its masks are the
    // colorMask effects after it. Each call is one undo step and returns
    // the new effect's index, or -1.
    Q_INVOKABLE int addColorAdjustment(int id);
    Q_INVOKABLE bool removeColorAdjustment(int id, int index);
    // A mask on the Adjustment at `adjustment`: kind 1 Ellipse, 2
    // Rectangle (in `box` {x, y, w, h}, layer fractions, when given), 4 Pen
    // (an empty path for the Program Monitor to draw), 5 Object (the
    // object under fx, fy, fractions of the frame), 6 HSL and 7 Luminance
    // (keyed on the color under fx, fy, or a default range without one).
    // The same with the picture rendered on a worker for the object, HSL
    // and luminance picks; colorMaskAdded(id, kind, index; -1 when none).
    Q_INVOKABLE bool addColorMaskLater(int id, int adjustment, int kind, qint64 frame, double fx = -1, double fy = -1,
                                       const QVariantMap &box = {});
    bool colorMaskCheck(int id, int adjustment, qint64 *frame);
    static bool colorMaskFor(const SequenceSet &set, int id, int adjustment, int kind, qint64 frame, double fx, double fy,
                             const QVariantMap &box, Effect &mask, QString &name, QString *problem);
    int insertColorMask(int id, int adjustment, Effect mask, const QString &name);
    Q_INVOKABLE int addColorMask(int id, int adjustment, int kind, qint64 frame, double fx = -1, double fy = -1,
                                 const QVariantMap &box = {});
    int styleClipId() const { return TimelineState::kStyleClip; }

    // ---- Color Mode (colormode.cpp) ----
    // The Clip Grid: the sequence's video clips flattened into record
    // order (clips starting together stack in track order), each as
    // {id, start, end, track, name, label, path, kind, in, enabled, hidden,
    // markers, graded, groups, shot, stamp, codec, fps, width, height,
    // colorSpace}. `stamp` changes only when what the clip's thumbnail shows
    // changes (its effects, its groups', the Sequence Style's, its source).
    // Options: hidden (bool: keep disabled clips and clips on disabled
    // tracks, marked hidden), filter ("all", "selected", "graded",
    // "ungraded"), label (-1 any), sort ("sequence", "source", "date",
    // "fps", "resolution", "clipTimecode", "name", "codec", "sequenceTimecode").
    Q_INVOKABLE QVariantList clipGrid(const QVariantMap &options = {}) const;
    // Operations, at any level (a clip, a Custom Group or the Sequence
    // Style). An operation is a Color Mode effect (Adjust) or a Color Style
    // effect (Style) with its masks. Each call is one undo step.
    Q_INVOKABLE int addColorStyle(int id, const QVariantMap &preset = {});
    Q_INVOKABLE int duplicateColorOperation(int id, int index);
    // Moves the operation at `from` (with its masks) to sit before the
    // operation now at `to` (or last, for -1).
    Q_INVOKABLE bool moveColorOperation(int id, int from, int to);
    // Moves (or with `copy`, copies) an operation to another level. Masks,
    // keyframes and tracking stay only on Clip operations. Returns its
    // index there.
    Q_INVOKABLE int moveColorOperationTo(int id, int index, int targetId, bool copy = false);
    Q_INVOKABLE bool resetColorOperations(int id, const QVariantList &indexes);
    Q_INVOKABLE bool setColorOperationsEnabled(int id, const QVariantList &indexes, bool on);
    Q_INVOKABLE bool removeColorOperations(int id, const QVariantList &indexes);
    // Custom Groups: [{id (its clip id), name, members, operations}].
    Q_INVOKABLE QVariantList colorGroups() const;
    Q_INVOKABLE QVariantList colorGroupsOf(int clipId) const;
    // A new group of `ids` with an Adjust 1 operation; returns its clip id.
    Q_INVOKABLE int addColorGroup(const QString &name, const QVariantList &ids);
    Q_INVOKABLE bool renameColorGroup(int groupId, const QString &name);
    Q_INVOKABLE bool addToColorGroups(const QVariantList &groupIds, const QVariantList &ids);
    Q_INVOKABLE bool removeFromColorGroup(int groupId, const QVariantList &ids);
    Q_INVOKABLE bool removeColorGroup(int groupId);
    // Grades. copyGrade gives the clip's operations by level:
    // {clip: [effects JSON], groups: [group ids], operation (index or -1
    // for all)}. pasteGrade's modes: "replace" (the clip's operations and
    // groups become the copied ones), "append" (after its own), "clip"
    // (the group operations pasted as Clip operations, no groups),
    // "groups" (preserve group relationships: only join the copied groups).
    Q_INVOKABLE QVariantMap copyGrade(int id, int operation = -1) const;
    Q_INVOKABLE bool pasteGrade(const QVariantList &ids, const QVariantMap &grade, const QString &mode);
    // One control or zone: the params `values` set on each clip's first
    // Adjust operation (made when there is none).
    Q_INVOKABLE bool pasteColorValues(const QVariantList &ids, const QVariantMap &values, const QString &undoText);
    Q_INVOKABLE QVariantList sharedProperties(const QVariantList &ids, qint64 frame) const;
    // A short key for what the Properties panel shows of `ids` at `frame`:
    // sharedProperties(), and each clip without its effects' values (their
    // type, name, index and state only). The panel fetches the rest only
    // when the key changed, so a drag on a value it doesn't show (Lumetri)
    // costs it a few bytes instead of the whole clip, twice, as JSON.
    Q_INVOKABLE QString propertiesKey(const QVariantList &ids, qint64 frame) const;
    // Properties' mask cards (Premiere 26): every mask on clip `id`, on any
    // effect or unassigned, with its values at `frame`: {effect, slot,
    // name, effectName, unassigned, shape, feather, opacity, expansion,
    // blend, invert, tracked}.
    Q_INVOKABLE QVariantList maskCards(int id, qint64 frame) const;
    // Sets one of them on every clip in `ids`, as one undo step.
    Q_INVOKABLE bool setSharedProperty(const QVariantList &ids, const QString &type, const QString &key, double value, qint64 frame);
    Q_INVOKABLE bool resetSharedProperties(const QVariantList &ids, const QString &type);
    // The Properties panel's keyframe button: animation of `key` on or off
    // for every clip in `ids` (on keys the value at `frame`), one undo step.
    Q_INVOKABLE bool setSharedAnimated(const QVariantList &ids, const QString &type, const QString &key, bool animated, qint64 frame);
    Q_INVOKABLE bool setSharedEffectEnabled(const QVariantList &ids, const QString &type, bool enabled);
    // Properties' White Balance Selector: sets the selected clips' Color
    // Mode Temperature and Tint so the picked color reads neutral, one undo step.
    Q_INVOKABLE bool whiteBalanceColorMode(const QVariantList &ids, const QColor &picked, qint64 frame);
    // Lumetri's Apply Match: the color wheels that bring clip `id` at
    // `frame` to the look of the reference frame saved at `referencePath`
    // (colormatch.h); with `faces`, skin tones lead.
    Q_INVOKABLE QVariantMap matchColor(int id, qint64 frame, const QString &referencePath, bool faces);
    // Mask Path tracking on clip `id`'s opacity mask from `frame`: one frame
    // or on to the clip's edge (`all`), forward (direction 1), backward
    // (-1) or both (0: back to the start, then on to the end), by method 0
    // Location, 1 Location and Scale, 2 Location, Scale and Rotation, or
    // masktrack::kFlagged | any mix of Position, Scale and Rotation bits.
    // Runs in the background and keys what it tracks on every frame in one
    // undo step.
    Q_INVOKABLE bool trackMask(int id, qint64 frame, int direction, bool all, int method, int effect = -1, int mask = 1);
    Q_INVOKABLE void cancelMaskTracking() { *m_maskCancel = true; }
    bool maskTracking() const { return m_maskTracking; }
    double maskTrackProgress() const { return m_maskProgress; }
    qint64 maskTrackFrame() const { return m_maskFrame; }
    Q_INVOKABLE bool setAnimated(int id, int index, const QString &key, bool animated, qint64 frame);
    Q_INVOKABLE bool toggleKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool setString(int id, int index, const QString &key, const QString &value);
    // A color string: with keys (its stopwatch on), a key at `frame`, as
    // any keyframed value; without, the fixed color.
    Q_INVOKABLE bool setColor(int id, int index, const QString &key, const QString &value, qint64 frame);
    // The color's stopwatch: on keys it at `frame` with its current color;
    // off drops the keys and keeps the color shown at `frame`.
    Q_INVOKABLE bool setColorAnimated(int id, int index, const QString &key, bool on, qint64 frame);
    Q_INVOKABLE bool removeColorKey(int id, int index, const QString &key, qint64 frame);
    Q_INVOKABLE bool resetEffect(int id, int index);
    // Surprise Me (Premiere 27): a random new look for a modern effect or
    // transition, one undo step per click.
    Q_INVOKABLE bool canSurprise(const QString &type) const;
    Q_INVOKABLE bool surpriseEffect(int id, int index, qint64 frame);
    Q_INVOKABLE bool surpriseTransition(int id, bool head);
    // Presets and templates. Keyframe times in the JSON are relative to the
    // clip's in point, so they land the same way on any clip.
    Q_INVOKABLE QJsonArray effectsJson(int id, const QVariantList &indexes) const;
    // anchor is a preset's type: "scale" stretches the keys over span (the
    // key time they covered) to fit each clip, "out" keeps them that far
    // from the clip's end, and anything else from its start.
    Q_INVOKABLE bool applyEffects(const QVariantList &ids, const QJsonArray &effects, const QString &label,
                                  const QString &anchor = {}, double span = 0);
    // `item`: values for the clip's item map (a template's name, "template").
    // `track`: explicit editable video track, or -1 to auto-place above overlapping video.
    Q_INVOKABLE int addGraphic(const QJsonArray &layers, qint64 frame, qint64 frames, const QString &name,
                               const QVariantMap &item = {}, int track = -1);
    Q_INVOKABLE bool addLayer(int id, const QString &type);
    Q_INVOKABLE qint64 nextKey(int id, qint64 frame, bool forward) const;
    // Lumetri's Look preview: the image://lookpreview id for the source
    // frame clip `id` shows at `frame` (held at its ends) through `look`,
    // "" for clips without media (titles, adjustment layers).
    Q_INVOKABLE QString lookPreviewId(int id, qint64 frame, const QString &look) const;
    // `fromFrame`/`toFrame` are sequence frames (keys sit on source time).
    Q_INVOKABLE bool moveKey(int id, int index, const QString &key, double fromFrame, double toFrame, double value);
    // Shifts every listed keyframe ({clipId, index, key, frame}) by delta
    // timeline frames as one undo step, clamped so none leaves its clip.
    // Returns the delta actually applied.
    Q_INVOKABLE double moveKeys(const QVariantList &keys, double delta);
    Q_INVOKABLE bool setKeyInterpolation(int id, int index, const QString &key, double frame, int interpolation);
    // Effect Controls graphs (timelinekeys.cpp). A property sampled over
    // its clip: {frames, values, velocities (per second), min, max, vmin,
    // vmax, keys: [{frame, value, interpolation, spatial, handles, inSpeed,
    // inInfluence, outSpeed, outInfluence}]}; speeds per sequence frame.
    // Sampled over frames [from, from + length) of the sequence (clipped to
    // the clip), the zoomed view a graph draws; length <= 0: the whole clip.
    Q_INVOKABLE QVariantMap paramGraph(int id, int index, const QString &key, int samples, double from = 0, double length = 0) const;
    Q_INVOKABLE bool setKeyHandles(int id, int index, const QString &key, double frame, double inSpeed,
                                   double inInfluence, double outSpeed, double outInfluence, int interpolation = -1);
    Q_INVOKABLE bool setKeySpatial(int id, int index, const QString &key, double frame, int spatial);
    // The motion path's handle at the key at `frame` (the one leaving it when
    // `outHandle`) to (x, y) in sequence pixels: the key turns Bezier, its
    // other handle in line unless `broken`.
    Q_INVOKABLE bool moveMotionHandle(int id, double frame, bool outHandle, double x, double y, bool broken);
    // Rove Across Time on the key at `frame` of each of `keys` (a pair's
    // halves together), as one step; the first and last keys can't rove.
    Q_INVOKABLE bool setKeyRove(int id, int index, const QStringList &keys, double frame, bool rove);
    // Ctrl-click on a keyframe: Linear becomes Auto Bezier, anything else Linear.
    Q_INVOKABLE bool toggleKeyLinear(int id, int index, const QVariantList &keys, double frame);
    // Remove Effects: every effect that isn't intrinsic, from each clip.
    Q_INVOKABLE bool removeAllEffects(const QVariantList &ids);
    // Graphics text styles: create one from a text layer (linking it), link
    // layers to one (0 unlinks), push a layer's look to its style and every
    // layer linked to it, or sync a layer back to its style.
    Q_PROPERTY(QVariantList textStyles READ textStyles NOTIFY textStylesChanged)
    QVariantList textStyles() const;
    Q_INVOKABLE int createTextStyle(int id, int index, const QString &name, qint64 frame = -1);
    Q_INVOKABLE bool setLayerTextStyle(int id, const QVariantList &indexes, int styleId);
    Q_INVOKABLE bool pushTextStyle(int id, int index, qint64 frame = -1);
    Q_INVOKABLE bool syncTextStyle(int id, int index);
    Q_INVOKABLE bool renameTextStyle(int styleId, const QString &name);
    Q_INVOKABLE bool deleteTextStyle(int styleId);
    // A style from another project (Local Styles): this project's style of
    // that name when it has the same look, else a new one (a name already
    // taken gets a number). Returns its id, 0 on failure. One undo step.
    int importTextStyle(const QString &name, const Effect &look);
    // Whether a linked layer still looks like its style.
    Q_INVOKABLE bool textStyleMatches(int id, int index) const;
    // Responsive Design - Position: pin a graphic's layer to the video frame
    // (target -1), another layer (its index) or nothing (-2), by the given
    // edges ("l", "t", "r", "b").
    Q_INVOKABLE bool pinLayer(int id, int index, int target, const QString &edges, qint64 frame);
    // Text on a path: the text layer at `index` follows the Shape layer at
    // `target` (its outline, a Pen path), or a built-in guide when `target`
    // is -1 and `kind` is "Circle", "Arc" or "Wave"; "None" puts it back on
    // a straight line. One undo step.
    Q_INVOKABLE bool setTextPath(int id, int index, const QString &kind, int target = -1);
    // Text animator presets (textpath.h): {id, name, description}. Applying
    // one replaces the text layer's animator and keys it to play from
    // `frame` (the playhead, held inside the clip) for `seconds`; "none"
    // turns the animator off. One undo step.
    Q_INVOKABLE QVariantList textAnimatorPresets() const;
    Q_INVOKABLE bool applyTextAnimator(int id, int index, const QString &preset, qint64 frame, double seconds = 1.0);
    // Layer groups: name the picked layers' group (empty ungroups), show or
    // hide every member at once, rename a group.
    Q_INVOKABLE bool groupLayers(int id, const QVariantList &indexes, const QString &name);
    Q_INVOKABLE bool setLayerGroupEnabled(int id, const QString &group, bool enabled);
    Q_INVOKABLE bool renameLayerGroup(int id, const QString &from, const QString &to);
    // How much key time the clip covers, for effect presets.
    Q_INVOKABLE double keySpan(int id) const;
    // Graphics and Titles (timelinegraphics.cpp), on a graphic's layers by
    // effect index. Arrange: "front", "forward", "backward", "back";
    // returns the layer's new index, or -1.
    Q_INVOKABLE int arrangeLayer(int id, int index, const QString &how);
    // Align "left", "hcenter", "right", "top", "vcenter", "bottom" (one
    // layer to the video frame, several to their combined box) and
    // "distributeH", "distributeV" (three or more, even gaps).
    Q_INVOKABLE bool alignLayers(int id, const QVariantList &indexes, const QString &how, qint64 frame);
    // A credit roll's speed in sequence pixels a second (its distance over
    // the time between preroll and postroll), 0 without a roll; setting it
    // changes the graphic's length.
    Q_INVOKABLE double rollSpeed(int id) const;
    // A credit roll's travel for the Program Monitor's Document View
    // scroll bar: {start, end} (sequence frames between preroll and
    // postroll) and, with `measure`, `view`: the share of the whole roll
    // one frame shows (0..1). Measuring lays the text out (about 11 ms for
    // 200 lines), so the bar asks for it only when the pointer reaches it.
    // Empty without a roll.
    Q_INVOKABLE QVariantMap rollRange(int id, bool measure = false) const;
    // Data-driven graphics (datatemplate.h). A spreadsheet's header, column
    // types and rows: {columns, types, rows, error}.
    Q_INVOKABLE QVariantMap readDataTable(const QString &path) const;
    // The graphic's fields [{name, kind, value, column}]: `column` is the
    // spreadsheet column linked to it, empty when it's free to edit.
    Q_INVOKABLE QVariantList templateFields(int id) const;
    Q_INVOKABLE bool setTemplateField(int id, const QString &field, const QString &value);
    // Links a spreadsheet: row `row` fills the fields its columns map to
    // (`mapping` field -> column, else columns named like the fields); an
    // empty path unlinks. One undo step.
    Q_INVOKABLE bool linkDataTable(int id, const QString &path, int row, const QVariantMap &mapping = {});
    // One copy of the graphic per row after it on its track, each filled
    // from its row; returns how many. One undo step.
    Q_INVOKABLE int graphicsFromDataTable(int id, const QString &path, const QVariantMap &mapping = {});
    // A bar or line chart from a label column and a number column, as a new
    // graphic at `frame`; returns its id.
    Q_INVOKABLE int addDataChart(const QString &path, int labelColumn, int valueColumn, bool line, qint64 frame);
    Q_INVOKABLE bool setRollSpeed(int id, double pixelsPerSecond);
    Q_INVOKABLE QStringList fontsInUse() const;
    // Replace Fonts in Projects: every text layer and caption style using
    // `from`, in every sequence, as one undo step. Returns how many.
    Q_INVOKABLE int replaceFont(const QString &from, const QString &to);
    // Obsolete Audio Effects in every sequence (clips and tracks): how many,
    // and swapping them for their replacements in one undo step.
    Q_INVOKABLE int obsoleteAudioEffects() const;
    // Effects the project uses that this version doesn't have, in every
    // sequence (clips and tracks): {count, names} with each kind once. They
    // stay in the project but draw and play as nothing.
    Q_INVOKABLE QVariantMap missingEffects() const;
    Q_INVOKABLE int replaceObsoleteAudioEffects();
    // Caption tracks and styles (captions.cpp). `captions` lists the active
    // track's captions; styles are maps as captionStyleToJson writes them.
    Q_PROPERTY(QVariantList captionTracks READ captionTracks NOTIFY captionTracksChanged)
    Q_PROPERTY(int activeCaptionTrack READ activeCaptionTrack NOTIFY captionTracksChanged)
    Q_PROPERTY(QVariantList captionStyles READ captionStyles NOTIFY captionStylesChanged)
    QVariantList captionTracks() const;
    int activeCaptionTrack() const { return m_state.activeCaptionTrack; }
    QVariantList captionStyles() const;
    Q_INVOKABLE int addCaptionTrack(const QString &name, const QString &format = QString(), const QString &stream = QString());
    // {maxChars, maxLines, sidecar, streams} for a caption standard.
    Q_INVOKABLE QVariantMap captionFormatInfo(const QString &format) const;
    Q_INVOKABLE bool removeCaptionTrack(int index);
    Q_INVOKABLE bool renameCaptionTrack(int index, const QString &name);
    Q_INVOKABLE bool setActiveCaptionTrack(int index);
    Q_INVOKABLE bool activateCaptionTrack(int step); // next (1) or previous (-1), wrapping
    Q_INVOKABLE int newCaptionStyle(const QString &name, const QVariantMap &values);
    Q_INVOKABLE bool updateCaptionStyle(int id, const QVariantMap &values);
    Q_INVOKABLE bool deleteCaptionStyle(int id);
    Q_INVOKABLE bool setCaptionTrackStyle(int index, int styleId);
    // A caption track's eye: drawn with the active one (several languages at once).
    Q_INVOKABLE bool setCaptionTrackShown(int index, bool shown);
    // Track Style > Apply to Every Track: one style for all caption tracks.
    Q_INVOKABLE bool setStyleOnAllCaptionTracks(int styleId);
    Q_INVOKABLE bool setCaptionsStyle(const QVariantList &ids, int styleId); // 0: back to the track's
    Q_INVOKABLE QVariantMap captionStyleOf(int captionId) const;
    // Upgrade Caption to Graphic: each caption becomes a title clip styled
    // like it on the highest free video track. Returns the new clip ids.
    Q_INVOKABLE QVariantList upgradeCaptionsToGraphics(const QVariantList &ids);
    // Restore Captions from Graphic: title clips back to captions (the
    // caption they were upgraded from, else their text), on the caption track.
    Q_INVOKABLE QVariantList restoreCaptionsFromGraphics(const QVariantList &ids);
    // Copied keyframes land at `atFrame`, keeping their spacing, on the
    // effect of the same type (the copied index first): [{type, index, key,
    // offset, value, interpolation}]. One undo step.
    Q_INVOKABLE bool pasteKeys(int id, const QVariantList &keys, qint64 atFrame);
    // [{index, key, frame}]
    Q_INVOKABLE bool deleteKeys(int id, const QVariantList &keys);
    // Rubber band: Opacity for video, Volume level for audio. `value` is the
    // band's height, 0..1.
    Q_INVOKABLE bool setBand(int id, double value, qint64 frame, bool addKey);
    Q_INVOKABLE bool moveBandKey(int id, double fromFrame, double toFrame, double value);
    // Drags the stretch between two band keys (or one end's flat run) up
    // or down: the keys at source `times` move by `deltaBand` from the
    // levels they had at `startLevels`. By key time, not frame: a Speed
    // line's keys move along the timeline as the speed changes.
    Q_INVOKABLE bool shiftBandKeys(int id, const QVariantList &times, const QVariantList &startLevels, double deltaBand);
    // A Speed keyframe's half (the band key at source `time`) dragged to
    // `toFrame`: splits, moves, or joins halves; `whole` moves the pair.
    // The dragged half's new time, -1 when nothing was there.
    Q_INVOKABLE double dragSpeedKey(int id, double time, double toFrame, bool whole);
    // The band's line as the value moves, `samples` evenly along the clip
    // (band units, 0..1), and its keys with their Bezier handles where the
    // line draws them: {ys, keys: [{frame, x, y, interpolation, handles,
    // inX, inY, outX, outY}]}.
    Q_INVOKABLE QVariantMap bandCurve(int id, int samples) const;
    QVariantMap bandCurveNow(const Clip &clip, int samples) const;
    // A band key's Bezier handle (`outSide` or in) dragged to (handleFrame,
    // handleBand). Unbroken, the other side turns with it, as Premiere's.
    Q_INVOKABLE bool setBandHandle(int id, double keyFrame, bool outSide, double handleFrame, double handleBand, bool broken);
    // What a clip's rubber band edits: effect type, param key and kind
    // ("opacity", "volume" or "speed"), with the value <-> 0..1 mapping.
    struct BandTarget {
        QString type, key, kind;
        int index = -1;          // the effect, when the clip picked one (kind "param")
        double lo = 0, hi = 1;   // a picked parameter's values across the band
        double toBand(double value) const;
        double fromBand(double band) const;
    };
    BandTarget bandTarget(const Clip &clip) const;
    // Show Clip Keyframes on one clip, as Premiere's fx badge menu: the
    // band shows effect `index`'s parameter `key` (empty: back to the
    // track's choice, Opacity, Volume or Time Remapping). Index
    // BandTimeRemap with key "speed" shows Time Remapping's speed.
    static constexpr int BandTimeRemap = -2;
    Q_INVOKABLE bool setClipBand(int id, int index, const QString &key);
    // Every keyframable number on the clip, by effect, for that menu:
    // [{index, name, params: [{key, label}]}], and the one shown.
    Q_INVOKABLE QVariantList bandChoices(int id) const;
    // The keyframable numbers of every effect on a track's clips, once per
    // effect type, for the track header's keyframe menu: [{name, type,
    // params: [{key, label, spec, shown}]}]; `spec` goes to setTrackKeyframes.
    Q_INVOKABLE QVariantList trackBandChoices(int track) const;
    // What the clip's band edits: {effect (index, -1 when missing), key, kind}.
    Q_INVOKABLE QVariantMap bandOf(int id) const;
    static double bandFromValue(bool video, double value);
    static double valueFromBand(bool video, double band);

    // Selection and targets
    Q_INVOKABLE void select(int id, bool additive);
    Q_INVOKABLE void selectIds(const QVariantList &ids);
    Q_INVOKABLE void selectForward(qint64 frame, int track);
    Q_INVOKABLE void selectBackward(qint64 frame, int track);
    Q_INVOKABLE void selectSingle(int id, bool additive); // Alt-click: ignores links and groups
    Q_INVOKABLE void selectAllMatching();
    Q_INVOKABLE bool groupSelection(bool grouped);
    Q_INVOKABLE bool selectionGrouped() const;
    Q_INVOKABLE bool closeGaps();
    // #68: close every empty gap on one track in one undo step.
    Q_INVOKABLE bool closeGapsOnTrack(int track);
    Q_INVOKABLE qint64 nextGap(qint64 frame) const;
    Q_INVOKABLE qint64 previousGap(qint64 frame) const;
    // Go to Gap > Next/Previous in Track: the next start of an empty span on
    // one track (the targeted one), between clips or before its first.
    Q_INVOKABLE qint64 gapOnTrack(int track, qint64 frame, bool forward) const;
    // #83: gap under playhead on targeted tracks, plus next/previous gap descriptor {track, start, end}.
    Q_INVOKABLE QVariantMap gapAtPlayhead(qint64 frame) const;
    Q_INVOKABLE QVariantMap stepGap(qint64 frame, bool forward, int track = -1) const;
    // #64: select all clips on one track, all video, all audio, or list/batch-edit transitions.
    Q_INVOKABLE int selectTrack(int track);
    Q_INVOKABLE int selectAllVideo();
    Q_INVOKABLE int selectAllAudio();
    Q_INVOKABLE QVariantList transitionsOnTrack(int track = -1) const;
    Q_INVOKABLE int clearTransitions(const QVariantList &transitions);
    Q_INVOKABLE int setTransitionsDuration(const QVariantList &transitions, qint64 frames);
    // Select Clip at Playhead (D): the clips under the playhead on the
    // targeted tracks, with their links.
    Q_INVOKABLE bool selectAtPlayhead(qint64 frame);
    Q_INVOKABLE bool followPlayhead(qint64 frame);
    Q_INVOKABLE QVariantList snapMove(qint64 start, qint64 length, qint64 threshold, const QVariantList &exclude, qint64 playhead) const;
    // Select Next/Previous Clip (Ctrl+Down/Up): moves the selection to the
    // clip after or before it on the same track, or selects at the playhead.
    Q_INVOKABLE bool selectAdjacent(qint64 frame, bool forward);
    // Edit points on the targeted tracks only (Up/Down); nextEdit and
    // previousEdit look at every track (Shift+Up/Down).
    Q_INVOKABLE qint64 nextTargetedEdit(qint64 frame, bool forward) const;
    Q_INVOKABLE void selectAll();
    // Marquee: clips overlapping frames [from, to) on display rows [rowFrom, rowTo].
    Q_INVOKABLE void selectRange(qint64 from, qint64 to, int rowFrom, int rowTo, bool additive);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(int id) const { return m_selection.contains(id); }
    // Undo Selection / Redo Selection: steps back through clip selections,
    // apart from edit undo. Changes within a moment (a marquee) count as one.
    Q_INVOKABLE bool undoSelection();
    Q_INVOKABLE bool redoSelection();
    Q_INVOKABLE bool canUndoSelection() const { return !m_selectionUndo.isEmpty(); }
    Q_INVOKABLE bool canRedoSelection() const { return !m_selectionRedo.isEmpty(); }
    Q_INVOKABLE QVariantList dragGroup(int id) const;
    Q_INVOKABLE void setTarget(int track);

    // Queries
    Q_INVOKABLE QVariantMap clip(int id, qint64 frame = -1) const;
    // Just what Color Management shows: {clipId, path, kind, name, colorClip}
    // (clip() converts every effect, per undo step).
    Q_INVOKABLE QVariantMap clipColorInfo(int id) const;
    // Changes when sequence `id`'s picture may have (an edit in it or in a
    // sequence nested in it): Project panel tiles put it in their URL, so
    // one edit doesn't reload every sequence's thumbnail.
    Q_INVOKABLE int sequenceRevision(int id) const;
    // Changes only when clip `id` itself changed (an edit anywhere else
    // leaves it): Graphics Studio refetches its graphic on that.
    Q_INVOKABLE int clipRevision(int id) const;
    // mediaPool.setViewState as an undo step on this stack (a monitor's
    // guides); `mergeKey` joins a drag's steps into one.
    Q_INVOKABLE bool setViewStateUndoable(const QString &key, const QVariant &value, const QString &label, const QString &mergeKey = {});
    Q_INVOKABLE int sampleRate() const { return m_state.sampleRate(); }
    // clip() as JSON texts: the clip's own values, then one per effect.
    // Panels that refresh on every edit compare the texts and parse only
    // the parts that changed (Ui.shareParts), far cheaper than turning the
    // whole map into script objects each time.
    // `types`: only effects of those types are made and sent (EffectPoints
    // parses only effects with on-screen points).
    Q_INVOKABLE QStringList clipJson(int id, qint64 frame = -1, const QStringList &types = {}) const;
    // clipJson() cut finer, for panels that refresh on every step of a
    // drag. The parts are the clip's own values, then for each effect its
    // own values (with paramCount and stringCount) followed by one text per
    // param and per string. Only the parts that differ from the one at the
    // same place in `known` (the texts the caller holds) are sent:
    // {count, at: [part indices], texts: [their texts]}. A drag on one value
    // then hands the script one small text instead of the whole clip, which
    // filled the script heap and ran the garbage collector mid-drag
    // (Ui.shareClip).
    Q_INVOKABLE QVariantMap clipParts(int id, qint64 frame, const QStringList &known) const;
    Q_INVOKABLE qint64 snap(qint64 frame, qint64 threshold, const QVariantList &exclude, qint64 playhead) const;
    Q_INVOKABLE qint64 nextEdit(qint64 frame) const { return m_state.nextEdit(frame); }
    Q_INVOKABLE qint64 previousEdit(qint64 frame) const { return m_state.previousEdit(frame); }
    Q_INVOKABLE qint64 nextMarker(qint64 frame) const;
    Q_INVOKABLE qint64 previousMarker(qint64 frame) const;
    Q_INVOKABLE QString timecode(qint64 frame) const { return m_state.displayTime(frame); }
    // Show Audio Time Units (the timeline menu): the sequence's ruler and
    // timecode count audio samples or milliseconds past each second, as
    // Project Settings' Audio Display Format says.
    Q_PROPERTY(bool audioUnits READ audioUnits NOTIFY audioUnitsChanged)
    bool audioUnits() const { return m_state.settings.audioSamples; }
    Q_INVOKABLE bool setAudioUnits(bool on);
    Q_INVOKABLE QString audioTimecode(double frame) const;
    // Real SMPTE timecode whatever the Display Format, for file names and interchange.
    QString displayFormat() const { return TimelineState::displayOptions().video; }
    QString audioDisplayFormat() const { return TimelineState::displayOptions().audio; }
    void setDisplayOptions(const QString &video, int frameStart, const QString &audio);
    Q_INVOKABLE QString smpteTimecode(qint64 frame) const { return m_state.timecode(frame); }
    // Drop-frame display for 29.97/59.94 sequences (Sequence Settings).
    Q_PROPERTY(bool dropFrame READ dropFrame WRITE setDropFrame NOTIFY formatChanged)
    Q_PROPERTY(bool dropFrameRate READ dropFrameRate NOTIFY formatChanged)
    bool dropFrame() const { return m_state.dropFrame; }
    bool dropFrameRate() const { return m_state.fpsDen == 1001 && (qRound64(m_state.fps()) == 30 || qRound64(m_state.fps()) == 60); }
    void setDropFrame(bool on);
    Q_INVOKABLE qint64 parseTimecode(const QString &text, qint64 fallback) const;
    // Start Time: the timecode the open sequence starts at ("01:00:00:00").
    Q_INVOKABLE bool setStartTimecode(const QString &text);
    Q_INVOKABLE QString startTimecodeText() const { return m_state.timecode(m_state.startTimecode); }
    Q_INVOKABLE int trackAtRow(int row) const;
    Q_INVOKABLE int clipAt(int track, qint64 frame) const;
    // The highest enabled video clip at `frame`: what the Program shows on top.
    Q_INVOKABLE int topVideoClipAt(qint64 frame) const;
    Q_INVOKABLE bool clipIsVideo(int id) const { const Clip *c = m_state.find(id); return c && c->video; }
    // One field of a clip, for checks that would otherwise convert the whole
    // clip (every effect and param) to script just to read it.
    Q_INVOKABLE QString clipKind(int id) const { const Clip *c = m_state.find(id); return c ? c->kind : QString(); }
    Q_INVOKABLE QString clipPath(int id) const { const Clip *c = m_state.find(id); return c ? c->path : QString(); }
    Q_INVOKABLE QVariantList effectCatalog() const;
    // effectCatalog() without each effect's params, strings and settings
    // (about a quarter of the cost to build and hand to script): the
    // Effects panel's list.
    Q_INVOKABLE QVariantList effectList() const;
    // Every transition, in the Effects panel's order: {type, name, video,
    // category, listed}. Lighter than effectCatalog() for name lookups.
    Q_INVOKABLE QVariantList transitionCatalog() const;
    // Color Management's list of video effects and how each handles the
    // color space: {type, name, level ("partial" or "none"), note, used}
    // (`used`: how many clips in this sequence have it); aware ones first.
    Q_INVOKABLE QVariantList colorAwareEffects() const;
    // Audio Plug-in Manager: scans the plug-in folders (`extra` first) for
    // LADSPA plug-ins and adds new ones to the catalog; returns how many
    // were new. audioPlugins lists every one found: {type, name, maker, file, channels}.
    Q_INVOKABLE int scanAudioPlugins(const QStringList &extra);
    // The same on a worker (start-up: dlopen and instantiate every plug-in
    // off the GUI thread); pluginsChanged, then pluginsScanned(new ones),
    // when they're in. scanningPlugins meanwhile.
    Q_INVOKABLE void scanAudioPluginsLater(const QStringList &extra);
    // The OpenFX plug-ins, scanned on a worker at startup (it loads every
    // binary); their effects join the catalog when it ends. A project that
    // opened first keeps its plug-in effects' settings and draws them then.
    void scanVideoPluginsLater();
    Q_PROPERTY(bool scanningPlugins READ scanningPlugins NOTIFY scanningPluginsChanged)
    bool scanningPlugins() const { return m_pluginScans > 0; }
    Q_INVOKABLE QVariantList audioPlugins() const;
    // #108: VST3 scan failures (path + reason) and missing-plugin detection.
    Q_INVOKABLE QVariantList audioPluginFailures() const;
    Q_INVOKABLE bool isAudioPluginMissing(const QString &type) const;
    Q_INVOKABLE QStringList audioPluginFolders(const QStringList &extra) const;
    // #105: Custom source audio channel map breakout on placement.
    bool breakoutToChannelMap(int id, int sourceChannels, const QVariantList &map);
    // Video Plug-in Manager (OpenFX): every plug-in binary found, {file,
    // name, effects, enabled, crashed, loaded}; switching one on loads it
    // now (true when it added effects), off takes effect at the next launch.
    // videoPluginCrash names the plug-in that crashed the last session
    // (once), so it can be reported.
    Q_INVOKABLE QVariantList videoPlugins() const;
    Q_INVOKABLE bool setVideoPluginEnabled(const QString &file, bool enabled);
    Q_INVOKABLE QString videoPluginCrash();
    Q_PROPERTY(int pluginRevision READ pluginRevision NOTIFY pluginsChanged)
    int pluginRevision() const { return m_pluginRevision; }
    // Where a video clip sits in the frame at `frame` (sequence pixels):
    // center, size and rotation, for the monitor's transform handles.
    // `effect`: a Transform effect's index to give its box instead of
    // Motion's (its own position, scale, rotation and anchor; `rotationBase`
    // the turn Motion adds), -1 for Motion's. A graphic's box is what it
    // draws, not its whole frame: `bx`, `by` (its center's offset from the
    // clip's center, Motion's scale applied but not its turn) and `bw`, `bh`
    // (its size); `w`, `h` stay the frame's, the space effect points use.
    Q_INVOKABLE QVariantMap clipBounds(int id, qint64 frame, bool fitToFrame, int effect = -1) const;
    // The type of clip `id`'s effect `index` ("" when none): cheap, without
    // handing over the whole clip.
    Q_INVOKABLE QString effectTypeAt(int id, int index) const
    {
        const Clip *clip = m_state.find(id);
        return clip && index >= 0 && index < clip->effects.size() ? clip->effects[index].type : QString();
    }
    // Whether clip `id` has an effect of one of `types`: a panel that shows
    // only those skips reading the clip on the (most) edits without one.
    Q_INVOKABLE bool hasEffectOf(int id, const QStringList &types) const
    {
        const Clip *clip = m_state.find(id);
        if (clip)
            for (const Effect &effect : clip->effects)
                if (types.contains(effect.type))
                    return true;
        return false;
    }
    // The topmost video clip whose picture covers (x, y), sequence pixels,
    // at `frame`; 0 when none. A click in the Program Monitor selects it.
    Q_INVOKABLE int pictureClipAt(qint64 frame, double x, double y, bool fitToFrame) const;
    // clipBounds(), or null when it equals `previous` (what the last call
    // gave): the monitor's overlay asks on every edit, and an edit that
    // didn't move the clip then hands the script engine nothing to collect.
    Q_INVOKABLE QVariant clipBoundsIfChanged(int id, qint64 frame, bool fitToFrame, const QVariantMap &previous, int effect = -1) const;
    // Where each layer of a graphic sits in the sequence frame at `frame`:
    // [{index, type, text, cx, cy, w, h, rotation, fontSize, font, weight,
    //   italic, align, color}], with the clip's Motion applied.
    Q_INVOKABLE QVariantList graphicLayers(int id, qint64 frame) const;
    // The path Position takes over the clip (sequence pixels) and its keys,
    // for the monitor's motion path.
    Q_INVOKABLE QVariantMap motionPath(int id) const;

    void setEditPrefs(const EditPrefs &prefs) { m_prefs = prefs; }

signals:
    void drawnChanged();
    void remixFinished(bool ok, int variations);
    void rangeClipboardChanged();
    // Each fires only when its value moved (checkProperties(), after
    // changed()), so bindings on them skip the edits that leave them be.
    void audioUnitsChanged();
    void captionStylesChanged();
    void captionTracksChanged();
    void captionsChanged();
    void durationChanged();
    void duplicateMarkersChanged();
    void transitionPreviewReady(int id, bool head, double at, const QString &url);
    void inOutChanged();
    void markersChanged();
    void masterVolumeChanged();
    void showCaptionsChanged();
    void textStylesChanged();
    void workAreaChanged();
    void pluginsChanged();
    void pluginsScanned(int added);
    void scanningPluginsChanged();
    void nestSequencesChanged();
    void maskTrackingChanged();
    void readOnlyChanged();
    void maskTracked(int id, int frames);
    void loudnessMeasured(int id, double lufs);
    void loudnessMatched(int count);
    void linkedSelectionChanged();
    // The first clip in an empty sequence differs from its settings (and
    // Preferences asks to be told): QML offers to change the sequence.
    void clipMismatch(const QString &name, int width, int height, int fpsNum, int fpsDen);
    // The first clip (HDR) chose the sequence's working color space.
    void colorSetupFromClip(const QString &name, const QString &space);
    void changed();
    void stateChanged();
    void displayFormatChanged();
    void formatChanged();
    void tracksChanged();
    void selectionChanged();
    void targetsChanged();
    void historyChanged();
    void sequencesChanged();
    void viewEdited(); // something to save that isn't an edit (track heights)
    void message(const QString &text);
    void levelEditDone(int changed);
    void peakMeasured(int token, double db);
    void multicamReady(int id);
    void noiseProfileCaptured(int id, int index, double seconds);
    void objectMaskReady(int id, const QVariantMap &values);
    void colorMatched(int id, const QVariantMap &values);
    void colorMaskAdded(int id, int kind, int index);

private:
    static QVariantList withBadges(QVariantList list);
    // markers() as last built: QML reads the property again on every element
    // access (a loop over 100 markers built the list 200 times), so it is
    // kept until the markers (shared data, detached by any change) or the
    // timecode display change.
    mutable QVector<Marker> m_markersKey;
    mutable QString m_markersFormat;
    mutable QVariantList m_markersCache;
    mutable bool m_markersCached = false;
    // Auto Ducking: the ducked clips' dips drawn again on `next` (inside
    // edit()); loudness a sensitivity needs that isn't measured yet is
    // measured on a worker, then an "Update Ducking" edit draws it.
    // False when no clip ducks (nothing could have changed).
    bool updateAutoDuck(TimelineState &next);
    void measureForDuck(const QVector<Clip> &clips, double thresholdDb);
    bool m_measuringDuck = false;
    bool m_forceDuck = false;    // the next edit draws ducking even if nothing else changed
    bool m_skipAutoDuck = false; // duck() itself is drawing the dips

    // Remix: checks a clip can take it ("" when it can) and applies a plan.
    QString remixProblem(const Clip *clip, qint64 frames) const;
    bool applyRemix(int id, qint64 frames, const QVector<RemixCut> &cuts);
    quint64 m_remixGeneration = 0;
    bool m_remixBusy = false;

    bool refuseLevelOperation(int id, int index, const QString &what);
    // trackMask()'s AI Shape method (masktrack::kShape): MobileSAM finds
    // the object again on each frame, prompted by the last frame's mask.
    bool trackShape(int id, int index, int mask, qint64 frame, const QVector<qint64> &back, const QVector<qint64> &forward);
    // AI Shape tracking's results: (key time, objectMaskValues) per frame.
    using TrackedShapes = QVector<QPair<double, QVariantMap>>;
    bool applyTrackedShapes(int id, int index, int mask, double startTime, const TrackedShapes &found, int sequence,
                            const QString &effectType, const QString &mergeKey);
    int m_trackSerial = 0;
    const Clip *holdTarget(qint64 frame) const;
    // The Object Mask's outline of what is under (fx, fy) in clip `id` at
    // `frame`, as mask values ({maskShape, maskX, ..., maskPoints}); empty
    // (with a message) when nothing stands out.
    QVariantMap objectOutline(int id, qint64 frame, double fx, double fy);
    template <typename Edit>
    bool edit(const QString &label, Edit &&apply, const QString &mergeKey = {});
    bool editLibrary(const QString &label, QVector<SequenceEntry> next, int active);
    void switchTo(int id);
    void loadActive(const TimelineState &state);
    void setSelection(QSet<int> ids);
    QList<int> idList(const QVariantList &ids) const;
    QList<int> expand(const QList<int> &ids) const;
    void fixTargets();
    double keyTime(const Clip &clip, qint64 frame) const;
    // A graphic's own frame into the sequence frame at `frame`: Motion's
    // position, scale (Scale Width too), rotation about the anchor, and a
    // credit roll's offset, as the compositor draws it.
    QTransform graphicMotion(const Clip &clip, qint64 frame) const;
    int entryIndex(int id) const;
    // An entry's state, the live one for the active sequence (read loops
    // over m_sequences with this instead of copying library()).
    const TimelineState &stateOf(const SequenceEntry &entry) const;

    MediaPool *m_pool;
    QSet<QString> m_offlineSeen; // the pool's offline set as the rows last showed it
    QVector<SequenceEntry> m_sequences; // the active one's state lives in m_state
    mutable QHash<const QUndoCommand *, quint64> m_historySerials; // historyEntries()
    mutable quint64 m_historySerial = 0;
    QHash<int, quint64> m_sequenceRevisions; // sequenceRevision()
    quint64 m_projectSerial = 0; // projectSerial()
    mutable QHash<int, int> m_entryIndex;    // entryIndex(): id -> row, checked on use
    struct GapCache {
        QVector<Clip> clips;   // the clips it was made from (shared)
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
    mutable TrackValuesMemo m_trackValues; // trackValues() while nothing is automated
    struct BandMemo { Clip clip; int samples = 0; QString trackMode; QVariantMap curve; };
    mutable QHash<int, BandMemo> m_bandMemo; // bandCurve() per clip, while it's the same
    const GapCache &gapCache() const;
    void cacheSnapExclusions(const QVariantList &exclude) const;
    mutable QVariantList m_snapExcludeList;
    mutable QSet<int> m_snapExclude;
    mutable QVariantList m_targetsCache;     // targetedTracksVariant(), until targetsChanged
    mutable QVector<Track> m_targetsCacheTracks;
    mutable bool m_targetsCacheValid = false;
    quint64 m_allSequencesRevision = 0;
    struct ClipSeen { Clip clip; int revision = 0; };
    mutable QHash<int, ClipSeen> m_clipSeen; // clipRevision(): last copy per asked id
    mutable int m_clipRevisionCounter = 0;
    int m_peakToken = 0;
    bool multicamCameras(const QStringList &paths, QVector<MediaInfo> *cameras, QVector<qint64> *ins);
    int buildMulticam(const QVector<MediaInfo> &cameras, const QVector<qint64> &ins, const QVector<qint64> &starts, const QString &name);
    QList<int> m_open;
    int m_active = 1;
    QVector<Clip> m_rangeClipboard; // copied transcript text's clips, from 0
    qint64 m_rangeClipboardLength = 0;
    int m_nextSequence = 2;
    TimelineState m_state;
    ViewRange m_view;
    class VisibleClipsModel;
    VisibleClipsModel *m_visibleModel = nullptr;
    QString m_rowsShown;
    QSet<int> m_hiddenTrackUids; // setRowsShown
    bool m_rowsShownByUid = false;
    QSet<int> m_pinnedClipIds;
    QSet<int> m_drawnClips;
    bool m_spreadView = false;
    int m_pinnedTrimLink = 0;
    bool m_hasAutoDuck = false;
    // Roles that depend on other clips (neighbours, through edits, sync,
    // duplicate frames): worked out for every clip at once after a change,
    // in one pass, instead of each row scanning the whole sequence; only rows
    // whose values moved are announced.
    struct Derived {
        bool prev = false, next = false, through = false;
        qint64 syncOffset = 0;
        // Frames of empty track to the nearest clip before and after (0 at a
        // cut, -1 with none): how far a trim edge may reach out into the gap.
        qint64 gapBefore = -1, gapAfter = -1;
        // Stretches of this clip's source another clip also shows: plain
        // values, made into the QML list only when a clip item asks
        // (DuplicatesRole). As QVariantMaps, every edit built, compared and
        // freed thousands of them (a third of a cut on a 1,200-clip
        // sequence cut from a few files).
        struct Duplicate {
            double from = 0, to = 0;
            int color = 0;
            bool operator==(const Duplicate &o) const { return from == o.from && to == o.to && color == o.color; }
        };
        QVector<Duplicate> duplicates;
        // Frames each transition lacks media for, before and after its
        // cut (transitionShortfall()), at the head and the tail.
        qint64 inStart = 0, inEnd = 0, outStart = 0, outEnd = 0;
        bool operator==(const Derived &o) const
        {
            return prev == o.prev && next == o.next && through == o.through && syncOffset == o.syncOffset && gapBefore == o.gapBefore
                   && gapAfter == o.gapAfter && duplicates == o.duplicates
                   && inStart == o.inStart && inEnd == o.inEnd && outStart == o.outStart && outEnd == o.outEnd;
        }
    };
    // `only`: just these clips' entries (the rest are unchanged by the edit).
    QHash<int, Derived> computeDerived(const QSet<int> *only = nullptr) const;
    // The clips' levels already measured (on a worker) for that range, or
    // null to measure now.
    struct MeasuredLevels {
        qint64 from = 0, to = 0;
        QVector<QVector<float>> levels;
    };
    // A noise capture's result, opaque here (timeline.cpp's NoiseCapture).
    struct NoiseCaptureResult {
        std::shared_ptr<const void> data;
    };
    static QVariantMap outlineIn(SequenceSet set, int id, qint64 frame, double fx, double fy, QString *problem);
    static QVariantMap matchColorIn(SequenceSet set, int id, qint64 frame, const QString &referencePath, bool faces);
    bool noiseCaptureScene(int id, int index, SequenceSet *set, qint64 *from, qint64 *frames, int *rate, bool *hum) const;
    double applyNoiseCapture(int id, int index, const NoiseCaptureResult &result);
    int separateCrosstalkWith(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames, const MeasuredLevels *measured);
    int followEnvelopeWith(const QVariantList &ids, double amountDb, bool invert, int releaseFrames, const MeasuredLevels *measured);
    // parseTimecode's work; `relative` for the +/- forms, which don't count
    // from the sequence's Start Time.
    qint64 parseTimecodeIn(const QString &text, qint64 fallback, bool relative) const;
    static QList<int> movedRoles(const Clip &was, const Clip &now);
    static bool samePlacement(const Clip &a, const Clip &b);
    const Derived &derived(int clipId) const;
    mutable QHash<int, Derived> m_derived;
    mutable bool m_derivedValid = false;
    bool m_duplicateMarkers = true;
    bool m_applying = false;
    // The values behind the per-property signals, as last announced.
    struct Announced {
        qint64 duration = -1, inPoint = -2, outPoint = -2, workIn = -2, workOut = -2;
        double masterVolume = -1e9;
        bool showCaptions = false, audioUnits = false;
        int activeCaptionTrack = -2;
        QVariantList markers, captions, textStyles, captionTracks, captionStyles;
        // What the caption lists were built from.
        QVector<Caption> captionsKey;
        QVector<CaptionTrack> captionTracksKey;
        QVector<CaptionStyle> captionStylesKey;
        int captionTrackKey = -2;
        QString formatKey;
        bool valid = false;
    } m_announced;
    QVariantList m_announcedSequences;
    void checkProperties();
    std::shared_ptr<QUndoStack> m_undo;
    std::atomic<int> m_loudnessRequest{0};
    std::shared_ptr<std::atomic<int>> m_loudnessLatest = std::make_shared<std::atomic<int>>(0); // measureLoudnessLater's latest
    int m_pluginRevision = 0;
    int m_pluginScans = 0; // scanAudioPluginsLater runs still going
    int m_gesture = 0;        // the press in progress, 0 outside one
    int m_gestureDepth = 0;
    int m_gestureSerial = 0;
    int m_batchDepth = 0;
    bool m_batchDirty = false;
    int m_batchSeq = 0;
    QString m_batchLabel;
    TimelineState m_batchBefore;
    QSet<int> m_selection;
    // The UI repeatedly selects small linked sets from the same snapshot.
    struct SelectionIndex {
        QVector<Clip> clips;
        QHash<int, int> rows;
        QHash<int, QList<int>> groups, links;
    };
    mutable SelectionIndex m_selectionIndex;
    const SelectionIndex &selectionIndex() const;
    QList<int> selectionRows(const QSet<int> &ids) const;
    // clip() leaves out effects not of these types, while set (clipJson).
    mutable QStringList m_effectFilter;
    // Each sequence's selection while another tab is shown.
    QHash<int, QSet<int>> m_selections;
    // Sequences whose ducking was measured while another was open.
    QSet<int> m_duckPending;
    mutable QVariantList m_selectionList; // selection(), in clip order
    mutable bool m_selectionSummaryValid = false;
    mutable int m_firstSelVideo = 0;
    mutable int m_firstSelAudio = 0;
    mutable int m_singleSelTitle = 0;
    void ensureSelectionSummary() const;
    // Bumped by any signal that may change what the panels show.
    quint64 m_revision = 0;
    // Answers QML bindings ask again on every graphic change (roll distance,
    // style matches, template fields), kept until the next change.
    mutable QHash<QString, QVariant> m_memo;
    mutable quint64 m_memoRevision = ~0ull;
    template <typename F>
    QVariant memo(const QString &key, F make) const
    {
        if (m_memoRevision != m_revision) {
            m_memo.clear();
            m_memoRevision = m_revision;
        }
        if (const auto it = m_memo.constFind(key); it != m_memo.constEnd())
            return *it;
        const QVariant value = make();
        m_memo.insert(key, value);
        return value;
    }
    double rollDistanceOf(const Clip &clip) const;
    bool textStyleMatchesNow(int id, int index) const;
    QVariantList templateFieldsNow(int id) const;
    static QVariantMap readDataTableNow(const QString &path);
    // textStyles() rebuilt only when the styles or their use changed.
    mutable QVariantList m_textStylesList;
    mutable size_t m_textStylesPrint = 0;
    mutable bool m_textStylesKnown = false;
    mutable qint64 m_shownDuration = 0;
    mutable quint64 m_durationRevision = ~quint64(0);
    bool anyAnimated(const QVariantList &ids) const;
    bool refuseReadOnly(); // true (and says so) when the project is read-only
    bool sequenceContains(int outer, int target) const;
    int rowOfTrack(int track) const; // m_state.displayRow, cached
    mutable QVector<Track> m_rowOfTrackKey;
    mutable QVector<int> m_rowOfTrack;
    // transitionPreview's renderer (its decoders kept open between calls).
    mutable std::shared_ptr<Compositor> m_previewCompositor;
    int applyLoudnessMatch(const QHash<int, double> &measured, double target);
    QStringList clipPartTexts(int id, qint64 frame) const;
    const QStringList &cachedClipPartTexts(int id, qint64 frame) const;
    // `texts` (clipPartTexts() of this clip, unchanged, at another frame)
    // moved to `frame`: only keyed params and keyed colors made again.
    // False when the parts don't line up with the clip.
    bool keyedPartsAt(int id, qint64 frame, QStringList &texts) const;
    struct PropertiesMemo {
        quint64 revision = ~quint64(0);
        int pluginRevision = -1;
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
    // clipPartTexts(): each effect's texts as last made, for the last few
    // clips asked, so an edit rebuilds only the effects it changed (a
    // slider on one of 17 effects wrote every value of all 17 as JSON).
    struct EffectTextsMemo {
        int id = 0;
        qint64 frame = 0;
        int pluginRevision = 0;
        QString head;
        QVector<Effect> effects;
        QVector<QStringList> texts;
    };
    mutable QVector<EffectTextsMemo> m_effectTexts;
    // tracks(), and what it was made from.
    mutable QVariantList m_tracksCache;
    mutable QVector<Track> m_tracksKey;
    mutable QVector<bool> m_tracksUsed;
    mutable QVector<Clip> m_tracksClipsKey; // the clips m_tracksUsed was found from
    mutable int m_tracksRate = 0;
    mutable bool m_tracksCacheValid = false;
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
    QVariantList placeSequenceClips(const TimelineState &source, qint64 frame, int track, bool insert, qint64 inUs, qint64 outUs,
                                    int streams);
    EditPrefs m_prefs;
    bool m_audioPatched = true;
    bool m_maskTracking = false;
    bool m_readOnly = false;
    qint64 m_readOnlyToldMs = 0;
    qint64 m_maskFrame = -1;
    double m_maskProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    // Copy on a mask's heading: its values and strings by suffix ("Shape", "X"...).
    QMap<QString, Param> m_maskClipParams;
    Clip m_maskClipSource; // the clip the mask was copied from: its keys are in its media time
    QString m_maskClipType; // the effect the copied mask came from
    QVariantMap m_maskClipStrings;
};

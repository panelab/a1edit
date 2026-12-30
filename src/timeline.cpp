#include "timeline.h"
#include "settings.h"
#include <QCoreApplication>
#include <QScopeGuard>
#include "audiosync.h"
#include "mediaviews.h"
#include "transitions.h"
#include "fx_modern.h"
#include "fx_puppet.h"
#include "ofxhost.h"

#include <QRandomGenerator>
#include <QCache>
#include "colorlut.h"

#include <QElapsedTimer>
#include <future>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>

#include "captionimport.h"

#include "colormatch.h"
#include "objectmask.h"
#include "aimodels.h"
#include "aiseg.h"
#include <QPainter>
#include <QTransform>
#include "maskshape.h"
#include "masktracker.h"
#include <QPointer>
#include <QMutex>
#include <functional>
#include <QVarLengthArray>
#include <QThread>
#include "videodecoder.h"

#include "avidexport.h"
#include "interchange.h"

#include <limits>
#include <QTimer>
#include <QDateTime>
#include <QFileInfo>
#include <QFile>
#include <QSaveFile>

#include "mediainfo.h"
#include "audiodecoder.h"
#include "remix.h"
#include "sequenceindex.h"
#include "compositor.h"
#include "mediajobs.h"
#include "parallel.h"
#include <QtConcurrent>
#include "audiorack.h"
#include "mediapool.h"
#include "ladspahost.h"
#include "vst3host.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QJSValue>
#include <QRegularExpression>
#include <QtEndian>
#include <array>
#include <cmath>
#include <cstring>

namespace {

// One undoable edit inside one sequence: its whole state before and after.
// Drags on the same value merge into one step.
class StateCommand : public QUndoCommand {
public:
    StateCommand(Timeline *timeline, int sequence, TimelineState before, TimelineState after, const QString &text,
                 const QString &mergeKey, int gesture)
        : m_timeline(timeline), m_sequence(sequence), m_before(std::move(before)), m_after(std::move(after)),
          m_mergeKey(mergeKey), m_gesture(gesture)
    {
        setText(text);
        m_clock.start();
    }

    // A step of a sequence that's gone (deleted since, outside this
    // stack's reach) leaves the history rather than claiming to be undone.
    void undo() override
    {
        if (!m_timeline->hasSequence(m_sequence)) {
            setObsolete(true);
            return;
        }
        m_timeline->applyState(m_sequence, m_before);
    }
    void redo() override
    {
        if (!m_timeline->hasSequence(m_sequence)) {
            setObsolete(true);
            return;
        }
        m_timeline->applyState(m_sequence, m_after);
    }
    int id() const override { return m_mergeKey.isEmpty() && !m_gesture ? -1 : 1; }

    // Everything one press of the mouse does (a drag of a transform, a mask
    // point, a slider) is one step, whatever values it touches and however
    // long it takes; a new press starts a new step. Outside a gesture (the
    // keyboard, typed values) edits of the same value within 1.5 s merge.
    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const StateCommand *>(other);
        if (!command || command->m_sequence != m_sequence)
            return false;
        if (m_gesture || command->m_gesture) {
            if (m_gesture != command->m_gesture)
                return false;
            m_after = command->m_after;
            // Dragged back to where it began: no step left in History.
            setObsolete(m_after == m_before);
            return true;
        }
        // A tracking run's writes ("track:" keys) are one step however long
        // it takes between them.
        if (command->m_mergeKey != m_mergeKey || (m_clock.elapsed() > 1500 && !m_mergeKey.startsWith(QLatin1String("track:"))))
            return false;
        m_after = command->m_after;
        m_clock.restart();
        setObsolete(m_after == m_before);
        return true;
    }

    // A change made outside the history (a relink, a growing file's
    // length) written into the states this step holds, so undoing it
    // doesn't bring the old path or length back.
    void patch(const std::function<void(TimelineState &)> &fix)
    {
        fix(m_before);
        fix(m_after);
    }

private:
    Timeline *m_timeline;
    int m_sequence;
    TimelineState m_before;
    TimelineState m_after;
    QString m_mergeKey;
    int m_gesture;
    QElapsedTimer m_clock;
};

// Master clip effects: the project's map before and after, put in every
// sequence without reloading the open one (so the selection stays).
class MasterCommand : public QUndoCommand {
public:
    using Map = QHash<QString, QVector<Effect>>;
    MasterCommand(Timeline *timeline, Map before, Map after, const QString &text, const QString &mergeKey, int gesture = 0)
        : m_timeline(timeline), m_before(std::move(before)), m_after(std::move(after)), m_mergeKey(mergeKey), m_gesture(gesture)
    {
        setText(text);
        m_clock.start();
    }
    void undo() override { m_timeline->applyMasterEffects(m_before); }
    void redo() override { m_timeline->applyMasterEffects(m_after); }
    int id() const override { return m_mergeKey.isEmpty() && !m_gesture ? -1 : 2; }
    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const MasterCommand *>(other);
        if (!command)
            return false;
        if (m_gesture || command->m_gesture) {
            if (m_gesture != command->m_gesture)
                return false;
            m_after = command->m_after;
            return true;
        }
        if (command->m_mergeKey != m_mergeKey || m_clock.elapsed() > 1500)
            return false;
        m_after = command->m_after;
        m_clock.restart();
        return true;
    }

private:
    Timeline *m_timeline;
    Map m_before, m_after;
    QString m_mergeKey;
    int m_gesture;
    QElapsedTimer m_clock;
};

// A project view setting kept in the media pool (a monitor's guides):
// undoable with the edits; steps with the same merge key within 1.5 s
// (a guide dragged) are one step.
class ViewStateCommand : public QUndoCommand {
public:
    ViewStateCommand(MediaPool *pool, const QString &key, QVariant before, QVariant after, const QString &text, const QString &mergeKey)
        : m_pool(pool), m_key(key), m_before(std::move(before)), m_after(std::move(after)), m_mergeKey(mergeKey)
    {
        setText(text);
        m_clock.start();
    }
    void undo() override { if (m_pool) m_pool->setViewState(m_key, m_before); }
    void redo() override { if (m_pool) m_pool->setViewState(m_key, m_after); }
    int id() const override { return m_mergeKey.isEmpty() ? -1 : 3; }
    bool mergeWith(const QUndoCommand *other) override
    {
        const auto *command = dynamic_cast<const ViewStateCommand *>(other);
        if (!command || command->m_key != m_key || command->m_mergeKey != m_mergeKey || m_clock.elapsed() > 1500)
            return false;
        m_after = command->m_after;
        m_clock.restart();
        return true;
    }

private:
    QPointer<MediaPool> m_pool;
    QString m_key;
    QVariant m_before, m_after;
    QString m_mergeKey;
    QElapsedTimer m_clock;
};

// Adding, removing or nesting sequences: the whole set before and after.
class LibraryCommand : public QUndoCommand {
public:
    LibraryCommand(Timeline *timeline, QVector<SequenceEntry> before, int beforeActive, QVector<SequenceEntry> after,
                   int afterActive, const QString &text)
        : m_timeline(timeline), m_before(std::move(before)), m_after(std::move(after)), m_beforeActive(beforeActive),
          m_afterActive(afterActive)
    {
        setText(text);
    }
    void undo() override { m_timeline->applyLibrary(m_before, m_beforeActive); }
    void redo() override { m_timeline->applyLibrary(m_after, m_afterActive); }
    void patch(const std::function<void(TimelineState &)> &fix)
    {
        for (SequenceEntry &entry : m_before)
            fix(entry.state);
        for (SequenceEntry &entry : m_after)
            fix(entry.state);
    }

private:
    Timeline *m_timeline;
    QVector<SequenceEntry> m_before;
    QVector<SequenceEntry> m_after;
    int m_beforeActive;
    int m_afterActive;
};

MediaInfo sequenceMedia(const SequenceEntry &entry)
{
    MediaInfo info;
    info.path = QString("sequence://%1").arg(entry.id);
    info.name = entry.name;
    info.valid = true;
    info.hasVideo = true;
    info.hasAudio = true;
    info.width = entry.state.width;
    info.height = entry.state.height;
    info.fpsNum = entry.state.fpsNum;
    info.fpsDen = entry.state.fpsDen;
    // Plus half a frame, so place()'s truncating conversion back gives the
    // same frame count (at 29.97 a 100-frame sequence came back as 99).
    const qint64 halfFrame = entry.state.framesToUs(1) / 2;
    info.durationUs = qMax<qint64>(entry.state.framesToUs(1), entry.state.framesToUs(entry.state.duration())) + halfFrame;
    return info;
}

}

// Slot-recycled viewport-filtered proxy model over Timeline: keeps only clips
// inside the horizontal/vertical cull bounds (plus active drag/trim pins)
// instantiated as QML delegates, recycling parked slots in place so zoom and
// scroll avoid QML object churn while Select All / Add Track / Track Height
// scale with O(visible) instead of O(total).
class Timeline::VisibleClipsModel final : public QAbstractListModel {
public:
    static constexpr int kMaxWarmSlots = 256;

    explicit VisibleClipsModel(Timeline *timeline)
        : QAbstractListModel(timeline), m_tl(timeline)
    {
        m_spreadTimer.setSingleShot(true);
        m_spreadTimer.setInterval(8);
        connect(&m_spreadTimer, &QTimer::timeout, this, [this] { spread(); });
        connect(m_tl, &QAbstractItemModel::rowsRemoved, this, [this](const QModelIndex &, int first, int last) {
            const int removed = last - first + 1;
            QVector<int> parked;
            for (int s = 0; s < m_slotToRow.size(); ++s) {
                const int r = m_slotToRow[s];
                if (r < 0)
                    continue;
                if (r >= first && r <= last) {
                    m_clipIdToSlot.remove(m_slotToId[s]);
                    m_warmSlots.removeOne(s);
                    m_slotToId[s] = 0;
                    m_slotToRow[s] = -1;
                    m_slotInView[s] = false;
                    m_slotDirty[s] = false;
                    m_freeSlots.append(s);
                    parked.append(s);
                } else if (r > last) {
                    m_slotToRow[s] = r - removed;
                }
            }
            // Told after this event, not now: a switch to a sequence with
            // other clips removes every row and inserts the new ones right
            // after, and each slot the insert reuses then goes from its old
            // clip straight to its new one. Parked first (clip 0), every
            // clip item dropped its edges, brackets, fade handles and
            // keyframe dots and made them again: most of a 190 ms switch.
            // sync() takes free slots from the back. Reuse this run in
            // source order so corresponding tracks and clip geometry stay
            // together across sequence switches.
            std::reverse(m_freeSlots.end() - parked.size(), m_freeSlots.end());
            m_parkPending += parked;
            if (!parked.isEmpty() && !m_parkQueued) {
                m_parkQueued = true;
                QMetaObject::invokeMethod(this, [this] { flushParked(); }, Qt::QueuedConnection);
            }
        });
        connect(m_tl, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex &, int first, int last) {
            const int added = last - first + 1;
            for (int &r : m_slotToRow)
                if (r >= first)
                    r += added;
            // Bind inserted clips once, with their final neighbour and
            // sync data, after applyState has finished computing it.
            if (m_tl->m_applying)
                m_syncDeferred = true;
            else
                sync();
        });
        connect(m_tl, &QAbstractItemModel::modelReset, this, [this] {
            m_parkPending.clear(); // the reset below tells every free slot
            // A new sequence/project may reuse clip IDs (e.g. id 1): force full rebind.
            m_clipIdToSlot.clear();
            m_warmSlots.clear();
            m_freeSlots.clear();
            for (int s = 0; s < m_slotToRow.size(); ++s) {
                m_slotToRow[s] = -1;
                m_slotToId[s] = 0;
                m_slotInView[s] = false;
                m_slotDirty[s] = false;
                m_freeSlots.append(s);
            }
            sync(true);
        });
        connect(m_tl, &QAbstractItemModel::dataChanged, this,
                [this](const QModelIndex &tlIdx, const QModelIndex &brIdx, const QList<int> &roles) {
                    if (roles.size() == 1 && roles.first() == Timeline::InViewRole)
                        return; // setViewRange() calls sync() directly right after
                    const int first = tlIdx.row(), last = brIdx.row();
                    const bool mayChangeVis = roles.isEmpty() || roles.contains(Timeline::StartRole)
                                           || roles.contains(Timeline::DurationRole) || roles.contains(Timeline::TrackRole)
                                           || roles.contains(Timeline::RowRole);
                    // An edit announces its rows in runs (one a clip, when
                    // every other clip changed): the view is worked out once
                    // the edit is applied, not once a run (a pass over every
                    // clip each time: 500 passes for a paste on 500 clips).
                    if (mayChangeVis && m_tl->m_applying)
                        m_syncDeferred = true;
                    else if (mayChangeVis)
                        sync();
                    notifySourceRange(first, last, roles);
                });
    }

    // The sync an edit's runs held back (Timeline::applyState).
    void flushDeferredSync()
    {
        if (!m_syncDeferred)
            return;
        m_syncDeferred = false;
        sync();
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_slotToRow.size()); }
    QHash<int, QByteArray> roleNames() const override { return m_tl->roleNames(); }

    QVariant data(const QModelIndex &idx, int role) const override
    {
        if (!idx.isValid() || idx.row() < 0 || idx.row() >= m_slotToRow.size())
            return {};
        const int slot = idx.row();
        if (role == Timeline::InViewRole)
            return m_slotInView[slot];
        const int srcRow = m_slotToRow[slot];
        if (srcRow >= 0 && srcRow < m_tl->m_state.clips.size())
            return m_tl->data(m_tl->index(srcRow), role);
        // Safe typed defaults for parked (recycled) slots so QML required properties never warn.
        switch (role) {
        case Timeline::IdRole:
        case Timeline::TrackRole:
        case Timeline::RowRole:
        case Timeline::LinkRole:
        case Timeline::EffectCountRole:
        case Timeline::SequenceIdRole:
        case Timeline::SyncOffsetRole:
        case Timeline::LayoutRole:
        case Timeline::ChannelModeRole:
        case Timeline::FxStateRole:
        case Timeline::TransInLeadRole:
        case Timeline::TransOutLeadRole:
            return 0;
        case Timeline::LabelRole:
        case Timeline::TransInEaseRole:
        case Timeline::TransOutEaseRole:
            return -1;
        case Timeline::StartRole:
        case Timeline::InRole:
        case Timeline::TransInRole:
        case Timeline::TransOutRole:
        case Timeline::SourceUsRole:
        case Timeline::InUsRole:
        case Timeline::VolumeRole:
            return 0.0;
        case Timeline::DurationRole:
        case Timeline::SpeedRole:
            return 1.0;
        case Timeline::HoldRole:
        case Timeline::GapBeforeRole:
        case Timeline::GapAfterRole:
            return -1.0;
        case Timeline::VideoRole:
        case Timeline::SelectedRole:
        case Timeline::PrevRole:
        case Timeline::NextRole:
        case Timeline::ReverseRole:
        case Timeline::KeyframedRole:
        case Timeline::ThroughRole:
        case Timeline::InViewRole:
        case Timeline::OfflineRole:
            return false;
        case Timeline::EnabledRole:
            return true;
        case Timeline::NameRole:
        case Timeline::PathRole:
        case Timeline::KindRole:
        case Timeline::TransInTypeRole:
        case Timeline::TransOutTypeRole:
        case Timeline::SoundTypeRole:
        case Timeline::SourceNameRole:
            return QString();
        case Timeline::BandRole:
        case Timeline::ShortfallInRole:
        case Timeline::ShortfallOutRole:
            return QVariantMap();
        case Timeline::DuplicatesRole:
        case Timeline::ClipMarkersRole:
            return QVariantList();
        }
        return {};
    }

    bool shouldShow(const Clip &c) const
    {
        if (m_tl->m_pinnedClipIds.contains(c.id))
            return true;
        if (m_tl->m_pinnedTrimLink != 0 && c.link == m_tl->m_pinnedTrimLink && m_tl->m_linkedSelection)
            return true;
        if (!m_tl->m_view.contains(c))
            return false;
        if (m_tl->m_rowsShownByUid) {
            // By the track, not its row: see setRowsShown.
            if (c.track >= 0 && c.track < m_tl->m_state.tracks.size() && m_tl->m_hiddenTrackUids.contains(m_tl->m_state.tracks[c.track].uid))
                return false;
        } else if (!m_tl->m_rowsShown.isEmpty()) {
            const int r = m_tl->rowOfTrack(c.track);
            if (r >= 0 && r < m_tl->m_rowsShown.size() && m_tl->m_rowsShown.at(r) == QLatin1Char('0'))
                return false;
        }
        return true;
    }

    // Bound contiguous groups of rows without reordering the model. A
    // long clip can keep its own block in view, never hide a shorter one.
    struct Block {
        double first, last, end;
        bool intersects(const ViewRange &view) const
        {
            return first <= view.to && (end >= view.from || last + view.minFrames >= view.from);
        }
    };
    static constexpr int blockRows = 64;
    QVector<Clip> indexedClips;
    QVector<Block> blocks;

    void indexViewport()
    {
        const auto &clips = std::as_const(m_tl->m_state.clips);
        if (indexedClips.isSharedWith(clips))
            return;
        if (clips.size() < 512) {
            indexedClips = QVector<Clip>();
            blocks.clear();
            return;
        }
        indexedClips = clips;
        blocks.clear();
        for (int row = 0; row < clips.size(); ++row) {
            const Clip &c = clips[row];
            const double start = c.start, end = start + c.duration;
            if (row % blockRows == 0)
                blocks.append(Block{start, start, end});
            else {
                Block &b = blocks.last();
                b.first = std::min(b.first, start);
                b.last = std::max(b.last, start);
                b.end = std::max(b.end, end);
            }
        }
    }

    int nextCandidate(int row, const ViewRange *previous = nullptr) const
    {
        if (row % blockRows || blocks.isEmpty())
            return row;
        while (row / blockRows < blocks.size()) {
            const Block &b = blocks[row / blockRows];
            if (b.intersects(m_tl->m_view) || (previous && b.intersects(*previous)))
                break;
            row += blockRows;
        }
        return row;
    }

    // `budget` caps the slots switched (in or out of view, or to another
    // clip) in this call; the rest follow on later frames (spread()).
    // Until then a clip waiting for its slot is drawn by the clip strips
    // (it has no item drawn) and one waiting to leave keeps its item, so
    // the lanes stay whole. A zoom out across the narrow line switched
    // about 600 slots at once: 50-190 ms in one frame.
    void sync(bool resetAll = false, int budget = std::numeric_limits<int>::max())
    {
        m_spreadTimer.stop();
        int spent = 0;
        bool deferred = false;
        const QVector<Clip> &clips = m_tl->m_state.clips;
        const int n = int(clips.size());
        const bool unbounded = m_tl->m_view.from <= -1e17 && m_tl->m_view.to >= 1e17;
        const int cap = unbounded && n > kMaxWarmSlots ? kMaxWarmSlots : n;
        QHash<int, int> wantIdToRow;
        wantIdToRow.reserve(qMin(cap, 256));
        QVector<int> wantOrder;
        wantOrder.reserve(qMin(cap, 256));
        if (!m_tl->m_selectionIndex.clips.isSharedWith(clips) && !m_tl->m_selectionIndex.clips.isEmpty())
            m_tl->m_selectionIndex = {};
        if (!indexedClips.isSharedWith(clips)) {
            indexedClips = QVector<Clip>();
            blocks.clear();
        }
        const bool pinned = !m_tl->m_pinnedClipIds.isEmpty() || m_tl->m_pinnedTrimLink != 0;
        for (int r = pinned ? 0 : nextCandidate(0); r < n && wantOrder.size() < cap;
             r = pinned ? r + 1 : nextCandidate(r + 1)) {
            const Clip &c = clips.at(r);
            if (shouldShow(c)) {
                wantIdToRow.insert(c.id, r);
                wantOrder.append(r);
            }
        }
        // A reset destroys every delegate, including any Qt is still
        // incubating or one currently dragged/trimmed. Never reset while
        // clips are pinned; wait until the idle sweep after the gesture ends.
        if (!pinned && budget != kSpreadBudget && m_slotToRow.size() > kMaxWarmSlots + 64 && wantOrder.size() <= kMaxWarmSlots) {
            beginResetModel();
            m_slotToRow.clear();
            m_slotToId.clear();
            m_slotInView.clear();
            m_slotDirty.clear();
            m_clipIdToSlot.clear();
            m_warmSlots.clear();
            m_freeSlots.clear();
            m_slotToRow.reserve(wantOrder.size());
            m_slotToId.reserve(wantOrder.size());
            m_slotInView.reserve(wantOrder.size());
            m_slotDirty.reserve(wantOrder.size());
            for (int i = 0; i < wantOrder.size(); ++i) {
                const int r = wantOrder[i];
                const int id = clips.at(r).id;
                m_slotToRow.append(r);
                m_slotToId.append(id);
                m_slotInView.append(true);
                m_slotDirty.append(false);
                m_clipIdToSlot.insert(id, i);
            }
            endResetModel();
            return;
        }
        // 1. Reconcile existing slots: clips leaving view stay warm in their exact slot
        //    (flipping ONLY InViewRole, zero 45-role rebind on back-and-forth scroll/zoom!).
        QVector<int> flippedInView;
        QVector<int> reused;
        for (int s = 0; s < m_slotToRow.size(); ++s) {
            const int id = m_slotToId[s];
            if (id <= 0)
                continue;
            const auto it = wantIdToRow.constFind(id);
            if (it != wantIdToRow.constEnd()) {
                m_slotToRow[s] = *it;
                if (!m_slotInView[s] && spent >= budget) {
                    deferred = true; // comes back next time
                } else if (!m_slotInView[s]) {
                    ++spent;
                    m_slotInView[s] = true;
                    m_warmSlots.removeOne(s);
                    if (m_slotDirty[s]) {
                        m_slotDirty[s] = false;
                        reused.append(s);
                    } else {
                        flippedInView.append(s);
                    }
                }
                wantIdToRow.erase(it);
            } else if (m_slotInView[s]) {
                if (spent >= budget) {
                    deferred = true; // leaves next time; drawn till then
                    continue;
                }
                ++spent;
                m_slotInView[s] = false;
                m_warmSlots.append(s);
                flippedInView.append(s);
            }
        }
        // 2. Assign newly visible clips: free slots first, else append up to kMaxWarmSlots,
        //    else evict the oldest warm LRU slot.
        QVector<QPair<int, int>> toAppend;
        if (!wantIdToRow.isEmpty()) {
            for (const int r : wantOrder) {
                const int id = clips.at(r).id;
                if (!wantIdToRow.contains(id))
                    continue;
                if (spent >= budget && (!m_freeSlots.isEmpty() || !m_warmSlots.isEmpty())) {
                    deferred = true; // a slot to rebind: next time
                    continue;
                }
                int s = -1;
                if (!m_freeSlots.isEmpty()) {
                    s = m_freeSlots.takeLast();
                } else if (int(m_slotToRow.size()) + int(toAppend.size()) >= kMaxWarmSlots && !m_warmSlots.isEmpty()) {
                    s = m_warmSlots.takeFirst();
                    m_clipIdToSlot.remove(m_slotToId[s]);
                }
                if (s >= 0) {
                    ++spent;
                    m_slotToRow[s] = r;
                    m_slotToId[s] = id;
                    m_slotInView[s] = true;
                    m_slotDirty[s] = false;
                    m_clipIdToSlot.insert(id, s);
                    reused.append(s);
                } else {
                    toAppend.append({r, id});
                }
            }
        }
        if (!flippedInView.isEmpty()) {
            // Exclude any slot that got evicted+reused in the same sync.
            if (!reused.isEmpty()) {
                QSet<int> reusedSet(reused.cbegin(), reused.cend());
                flippedInView.removeIf([&](int s) { return reusedSet.contains(s); });
            }
            emitRuns(flippedInView, {Timeline::InViewRole});
        }
        // After modelReset, any slot that stayed parked must still notify QML to hide old clip.
        if (resetAll && !m_freeSlots.isEmpty()) {
            QVector<int> freeSorted = m_freeSlots;
            std::sort(freeSorted.begin(), freeSorted.end());
            emitRuns(freeSorted, {Timeline::IdRole, Timeline::InViewRole});
        }
        if (!reused.isEmpty()) {
            std::sort(reused.begin(), reused.end());
            emitRuns(reused, {});
        }
        if (!toAppend.isEmpty()) {
            const int oldN = int(m_slotToRow.size());
            beginInsertRows({}, oldN, oldN + int(toAppend.size()) - 1);
            for (int i = 0; i < toAppend.size(); ++i) {
                const int s = oldN + i;
                m_slotToRow.append(toAppend[i].first);
                m_slotToId.append(toAppend[i].second);
                m_slotInView.append(true);
                m_slotDirty.append(false);
                m_clipIdToSlot.insert(toAppend[i].second, s);
            }
            endInsertRows();
        }
        if (deferred)
            m_spreadTimer.start();
    }

    // The view moved (a zoom or scroll step): a budget's worth of slots now,
    // the rest a frame at a time.
    void spread() { sync(false, kSpreadBudget); }

    void trimPool()
    {
        if (!m_tl->m_pinnedClipIds.isEmpty() || m_tl->m_pinnedTrimLink != 0)
            return;
        if (m_slotToRow.size() > kMaxWarmSlots + 64 && !m_spreadTimer.isActive())
            sync();
        // Once the view rests, demote oldest warm slots beyond 64 to free and trim trailing free slots.
        QVector<int> parked;
        while (m_warmSlots.size() > 64) {
            const int s = m_warmSlots.takeFirst();
            m_clipIdToSlot.remove(m_slotToId[s]);
            m_slotToId[s] = 0;
            m_slotToRow[s] = -1;
            m_slotInView[s] = false;
            m_slotDirty[s] = false;
            m_freeSlots.append(s);
            parked.append(s);
        }
        if (!parked.isEmpty()) {
            std::sort(parked.begin(), parked.end());
            emitRuns(parked, {Timeline::IdRole, Timeline::InViewRole});
        }
        int keep = int(m_slotToRow.size());
        const int targetFree = 32;
        int excess = int(m_freeSlots.size()) - targetFree;
        while (excess > 0 && keep > 0 && m_slotToRow[keep - 1] < 0) {
            --keep;
            --excess;
        }
        if (keep < m_slotToRow.size()) {
            beginRemoveRows({}, keep, int(m_slotToRow.size()) - 1);
            m_slotToRow.resize(keep);
            m_slotToId.resize(keep);
            m_slotInView.resize(keep);
            m_slotDirty.resize(keep);
            m_freeSlots.removeIf([keep](int s) { return s >= keep; });
            endRemoveRows();
        }
    }

private:
    void notifySourceRange(int first, int last, const QList<int> &roles)
    {
        if (m_slotToRow.isEmpty() || first > last)
            return;
        const int span = last - first + 1;
        QVector<int> hits;
        if (span <= m_slotToRow.size() && last < m_tl->m_state.clips.size()) {
            const auto &clips = m_tl->m_state.clips;
            for (int r = first; r <= last; ++r) {
                const auto it = m_clipIdToSlot.constFind(clips.at(r).id);
                if (it != m_clipIdToSlot.constEnd()) {
                    if (m_slotInView[*it])
                        hits.append(*it);
                    else
                        m_slotDirty[*it] = true;
                }
            }
            if (hits.size() > 1)
                std::sort(hits.begin(), hits.end());
        } else {
            for (int s = 0; s < m_slotToRow.size(); ++s) {
                const int r = m_slotToRow[s];
                if (r >= first && r <= last) {
                    if (m_slotInView[s])
                        hits.append(s);
                    else
                        m_slotDirty[s] = true;
                }
            }
        }
        emitRuns(hits, roles);
    }

    // The slots parked by a row removal that nothing has reused since.
    void flushParked()
    {
        m_parkQueued = false;
        QVector<int> still;
        for (const int s : std::as_const(m_parkPending))
            if (s < m_slotToId.size() && m_slotToId[s] == 0)
                still.append(s);
        m_parkPending.clear();
        std::sort(still.begin(), still.end());
        still.erase(std::unique(still.begin(), still.end()), still.end());
        emitRuns(still, {Timeline::IdRole, Timeline::InViewRole});
    }

    void emitRuns(const QVector<int> &slotsList, const QList<int> &roles)
    {
        if (slotsList.isEmpty())
            return;
        int a = slotsList.first(), b = a;
        for (int i = 1; i < slotsList.size(); ++i) {
            if (slotsList[i] == b + 1) {
                b = slotsList[i];
            } else {
                emit dataChanged(index(a), index(b), roles);
                a = b = slotsList[i];
            }
        }
        emit dataChanged(index(a), index(b), roles);
    }

    Timeline *m_tl;
    bool m_syncDeferred = false;
    QVector<int> m_slotToRow;
    QVector<int> m_slotToId;
    QVector<bool> m_slotInView;
    QVector<bool> m_slotDirty;
    QHash<int, int> m_clipIdToSlot;
    QList<int> m_warmSlots;
    QVector<int> m_freeSlots;
    QVector<int> m_parkPending;
    bool m_parkQueued = false;
    // About a frame apart, so each batch gets drawn before the next.
    static constexpr int kSpreadBudget = 48;
    QTimer m_spreadTimer;
};

Timeline::Timeline(MediaPool *pool, QObject *parent)
    : QAbstractListModel(parent), m_pool(pool), m_state(TimelineState::makeDefault()), m_visibleModel(new VisibleClipsModel(this))
{
    m_sequences.append({1, tr("Sequence 01"), m_state});
    m_open = {1};
    // selection() is read by hundreds of bindings: built once per change.
    // Connected first, so it's cleared before any of them reads it.
    connect(this, &Timeline::selectionChanged, this, [this] { m_selectionListValid = false; m_selectionSummaryValid = false; });
    // What the panels' per-frame reads (propertiesKey, clipParts) can reuse
    // until something they show may have changed.
    const auto bump = [this] { ++m_revision; };
    connect(this, &Timeline::changed, this, bump);
    connect(this, &Timeline::stateChanged, this, bump);
    connect(this, &Timeline::selectionChanged, this, bump);
    connect(this, &Timeline::formatChanged, this, bump);
    connect(this, &Timeline::tracksChanged, this, bump);
    connect(this, &Timeline::sequencesChanged, this, bump);
    connect(this, &QAbstractItemModel::dataChanged, this, bump);
    connect(this, &QAbstractItemModel::modelReset, this, bump);
    connect(this, &QAbstractItemModel::rowsInserted, this, bump);
    connect(this, &QAbstractItemModel::rowsRemoved, this, bump);
    if (m_pool) {
        connect(m_pool, &QAbstractItemModel::dataChanged, this, bump);
        connect(m_pool, &QAbstractItemModel::modelReset, this, bump);
        // Only the rows whose file went offline or came back (every clip
        // re-asked the pool on each offline change before).
        m_offlineSeen = m_pool->offlineSet();
        connect(m_pool, &MediaPool::offlineChanged, this, [this] {
            QSet<QString> current = m_pool->offlineSet();
            QSet<QString> moved = current;
            moved.unite(m_offlineSeen);
            moved.subtract(QSet<QString>(current).intersect(m_offlineSeen));
            m_offlineSeen = std::move(current);
            if (moved.isEmpty())
                return;
            for (int row = 0; row < m_state.clips.size(); ++row)
                if (moved.contains(std::as_const(m_state.clips)[row].path))
                    emit dataChanged(index(row), index(row), {OfflineRole});
        });
    }
    swapHistory();
    m_undo->setUndoLimit(500);
    // First in line, so the per-property signals go out before QML's own
    // handlers of changed() run.
    connect(this, &Timeline::changed, this, &Timeline::checkProperties);
    connect(this, &Timeline::targetsChanged, this, [this] { m_targetsCacheValid = false; });
    fixTargets();
}

// Project tabs own independent command stacks. Commands still target this
// timeline and are usable only after the corresponding document is loaded.
std::shared_ptr<QUndoStack> Timeline::swapHistory(std::shared_ptr<QUndoStack> stack)
{
    auto previous = std::move(m_undo);
    if (previous)
        disconnect(previous.get(), nullptr, this, nullptr);
    m_undo = stack ? std::move(stack) : std::make_shared<QUndoStack>();
    connect(m_undo.get(), &QUndoStack::indexChanged, this, &Timeline::historyChanged);
    connect(m_undo.get(), &QUndoStack::cleanChanged, this, &Timeline::historyChanged);
    m_historySerials.clear();
    emit historyChanged();
    return previous;
}

void Timeline::checkProperties()
{
    Announced &a = m_announced;
    const bool all = !a.valid;
    a.valid = true;
    auto check = [all](auto &held, const auto &now, bool *moved) {
        if (all || !(held == now)) {
            held = now;
            *moved = true;
        }
    };
    bool duration = false, inOut = false, work = false, volume = false, show = false, units = false, tracks = false;
    bool markersMoved = false, captionsMoved = false, styles = false, captionStylesMoved = false;
    check(a.duration, this->duration(), &duration);
    check(a.inPoint, m_state.inPoint, &inOut);
    check(a.outPoint, m_state.outPoint, &inOut);
    check(a.workIn, m_state.workIn, &work);
    check(a.workOut, m_state.workOut, &work);
    check(a.masterVolume, m_state.masterVolume, &volume);
    check(a.showCaptions, m_state.showCaptions, &show);
    check(a.audioUnits, audioUnits(), &units);
    check(a.activeCaptionTrack, m_state.activeCaptionTrack, &tracks);
    check(a.markers, markers(), &markersMoved);
    // The caption lists only when what they're made of moved (shared data
    // compares by pointer); building them was most of each drag step's
    // property check on a captioned sequence.
    const QString format = m_state.displayTime(107892); // the display format's fingerprint
    const bool captionInputs = all || !a.captionsKey.isSharedWith(m_state.captions) || !a.captionTracksKey.isSharedWith(m_state.captionTracks)
                               || !a.captionStylesKey.isSharedWith(m_state.captionStyles) || a.captionTrackKey != m_state.activeCaptionTrack
                               || a.formatKey != format;
    if (captionInputs) {
        // Made before the keys move on: captions() hands back the last list
        // while its keys still match.
        a.captionsKey = {};
        check(a.captions, captions(), &captionsMoved);
        check(a.captionTracks, captionTracks(), &tracks);
        check(a.captionStyles, captionStyles(), &captionStylesMoved);
        a.captionsKey = m_state.captions;
        a.captionTracksKey = m_state.captionTracks;
        a.captionStylesKey = m_state.captionStyles;
        a.captionTrackKey = m_state.activeCaptionTrack;
        a.formatKey = format;
    }
    // Text styles count their uses in title clips, so any clip edit may
    // move them; none (the usual case) is an empty list, quickly.
    if (all || !m_state.textStyles.isEmpty() || !a.textStyles.isEmpty())
        check(a.textStyles, textStyles(), &styles);
    if (duration) emit durationChanged();
    if (inOut) emit inOutChanged();
    if (work) emit workAreaChanged();
    if (volume) emit masterVolumeChanged();
    if (show) emit showCaptionsChanged();
    if (units) emit audioUnitsChanged();
    if (tracks) emit captionTracksChanged();
    if (markersMoved) emit markersChanged();
    if (captionsMoved) emit captionsChanged();
    if (styles) emit textStylesChanged();
    if (captionStylesMoved) emit captionStylesChanged();
}

// ---- Model ------------------------------------------------------------------------

int Timeline::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_state.clips.size();
}

QHash<int, QByteArray> Timeline::roleNames() const
{
    return {{IdRole, "clipId"},         {NameRole, "name"},           {PathRole, "path"},
            {KindRole, "kind"},         {TrackRole, "track"},         {RowRole, "row"},
            {StartRole, "start"},       {DurationRole, "length"},     {InRole, "inPoint"},
            {VideoRole, "isVideo"},     {LinkRole, "link"},           {SelectedRole, "selected"},
            {SourceUsRole, "sourceUs"}, {InUsRole, "inUs"},           {PrevRole, "hasPrev"},
            {NextRole, "hasNext"},      {TransInRole, "transIn"},     {TransOutRole, "transOut"},
            {TransInTypeRole, "transInType"}, {TransOutTypeRole, "transOutType"},
            {SpeedRole, "speed"},       {ReverseRole, "reverse"},     {LabelRole, "label"},
            {EnabledRole, "clipEnabled"}, {EffectCountRole, "effectCount"}, {VolumeRole, "volume"},
            {KeyframedRole, "keyframed"}, {SequenceIdRole, "sequenceId"}, {BandRole, "band"},
            {ThroughRole, "throughEdit"}, {SyncOffsetRole, "syncOffset"}, {DuplicatesRole, "duplicates"},
            {ClipMarkersRole, "clipMarkers"}, {SourceNameRole, "sourceName"},
            {LayoutRole, "layout"}, {ChannelModeRole, "channelMode"}, {SoundTypeRole, "soundType"},
            {FxStateRole, "fxState"}, {HoldRole, "holdAt"}, {InViewRole, "inView"},
            {TransInLeadRole, "transInLead"}, {TransOutLeadRole, "transOutLead"},
            {TransInEaseRole, "transInEase"}, {TransOutEaseRole, "transOutEase"},
            {ShortfallInRole, "shortfallIn"}, {ShortfallOutRole, "shortfallOut"}, {OfflineRole, "offline"},
            {GapBeforeRole, "gapBefore"}, {GapAfterRole, "gapAfter"}};
}

QAbstractItemModel *Timeline::visibleClips() const
{
    return m_visibleModel;
}

void Timeline::setRowsShown(const QString &rowsShown)
{
    if (m_rowsShown == rowsShown)
        return;
    m_rowsShown = rowsShown;
    // Kept as the tracks scrolled out, by uid, when every track has its own:
    // adding or removing a track moves the rows after it at once, and the
    // panel's new string follows only after. Read by row in between, the
    // clips on the rows next to the scrolled-out ones left the pool and
    // came back (a few dozen per Add Track, each made again).
    m_hiddenTrackUids.clear();
    QSet<int> uids;
    m_rowsShownByUid = true;
    for (int t = 0; t < m_state.tracks.size() && m_rowsShownByUid; ++t) {
        const int uid = m_state.tracks[t].uid;
        m_rowsShownByUid = uid != 0 && !uids.contains(uid);
        uids.insert(uid);
        const int r = rowOfTrack(t);
        if (r >= 0 && r < rowsShown.size() && rowsShown.at(r) == QLatin1Char('0'))
            m_hiddenTrackUids.insert(uid);
    }
    if (!m_rowsShownByUid)
        m_hiddenTrackUids.clear();
    if (m_visibleModel)
        m_visibleModel->sync();
}

void Timeline::setPinnedClips(const QVariantList &ids, int trimLink)
{
    QSet<int> next;
    next.reserve(ids.size());
    for (const QVariant &v : ids)
        if (const int id = v.toInt(); id > 0)
            next.insert(id);
    if (next == m_pinnedClipIds && trimLink == m_pinnedTrimLink)
        return;
    m_pinnedClipIds = std::move(next);
    m_pinnedTrimLink = trimLink;
    if (m_visibleModel)
        m_visibleModel->sync();
}

void Timeline::noteDrawn(int id, bool drawn)
{
    if (id <= 0)
        return;
    const bool changed = drawn ? !m_drawnClips.contains(id) : m_drawnClips.remove(id);
    if (!changed)
        return;
    if (drawn)
        m_drawnClips.insert(id);
    emit drawnChanged();
}

void Timeline::trimVisiblePool()
{
    if (m_visibleModel)
        m_visibleModel->trimPool();
}

void Timeline::setViewRange(double from, double to, double minFrames, double wideFrames)
{
    const ViewRange was = m_view;
    if (was.from == from && was.to == to && was.minFrames == minFrames && was.wideFrames == wideFrames)
        return;
    m_view = {from, to, minFrames, wideFrames};
    m_visibleModel->indexViewport();
    // A skipped block cannot have changed, so finish the preceding run
    // at its actual last row, including when the final block is skipped.
    const QList<int> roles{InViewRole};
    int first = -1, last = -1;
    for (int row = m_visibleModel->nextCandidate(0, &was); row < m_state.clips.size();
         row = m_visibleModel->nextCandidate(row + 1, &was)) {
        const Clip &clip = m_state.clips.at(row);
        if (was.contains(clip) == m_view.contains(clip))
            continue;
        if (row != last + 1 && first >= 0) {
            emit dataChanged(index(first), index(last), roles);
            first = -1;
        }
        if (first < 0)
            first = row;
        last = row;
    }
    if (first >= 0)
        emit dataChanged(index(first), index(last), roles);
    if (m_spreadView)
        m_visibleModel->spread();
    else
        m_visibleModel->sync();
}

void Timeline::setViewRangeSpread(double from, double to, double minFrames, double wideFrames)
{
    m_spreadView = true;
    setViewRange(from, to, minFrames, wideFrames);
    m_spreadView = false;
}

void Timeline::setDuplicateMarkers(bool on)
{
    if (m_duplicateMarkers == on)
        return;
    m_duplicateMarkers = on;
    m_derivedValid = false;
    if (!m_state.clips.isEmpty())
        emit dataChanged(index(0), index(int(m_state.clips.size()) - 1), {DuplicatesRole});
    emit duplicateMarkersChanged();
}

const Timeline::Derived &Timeline::derived(int clipId) const
{
    // While a change is being applied rows are read half-way through; they
    // get the values from before, and the ones that moved are announced at
    // the end.
    if (!m_derivedValid && !m_applying) {
        m_derived = computeDerived();
        m_derivedValid = true;
    }
    static const Derived none;
    const auto it = m_derived.constFind(clipId);
    return it == m_derived.constEnd() ? none : *it;
}

QHash<int, Timeline::Derived> Timeline::computeDerived(const QSet<int> *only) const
{
    const QVector<Clip> &clips = m_state.clips;
    QHash<int, Derived> out;
    out.reserve(clips.size());
    // Neighbours on a track: whatever ends where this one starts, and starts
    // where it ends (the first such clip in order, as adjacentBefore() does).
    QHash<QPair<int, qint64>, QVector<int>> byEnd, byStart;
    QHash<int, QVector<int>> byLink;
    QHash<QString, QVector<int>> videoByPath;
    // Each track's clip starts and ends, sorted: a clip's nearest
    // neighbours either side by a search.
    QHash<int, QPair<QVector<qint64>, QVector<qint64>>> edgesByTrack;
    for (int i = 0; i < clips.size(); ++i) {
        const Clip &c = clips[i];
        auto &edges = edgesByTrack[c.track];
        edges.first.append(c.start);
        edges.second.append(c.end());
        byEnd[{c.track, c.end()}].append(i);
        byStart[{c.track, c.start}].append(i);
        if (c.link)
            byLink[c.link].append(i);
        if (m_duplicateMarkers && c.video && c.holdAt < 0)
            videoByPath[c.path].append(i);
    }
    auto first = [&](const QHash<QPair<int, qint64>, QVector<int>> &index, int track, qint64 at, int self) -> const Clip * {
        const auto it = index.constFind({track, at});
        if (it != index.constEnd())
            for (int i : *it)
                if (clips[i].id != self)
                    return &clips[i];
        return nullptr;
    };
    auto range = [](const Clip &c) {
        const double a = c.sourceAt(double(c.start)), b = c.sourceAt(double(c.end()));
        return qMakePair(qMin(a, b), qMax(a, b));
    };
    // Each clip's source range once: worked out per pair, a timeline cut
    // from one long file (250 pieces of an interview) evaluated sourceAt
    // 125,000 times on every edit.
    QVector<QPair<double, double>> ranges(clips.size());
    for (auto &edges : edgesByTrack) {
        std::sort(edges.first.begin(), edges.first.end());
        std::sort(edges.second.begin(), edges.second.end());
    }
    for (const auto &[path, members] : videoByPath.asKeyValueRange())
        for (int i : members)
            if (clips[i].kind == "media")
                ranges[i] = range(clips[i]);
    // Each file's ranges sorted by where they start, with the longest: a
    // clip's overlaps are then found by a search, not by trying every clip
    // of the file (500 clips of one file was 250,000 tries per edit).
    struct Span { double first, second; int index; };
    QHash<QString, QPair<QVector<Span>, double>> sortedByPath;
    if (m_duplicateMarkers)
        for (const auto &[path, members] : videoByPath.asKeyValueRange()) {
            auto &entry = sortedByPath[path];
            double longest = 0;
            for (int i : members) {
                const auto r = clips[i].kind == "media" ? ranges[i] : range(clips[i]);
                entry.first.append({r.first, r.second, i});
                longest = qMax(longest, r.second - r.first);
            }
            std::sort(entry.first.begin(), entry.first.end(), [](const Span &a, const Span &b) { return a.first < b.first; });
            entry.second = longest;
        }
    for (int self = 0; self < clips.size(); ++self) {
        const Clip &clip = clips[self];
        if (only && !only->contains(clip.id))
            continue;
        Derived d;
        const Clip *before = first(byEnd, clip.track, clip.start, clip.id);
        const Clip *after = first(byStart, clip.track, clip.end(), clip.id);
        d.prev = before != nullptr;
        d.next = after != nullptr;
        {
            const auto &[starts, ends] = edgesByTrack[clip.track];
            // The latest end at or before this start, the earliest start at
            // or after this end (this clip's own lie strictly inside).
            const auto e = std::upper_bound(ends.cbegin(), ends.cend(), clip.start);
            if (e != ends.cbegin())
                d.gapBefore = clip.start - *(e - 1);
            const auto s = std::lower_bound(starts.cbegin(), starts.cend(), clip.end());
            if (s != starts.cend())
                d.gapAfter = *s - clip.end();
        }
        // Transitions short of media (as transitionShortfall()): the
        // repeated frames the timeline stripes, worked out with the
        // neighbours here rather than by every box after every edit.
        const auto shortfall = [&](bool head, const Clip *outgoing, const Clip *incoming, qint64 &start, qint64 &end) {
            const qint64 frames = qMin(head ? clip.transIn : clip.transOut, clip.duration);
            if (!outgoing || !incoming || frames <= 0)
                return;
            const qint64 lead = ::transitionLead(clip, head);
            start = qMax<qint64>(0, lead - m_state.roomBefore(*incoming));
            end = qMax<qint64>(0, frames - lead - m_state.roomAfter(*outgoing));
        };
        shortfall(true, before, &clip, d.inStart, d.inEnd);
        shortfall(false, &clip, after, d.outStart, d.outEnd);
        // A through edit at this clip's head: the cut Premiere marks with a dotted line.
        d.through = before && m_state.isThroughEdit(*before, clip);
        // Frames this clip has slipped against its linked partner from the
        // same media; 0 when in sync.
        if (clip.link && clip.holdAt < 0)
            for (int i : byLink.value(clip.link)) {
                const Clip &other = clips[i];
                if (other.id != clip.id && other.video != clip.video && other.path == clip.path && other.holdAt < 0
                    && std::abs(other.speed - clip.speed) < 1e-9 && other.reverse == clip.reverse) {
                    d.syncOffset = qint64(std::llround(double(clip.start) - other.frameAt(clip.sourceAt(double(clip.start)))));
                    break;
                }
            }
        // Stretches of this clip's source that another clip in the sequence
        // also shows: [{from, to (0..1 along the clip), color}]. A clip shows
        // at most 32; past that they'd be slivers on top of each other.
        if (m_duplicateMarkers && clip.video && clip.kind == "media" && clip.holdAt < 0) {
            const auto mine = ranges[self];
            const auto &[spans, longest] = sortedByPath[clip.path];
            // Only spans starting within `longest` before mine and before
            // mine ends can overlap it; taken in clip order, as before.
            const auto lo = std::lower_bound(spans.cbegin(), spans.cend(), mine.first - longest - 1,
                                             [](const Span &a, double v) { return a.first < v; });
            QVarLengthArray<int, 64> overlapping;
            for (auto it = lo; it != spans.cend() && it->first < mine.second; ++it)
                if (qMin(mine.second, it->second) - qMax(mine.first, it->first) >= 0.5)
                    overlapping.append(it->index);
            std::sort(overlapping.begin(), overlapping.end());
            for (int i : overlapping) {
                const Clip &other = clips[i];
                if (other.id == clip.id)
                    continue;
                const auto theirs = clips[i].kind == "media" ? ranges[i] : range(other);
                const double from = qMax(mine.first, theirs.first), to = qMin(mine.second, theirs.second);
                if (to - from < 0.5)
                    continue;
                double x0 = (clip.frameAt(from) - clip.start) / qMax<qint64>(1, clip.duration);
                double x1 = (clip.frameAt(to) - clip.start) / qMax<qint64>(1, clip.duration);
                if (x0 > x1)
                    std::swap(x0, x1);
                d.duplicates.append({qBound(0.0, x0, 1.0), qBound(0.0, x1, 1.0), qMin(clip.id, other.id) % 10});
                if (d.duplicates.size() >= 32)
                    break;
            }
        }
        out.insert(clip.id, std::move(d));
    }
    return out;
}

// Ease In and Ease Out of a clip's transition for the timeline's box, as
// in * 1000 + out in whole percents; -1 where they don't apply (audio
// fades have their own curves, the modern transitions their Easing).
static int transitionEase(const Clip &clip, bool head)
{
    const QString &type = head ? clip.transInType : clip.transOutType;
    if ((head ? clip.transIn : clip.transOut) <= 0 || !clip.video || !transitions::eases(type))
        return -1;
    const QVariantMap &settings = head ? clip.transInSettings : clip.transOutSettings;
    const double fallback = transitions::easeDefault(type);
    const QVariant in = settings.value("easeIn"), out = settings.value("easeOut");
    return qBound(0, qRound(in.isValid() ? in.toDouble() : fallback), 100) * 1000
           + qBound(0, qRound(out.isValid() ? out.toDouble() : fallback), 100);
}

QVariant Timeline::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_state.clips.size())
        return {};
    const Clip &clip = m_state.clips[index.row()];
    switch (role) {
    case IdRole: return clip.id;
    case NameRole: return clip.name;
    case PathRole: return clip.path;
    case KindRole: return clip.kind;
    case TrackRole: return clip.track;
    case RowRole: return rowOfTrack(clip.track);
    case StartRole: return clip.start;
    case InViewRole: return m_view.contains(clip);
    // Frames of each transition before the cut (its Alignment): a role, so
    // only the edited clip's boxes follow an edit.
    case TransInLeadRole: return ::transitionLead(clip, true);
    case TransOutLeadRole: return ::transitionLead(clip, false);
    case TransInEaseRole: return transitionEase(clip, true);
    case TransOutEaseRole: return transitionEase(clip, false);
    case DurationRole: return clip.duration;
    case InRole: return clip.in;
    case VideoRole: return clip.video;
    case LinkRole: return clip.link;
    case SelectedRole: return m_selection.contains(clip.id);
    case SourceUsRole: return clip.sourceUs;
    case InUsRole: return m_state.framesToUs(clip.in);
    case PrevRole: return derived(clip.id).prev;
    case NextRole: return derived(clip.id).next;
    case GapBeforeRole: return derived(clip.id).gapBefore;
    case GapAfterRole: return derived(clip.id).gapAfter;
    case TransInRole: return clip.transIn;
    case TransOutRole: return clip.transOut;
    case TransInTypeRole: return clip.transInType;
    case TransOutTypeRole: return clip.transOutType;
    case SpeedRole: return clip.speed;
    case HoldRole: return clip.holdAt;
    case ReverseRole: return clip.reverse;
    case LabelRole: return clip.label;
    case EnabledRole: return clip.enabled;
    case EffectCountRole: {
        int count = 0;
        for (const Effect &effect : clip.effects)
            if (const EffectDef *def = effects::find(effect.type); def && !def->intrinsic)
                ++count;
        return count;
    }
    case FxStateRole: {
        // The fx badge's color, as in Premiere: 1 Motion, Opacity, Volume
        // or another fixed effect changed; 2 an effect applied; 4 the
        // master clip has effects (the red underline).
        int state = 0;
        for (const Effect &effect : clip.effects) {
            const EffectDef *def = effects::find(effect.type);
            if (!def)
                continue;
            if (!def->intrinsic) {
                state |= 2;
                continue;
            }
            if (!effect.enabled)
                state |= 1;
            for (const ParamDef &pd : def->params) {
                const auto it = effect.params.constFind(pd.key);
                if (it != effect.params.constEnd() && (it->animated() || std::abs(it->value - pd.defaultValue) > 1e-9))
                    state |= 1;
            }
        }
        if (clip.kind == "media" && m_state.masterEffects.contains(clip.path))
            state |= 4;
        return state;
    }
    case VolumeRole: return clip.param("volume", "level", clip.in, 0);
    case KeyframedRole:
        for (const Effect &effect : clip.effects)
            for (const Param &param : effect.params)
                if (param.animated())
                    return true;
        return false;
    case SequenceIdRole: return clip.sequenceId;
    case BandRole: {
        // The rubber band's level and keys, positioned 0..1 along the clip:
        // Opacity, Volume, or with Show Clip Keyframes > Time Remapping the Speed.
        const BandTarget target = bandTarget(clip);
        const Effect *effect = target.index >= 0 ? &clip.effects[target.index] : clip.effect(target.type);
        if (!effect)
            return {};
        static const Param none;
        const auto found = effect->params.constFind(target.key);
        const Param &param = found != effect->params.constEnd() ? *found : none;
        QVariantList keys;
        const bool speed = target.kind == QLatin1String("speed");
        const auto &k = param.keys;
        for (int i = 0; i < k.size(); ++i) {
            const Keyframe &key = k[i];
            QVariantMap entry{{"x", (clip.frameAt(key.time) - clip.start) / qMax<qint64>(1, clip.duration)},
                              {"y", target.toBand(key.value)}, {"time", key.time},
                              {"frame", clip.frameAt(key.time)}, {"interpolation", key.interpolation}};
            // Speed keys' halves (dragSpeedKey): a Linear key before a Hold
            // one is a left half, that Hold key the right; a Hold key alone
            // is both, together.
            if (speed) {
                const bool hold = key.interpolation == 1;
                entry.insert("half", !hold && i + 1 < k.size() && k[i + 1].interpolation == 1 ? "left"
                                     : hold && i > 0 && k[i - 1].interpolation != 1 ? "right"
                                     : hold ? "whole" : "");
            }
            keys.append(entry);
        }
        return QVariantMap{{"level", target.toBand(param.value)}, {"keys", keys},
                           {"effect", int(effect - clip.effects.constData())}, {"key", target.key}, {"kind", target.kind}};
    }
    case ThroughRole: return derived(clip.id).through;
    case SyncOffsetRole: return derived(clip.id).syncOffset;
    case DuplicatesRole: {
        QVariantList list;
        for (const Derived::Duplicate &d : derived(clip.id).duplicates)
            list.append(QVariantMap{{"from", d.from}, {"to", d.to}, {"color", d.color}});
        return list;
    }
    case ShortfallInRole: {
        const Derived &d = derived(clip.id);
        return QVariantMap{{"start", d.inStart}, {"end", d.inEnd}};
    }
    case OfflineRole:
        return clip.kind == QLatin1String("media") && !clip.path.isEmpty() && m_pool && m_pool->isOffline(clip.path);
    case ShortfallOutRole: {
        const Derived &d = derived(clip.id);
        return QVariantMap{{"start", d.outStart}, {"end", d.outEnd}};
    }
    case ClipMarkersRole: {
        QVariantList list;
        for (const Marker &marker : clip.markers) {
            const double at = clip.frameAt(double(marker.frame));
            if (at < clip.start - 0.5 || at > clip.end() + 0.5)
                continue;
            list.append(QVariantMap{{"x", (at - clip.start) / qMax<qint64>(1, clip.duration)}, {"frame", marker.frame},
                                    {"name", marker.name}, {"comment", marker.comment}, {"color", marker.color}});
        }
        return list;
    }
    case SourceNameRole:
        if (clip.kind == "sequence") {
            const int i = entryIndex(clip.sequenceId);
            return i >= 0 ? m_sequences[i].name : clip.name;
        }
        return clip.path.isEmpty() ? clip.name : clip.path.mid(clip.path.lastIndexOf(u'/') + 1);
    // Audio: 1 mono, 2 stereo, 6 5.1; which source channels it plays; and
    // its Audio Studio type, for the waveform lanes and the clip's badge.
    case LayoutRole:
        return clip.layout();
    case ChannelModeRole:
        return clip.channels;
    case SoundTypeRole:
        return clip.soundType;
    }
    return {};
}

// ---- Sequences and state ------------------------------------------------------------

int Timeline::entryIndex(int id) const
{
    // By id, checked on every hit (the list is replaced and reordered in
    // many places): a miss or a moved entry rebuilds it, so it never lies.
    // SourceNameRole asked it per nested clip per read, linearly.
    if (const auto it = m_entryIndex.constFind(id); it != m_entryIndex.constEnd() && *it < m_sequences.size()
                                                     && m_sequences[*it].id == id)
        return *it;
    if (m_entryIndex.size() == m_sequences.size() && !m_entryIndex.contains(id)) {
        // Every entry indexed and still in place: not there at all.
        bool current = true;
        for (auto it = m_entryIndex.cbegin(); it != m_entryIndex.cend() && current; ++it)
            current = *it < m_sequences.size() && m_sequences[*it].id == it.key();
        if (current)
            return -1;
    }
    m_entryIndex.clear();
    m_entryIndex.reserve(m_sequences.size());
    for (int i = 0; i < m_sequences.size(); ++i)
        m_entryIndex.insert(m_sequences[i].id, i);
    return m_entryIndex.value(id, -1);
}

const TimelineState &Timeline::stateOf(const SequenceEntry &entry) const
{
    return entry.id == m_active ? m_state : entry.state;
}

QVector<SequenceEntry> Timeline::library() const
{
    QVector<SequenceEntry> list = m_sequences;
    const int index = entryIndex(m_active);
    if (index >= 0)
        list[index].state = m_state;
    return list;
}

SequenceSet Timeline::scene() const
{
    SequenceSet set;
    set.root = m_active;
    for (const SequenceEntry &entry : m_sequences)
        set.sequences.insert(entry.id, entry.id == m_active ? m_state : entry.state);
    return set;
}

QVariantMap Timeline::pixelBlurStatus(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {{"state", "off"}};
    const Compositor::MediaSource source = Compositor::mediaSource(m_state, *clip);
    if (source.blurred)
        return {{"state", "ready"}, {"progress", 1.0}};
    if (const Effect *blur = clip->effect("pixelMotionBlur"); !source.stabilizing.isEmpty() && blur && blur->enabled)
        return {{"state", "stabilizing"}};
    if (source.blurring.isEmpty())
        return {{"state", "off"}};
    double progress = 0;
    const int step = MediaJobs::instance()->state(source.blurring, &progress);
    if (step >= 1)
        return {{"state", "rendering"}, {"progress", progress}};
    if (step == 0)
        return {{"state", "waiting"}};
    return {{"state", MediaJobs::instance()->failed(source.blurring) ? "failed" : "idle"}};
}

bool Timeline::renderPixelBlur(int id)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    QVector<MediaJob> missing;
    Compositor::mediaSource(m_state, *clip, &missing);
    if (missing.isEmpty())
        return false;
    // The first missing render is the one the rest wait for.
    MediaJobs::instance()->request(missing.first(), true);
    return true;
}

QString Timeline::activeName() const
{
    const int index = entryIndex(m_active);
    return index >= 0 ? m_sequences[index].name : QString();
}

QVariantList Timeline::sequences() const
{
    QVariantList list;
    list.reserve(m_sequences.size());
    for (const SequenceEntry &entry : m_sequences) // ids only: no library() copy
        list.append(sequenceInfo(entry.id));
    return list;
}

QVariantList Timeline::openSequences() const
{
    QVariantList list;
    for (const int id : m_open)
        list.append(sequenceInfo(id));
    return list;
}

QVariantMap Timeline::sequenceInfo(int id) const
{
    const int index = entryIndex(id);
    if (index < 0)
        return {};
    const SequenceEntry &entry = m_sequences[index];
    const TimelineState &state = id == m_active ? m_state : entry.state;
    const double rate = state.fps();
    return {{"id", entry.id},
            {"name", entry.name},
            {"path", QString("sequence://%1").arg(entry.id)},
            {"width", state.width},
            {"height", state.height},
            {"fps", rate},
            {"fpsNum", state.fpsNum},
            {"fpsDen", state.fpsDen},
            {"durationFrames", state.duration()},
            {"durationUs", state.framesToUs(state.duration())},
            {"durationText", state.displayTime(state.duration())},
            {"multicam", state.multicam},
            {"summary", QString("%1 × %2 · %3 fps").arg(state.width).arg(state.height)
                            .arg(rate, 0, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 2)}};
}

void Timeline::loadActive(const TimelineState &state)
{
    beginResetModel();
    m_state = state;
    m_state.assignMarkerIds();
    m_state.assignTrackIds();
    m_derivedValid = false;
    m_selectionListValid = false;
    m_selectionSummaryValid = false;
    m_selection.clear();
    m_selectionUndo.clear();
    m_selectionRedo.clear();
    // Worked out now rather than inside the first delegate's binding.
    m_derived = computeDerived();
    m_derivedValid = true;
    endResetModel();
    fixTargets();
    emit formatChanged();
    emit tracksChanged();
    emit selectionChanged();
    emit changed();
    emit stateChanged();
    m_announcedSequences = sequences();
    emit sequencesChanged();
}

void Timeline::switchTo(int id)
{
    if (id == m_active || entryIndex(id) < 0)
        return;
    const int current = entryIndex(m_active);
    if (current >= 0)
        m_sequences[current].state = m_state;
    m_selections.insert(m_active, m_selection);
    m_active = id;
    if (!m_open.contains(id))
        m_open.append(id);
    // The rows are diffed by id (applyState) rather than every delegate
    // torn down and made again, and the sequence's own selection returns.
    TimelineState next = m_sequences[entryIndex(id)].state;
    next.assignMarkerIds();
    m_selection = m_selections.take(id);
    m_selectionListValid = false;
    m_selectionSummaryValid = false;
    m_selectionUndo.clear();
    m_selectionRedo.clear();
    applyState(id, next, false);
    emit selectionChanged();
    // Ducking measured while it was in the background: drawn now.
    if (m_duckPending.remove(id)) {
        m_forceDuck = true;
        edit(tr("Update Ducking"), [](TimelineState &) {}, QStringLiteral("autoDuck"));
    }
}

void Timeline::reset(const QVector<SequenceEntry> &sequences, int active, const QList<int> &open)
{
    ++m_projectSerial;
    m_sequences = sequences;
    if (m_sequences.isEmpty())
        m_sequences.append({1, tr("Sequence 01"), TimelineState::makeDefault()});
    int maxId = 0;
    for (const SequenceEntry &entry : m_sequences)
        maxId = qMax(maxId, entry.id);
    m_nextSequence = maxId + 1;
    m_active = entryIndex(active) >= 0 ? active : m_sequences.first().id;
    m_open.clear();
    // Timeline preferences: reopen the project's sequence tabs, or just the active one.
    for (const int id : open)
        if (m_prefs.restoreOpen && entryIndex(id) >= 0 && !m_open.contains(id))
            m_open.append(id);
    if (!m_open.contains(m_active))
        m_open.append(m_active);
    m_undo->clear();
    m_undo->setClean();
    // Each step holds its own copy of the clip list (unchanged ones are
    // shared): the step count follows the project's size, about 256 MB of
    // clip lists at most, between 50 and 500 steps. Set here, while the
    // stack is empty (Qt allows it only then).
    {
        qint64 largest = 1;
        for (const SequenceEntry &entry : m_sequences)
            largest = std::max<qint64>(largest, entry.state.clips.size());
        const qint64 perStep = largest * qint64(sizeof(Clip) + 256);
        m_undo->setUndoLimit(int(std::clamp<qint64>(Settings::memoryBudget(256ll << 20) / perStep, 50, 500)));
    }
    m_selections.clear();
    // Another project: copied nests would name its sequences of the same
    // id (wrong content, or a sequence inside itself), and the copied
    // effects' source clip id an unrelated clip. Media clips still paste.
    const auto notNest = [](const Clip &clip) { return clip.kind == QLatin1String("sequence"); };
    m_clipboard.removeIf(notNest);
    m_rangeClipboard.removeIf(notNest);
    m_effectSource.id = 0;
    m_previewCompositor.reset();
    loadActive(m_sequences[entryIndex(m_active)].state);
    emit historyChanged();
}

void Timeline::reset(const TimelineState &state)
{
    reset({{1, tr("Sequence 01"), state}}, 1);
}

void Timeline::applyLibrary(const QVector<SequenceEntry> &sequences, int active)
{
    m_sequences = sequences;
    int maxId = 0;
    for (const SequenceEntry &entry : m_sequences)
        maxId = qMax(maxId, entry.id);
    m_nextSequence = qMax(m_nextSequence, maxId + 1);
    m_open.removeIf([this](int id) { return entryIndex(id) < 0; });
    const int previous = m_active;
    m_active = entryIndex(active) >= 0 ? active : m_sequences.first().id;
    if (!m_open.contains(m_active))
        m_open.append(m_active);
    // A library change (new, rename, delete sequence, nest) that leaves the
    // open sequence showing: its rows are diffed, or left alone when it's
    // unchanged, instead of a reset that rebuilt every clip delegate.
    if (m_active == previous) {
        TimelineState next = m_sequences[entryIndex(m_active)].state;
        next.assignMarkerIds();
        if (next == m_state) {
            if (const QVariantList list = Timeline::sequences(); list != m_announcedSequences) {
                m_announcedSequences = list;
                emit sequencesChanged();
            }
        } else {
            applyState(m_active, next);
            m_announcedSequences = Timeline::sequences();
            emit sequencesChanged();
        }
        return;
    }
    loadActive(m_sequences[entryIndex(m_active)].state);
}

// Everything computeDerived() reads from a clip: neighbours, through
// edits, sync offsets and duplicate frames all follow from these.
bool Timeline::samePlacement(const Clip &a, const Clip &b)
{
    if (a.track != b.track || a.start != b.start || a.duration != b.duration || a.in != b.in || a.sourceUs != b.sourceUs
        || a.speed != b.speed || a.reverse != b.reverse || a.holdAt != b.holdAt || a.video != b.video || a.link != b.link
        || a.transIn != b.transIn || a.transOut != b.transOut || a.sequenceId != b.sequenceId || a.kind != b.kind || a.path != b.path
        || a.transInSettings != b.transInSettings || a.transOutSettings != b.transOutSettings)
        return false;
    // Time Remapping moves sourceAt and frameAt.
    const Param *ra = a.remap(), *rb = b.remap();
    return ra == rb || (ra && rb && *ra == *rb);
}

// The roles that differ when a clip only moved in time, or in time and
// track; empty (every role) for any other change. Band and clip markers
// are placed against the clip's start, so they go along.
QList<int> Timeline::movedRoles(const Clip &was, const Clip &now)
{
    // One compare with the placement masked out (the copy only bumps
    // reference counts). Clip markers sit relative to the clip, so a move
    // leaves them as they were; the band carries absolute key frames.
    Clip probe = was;
    probe.start = now.start;
    probe.track = now.track;
    if (!(probe == now))
        return {};
    if (was.track != now.track)
        return {StartRole, TrackRole, RowRole, BandRole, InViewRole};
    // The band places its keys in sequence frames; one without keys (most
    // clips) reads the same after a move, and making its map again for
    // each of the hundreds of clips a ripple shifts was a third of the
    // update the clip items got.
    for (const Effect &effect : now.effects)
        for (const Param &param : effect.params)
            if (!param.keys.isEmpty())
                return {StartRole, BandRole, InViewRole};
    return {StartRole, InViewRole};
}

void Timeline::applyState(int sequenceId, const TimelineState &incoming, bool keepView)
{
    // Undo restores edits, not how tall I've made the tracks since.
    TimelineState next = incoming;
    if (keepView && sequenceId == m_active && next.tracks.size() == m_state.tracks.size())
        for (int i = 0; i < next.tracks.size(); ++i)
        {
            next.tracks[i].height = m_state.tracks[i].height;
            next.tracks[i].keyframes = m_state.tracks[i].keyframes;
        }
    if (sequenceId != m_active) {
        // Undo reaching into a sequence that isn't open: show it, as Premiere does.
        const int index = entryIndex(sequenceId);
        if (index < 0)
            return;
        m_sequences[index].state = next;
        ++m_sequenceRevisions[sequenceId];
        switchTo(sequenceId);
        return;
    }
    const bool format = next.fpsNum != m_state.fpsNum || next.fpsDen != m_state.fpsDen || next.width != m_state.width
                        || next.height != m_state.height
                        // a first HDR clip's color setup (and its undo)
                        || next.settings.workingColorSpace != m_state.settings.workingColorSpace
                        || next.settings.colorFromClip != m_state.settings.colorFromClip;
    const bool tracksDiffer = next.tracks != m_state.tracks || next.submixes != m_state.submixes;
    const bool clipsShared = next.clips.isSharedWith(m_state.clips);

    // Most edits (a value, a trim, a drag step) keep every clip in its row:
    // then rows match by position, without hashing every clip's id.
    bool sameRows = clipsShared || next.clips.size() == m_state.clips.size();
    if (!clipsShared) {
        for (int i = 0; sameRows && i < next.clips.size(); ++i)
            sameRows = next.clips.at(i).id == m_state.clips.at(i).id;
    }
    QHash<int, int> nextRows;
    if (!sameRows)
        for (int i = 0; i < next.clips.size(); ++i)
            nextRows.insert(next.clips.at(i).id, i);
    const auto inNext = [&](int id) { return sameRows ? true : nextRows.contains(id); };
    if (!sameRows) {
        m_selectionListValid = false; // in clip order, which moved
        m_selectionSummaryValid = false;
    }
    if (!m_derivedValid) {
        m_derived = computeDerived();
        m_derivedValid = true;
    }
    m_applying = true;
    // An edit that leaves every clip where it was (a value, an effect, a
    // label, or an empty track added without touching clips) can't change
    // neighbours, through edits or duplicates.
    bool placementChanged = format || (tracksDiffer && !clipsShared);
    bool everyDerived = format || (tracksDiffer && !clipsShared);
    QSet<int> touchedTracks, touchedLinks;
    QSet<QString> touchedPaths;
    const auto touch = [&](const Clip &c) {
        touchedTracks.insert(c.track);
        if (c.link)
            touchedLinks.insert(c.link);
        touchedPaths.insert(c.path);
    };

    // Announce contiguous removals together. A sequence switch can
    // replace every clip: each rowsRemoved walks the visible slot pool.
    if (!sameRows) {
        for (int last = m_state.clips.size() - 1; last >= 0;) {
            if (nextRows.contains(m_state.clips.at(last).id)) {
                --last;
                continue;
            }
            int first = last;
            while (first > 0 && !nextRows.contains(m_state.clips.at(first - 1).id))
                --first;
            placementChanged = true;
            everyDerived = true;
            beginRemoveRows({}, first, last);
            if (first == 0 && last + 1 == m_state.clips.size())
                m_state.clips = QVector<Clip>();
            else
                m_state.clips.remove(first, last - first + 1);
            endRemoveRows();
            last = first - 1;
        }
    }

    // Tracks added or removed: the targets (track indices) follow their
    // tracks, rather than now naming whichever track moved into the index.
    if (next.tracks.size() != m_state.tracks.size()) {
        const QVector<Track> &was = m_state.tracks, &now = next.tracks;
        QVector<int> moved(was.size(), -1);
        // Line the two lists up: the same track in the same order on both
        // sides, the extra ones on the longer side skipped.
        for (int i = 0, j = 0; i < was.size() && j < now.size();) {
            if (was[i] == now[j]) {
                moved[i++] = j++;
            } else if (now.size() > was.size()) {
                ++j; // a track inserted here
            } else {
                ++i; // this track removed
            }
        }
        auto follow = [&](int track) { return track >= 0 && track < moved.size() ? moved[track] : -1; };
        const int video = m_videoTarget, audio = m_audioTarget;
        if (const int v = follow(m_videoTarget); v >= 0)
            m_videoTarget = v;
        if (const int a = follow(m_audioTarget); a >= 0)
            m_audioTarget = a;
        QSet<int> extras;
        for (const int t : std::as_const(m_extraTargets))
            if (const int n = follow(t); n >= 0)
                extras.insert(n);
        if (extras != m_extraTargets || video != m_videoTarget || audio != m_audioTarget) {
            m_extraTargets = extras;
            emit targetsChanged();
        }
    }
    // What a track change can change in a clip that stayed put: its row
    // (tracks added or removed before it), and its band (the track's
    // keyframe choice). Worked out from the tracks before and after, so a
    // track added or a height changed doesn't make every clip read its
    // band again (a map of keys turned into a JS object per clip).
    const QVector<Track> tracksBefore = m_state.tracks;
    QVector<int> rowsBefore;
    if (tracksDiffer) {
        rowsBefore.resize(tracksBefore.size());
        for (int t = 0; t < tracksBefore.size(); ++t)
            rowsBefore[t] = rowOfTrack(t);
    }
    m_state.tracks = next.tracks;
    const auto keyframesOf = [](const QVector<Track> &tracks, int track) {
        return track >= 0 && track < tracks.size() ? tracks.at(track).keyframes : QString();
    };
    // The roles a placement-only change (start or track) touches; empty
    // (every role) for any other change.
    const auto placedRoles = [&](const Clip &was, const Clip &now) {
        QList<int> roles;
        if (movedRoles(was, now).isEmpty())
            return roles;
        const bool moved = was.start != now.start;
        if (moved)
            roles << StartRole << InViewRole;
        if (was.track != now.track)
            roles << TrackRole;
        if ((was.track >= 0 && was.track < rowsBefore.size() ? rowsBefore.at(was.track) : -1) != rowOfTrack(now.track))
            roles << RowRole;
        if (moved || keyframesOf(tracksBefore, was.track) != keyframesOf(m_state.tracks, now.track))
            roles << BandRole;
        return roles;
    };
    QSet<int> present;
    // Rows are announced in runs: one dataChanged for each stretch of
    // neighbouring rows with the same roles, not one per clip (a track
    // added above the audio tracks moves every audio clip's track).
    int runFirst = -1, runLast = -1;
    QList<int> runRoles;
    const auto flushRun = [&] {
        if (runFirst >= 0)
            emit dataChanged(index(runFirst), index(runLast), runRoles);
        runFirst = -1;
    };
    const auto announce = [&](int row, const QList<int> &roles) {
        if (runFirst >= 0 && row == runLast + 1 && roles == runRoles) {
            runLast = row;
            return;
        }
        flushRun();
        runFirst = runLast = row;
        runRoles = roles;
    };
    if (clipsShared) {
        if (tracksDiffer) {
            // Clips are untouched (shared CoW buffer): precompute per-track roles in O(tracks)
            // instead of comparing all N clips element-by-element.
            QVector<QList<int>> trackRoles(tracksBefore.size());
            bool anyTrackRole = false;
            for (int t = 0; t < tracksBefore.size(); ++t) {
                QList<int> roles;
                if (rowsBefore.at(t) != rowOfTrack(t))
                    roles << RowRole;
                if (keyframesOf(tracksBefore, t) != keyframesOf(m_state.tracks, t))
                    roles << BandRole;
                if (!roles.isEmpty()) {
                    trackRoles[t] = std::move(roles);
                    anyTrackRole = true;
                }
            }
            if (anyTrackRole) {
                for (int row = 0; row < m_state.clips.size(); ++row) {
                    const int t = m_state.clips.at(row).track;
                    if (t >= 0 && t < trackRoles.size() && !trackRoles.at(t).isEmpty())
                        announce(row, trackRoles.at(t));
                }
            }
        }
    } else {
        // For a value, gain, trim or effect edit, publish the new array once.
        // Keep the old one for role comparisons instead of detaching and
        // patching a temporary copy of every clip before discarding it.
        const QVector<Clip> previous = sameRows ? m_state.clips : QVector<Clip>();
        if (sameRows)
            m_state.clips = next.clips;
        for (int row = 0; row < m_state.clips.size(); ++row) {
            const Clip &was = sameRows ? previous.at(row) : m_state.clips.at(row);
            const Clip &updated = next.clips.at(sameRows ? row : nextRows.value(was.id));
            if (!sameRows)
                present.insert(updated.id);
            if (tracksDiffer && updated == was) {
                // A track changed (mute, a height, a band choice) but not the
                // clip: only what the track decides, its row and band, and only
                // if they changed, not every role of every clip delegate.
                const QList<int> roles = placedRoles(updated, updated);
                if (!roles.isEmpty())
                    announce(row, roles);
            } else if (tracksDiffer) {
                // A clip that only changed track (its track index moved with a
                // track added or removed before it) reads what moved and what
                // the tracks decide; any other change, every role.
                const QList<int> roles = placedRoles(was, updated);
                if (!sameRows)
                    m_state.clips[row] = updated;
                announce(row, roles);
            } else if (!(updated == was)) {
                if (!samePlacement(was, updated)) {
                    placementChanged = true;
                    touch(was);
                    touch(updated);
                }
                // A clip that only moved (a ripple shifts hundreds) announces
                // just what moved: with no roles every delegate re-read all of
                // them and re-ran every binding, over half of a ripple edit.
                const QList<int> roles = movedRoles(was, updated);
                if (!sameRows)
                    m_state.clips[row] = updated;
                announce(row, roles);
            }
        }
    }
    flushRun();
    QVector<Clip> added;
    if (!sameRows && present.isEmpty())
        added = next.clips;
    else if (!sameRows)
        for (const Clip &clip : std::as_const(next.clips))
            if (!present.contains(clip.id))
                added.append(clip);
    if (!added.isEmpty()) {
        placementChanged = true;
        everyDerived = true;
        beginInsertRows({}, m_state.clips.size(), m_state.clips.size() + added.size() - 1);
        if (m_state.clips.isEmpty())
            m_state.clips = added;
        else
            m_state.clips += added;
        endInsertRows();
    }

    if (sameRows) {
        // Every row now equals next's, in its order: take next's clip list
        // itself, which the undo command holds too (and the next edit's
        // "before" will), instead of keeping a second copy of every clip
        // per undo step.
        m_state = next;
    } else {
        QVector<Clip> rows = m_state.clips;
        m_state = next;
        m_state.clips = rows;
    }
    // Only the rows whose neighbour-dependent values changed.
    if (!placementChanged) {
        m_applying = false;
        m_visibleModel->flushDeferredSync();
    } else {
        QSet<int> only;
        if (!everyDerived) {
            for (const Clip &c : std::as_const(m_state.clips))
                if (touchedTracks.contains(c.track) || (c.link && touchedLinks.contains(c.link))
                    || (m_duplicateMarkers && touchedPaths.contains(c.path)))
                    only.insert(c.id);
            everyDerived = only.size() * 2 > m_state.clips.size();
        }
        QHash<int, Derived> fresh = computeDerived(everyDerived ? nullptr : &only);
        QVector<int> moved;
        for (int row = 0; row < m_state.clips.size(); ++row) {
            const int id = m_state.clips.at(row).id;
            if (!everyDerived && !only.contains(id))
                continue;
            const auto was = m_derived.constFind(id);
            const auto now = fresh.constFind(id);
            if (was == m_derived.constEnd() || now == fresh.constEnd() || !(*was == *now))
                moved.append(row);
        }
        if (everyDerived) {
            m_derived = std::move(fresh);
        } else {
            for (auto it = fresh.begin(); it != fresh.end(); ++it)
                m_derived.insert(it.key(), std::move(it.value()));
        }
        m_applying = false;
        if (!moved.isEmpty()) {
            static const QList<int> derivedRoles{PrevRole, NextRole, ThroughRole, SyncOffsetRole, DuplicatesRole,
                                                 ShortfallInRole, ShortfallOutRole, GapBeforeRole, GapAfterRole};
            int a = moved.first(), b = a;
            for (int i = 1; i < moved.size(); ++i) {
                if (moved[i] == b + 1)
                    b = moved[i];
                else {
                    emit dataChanged(index(a), index(b), derivedRoles);
                    a = b = moved[i];
                }
            }
            emit dataChanged(index(a), index(b), derivedRoles);
        }
        m_visibleModel->flushDeferredSync();
    }

    QSet<int> selection = m_selection;
    selection.removeIf([&](int id) { return !inNext(id); });
    if (selection != m_selection) {
        m_selection = selection;
        m_selectionListValid = false;
        m_selectionSummaryValid = false;
        emit selectionChanged();
    }
    fixTargets();
    if (format)
        emit formatChanged();
    if (tracksDiffer)
        emit tracksChanged();
    static const bool timing = qEnvironmentVariableIntValue("A1EDIT_PERF") > 1;
    QElapsedTimer clock;
    clock.start();
    ++m_sequenceRevisions[m_active];
    emit changed();
    const qint64 a = clock.nsecsElapsed();
    emit stateChanged();
    const qint64 b = clock.nsecsElapsed();
    // The sequence list (names, sizes, lengths) rarely moves with an edit:
    // announce it only when it did, or every drag step rebuilds the bins.
    // Only the open sequence changes in an edit: its entry alone is made and
    // compared while the list is the same length (sequences() made every
    // entry and found each by a linear search).
    const int activeIndex = entryIndex(m_active);
    if (activeIndex >= 0 && m_announcedSequences.size() == m_sequences.size()) {
        if (QVariantMap info = sequenceInfo(m_active); m_announcedSequences.at(activeIndex) != info) {
            m_announcedSequences[activeIndex] = std::move(info);
            emit sequencesChanged();
        }
    } else if (const QVariantList list = sequences(); list != m_announcedSequences) {
        m_announcedSequences = list;
        emit sequencesChanged();
    }
    if (timing)
        qInfo("applyState: changed %.1f ms, stateChanged %.1f ms, sequencesChanged %.1f ms", a / 1e6, (b - a) / 1e6, (clock.nsecsElapsed() - b) / 1e6);
}

template <typename Edit>
bool Timeline::edit(const QString &label, Edit &&apply, const QString &mergeKey)
{
    if (m_readOnly) {
        m_forceDuck = false; // a refused forced update mustn't leak into the next edit
        // Said once, not for every step of a drag.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_readOnlyToldMs > 3000)
            emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        m_readOnlyToldMs = now;
        return false;
    }
    TimelineState next = m_state;
    apply(next);
    keepLockedClips(next);
    // Guarantee no edit can leave a zero-length clip behind (#71) without
    // detaching a shared CoW clips buffer on track/marker-only edits.
    const bool clipsShared = next.clips.isSharedWith(m_state.clips);
    if (!clipsShared && std::any_of(next.clips.cbegin(), next.clips.cend(), [](const Clip &c) { return c.duration <= 0; }))
        next.clips.removeIf([](const Clip &c) { return c.duration <= 0; });
    next.assignMarkerIds();
    if (!clipsShared)
        next.applyRove(m_state);
    const bool same = next == m_state;
    if (same && !m_forceDuck)
        return false;
    // Inside an atomic batch (e.g. AI edit.batch), mutate m_state directly and
    // defer StateCommand + applyState() + auto-duck until endBatch() / flushBatch().
    if (m_batchDepth > 0 && m_active == m_batchSeq) {
        m_state = std::move(next);
        if (m_batchLabel.isEmpty())
            m_batchLabel = label;
        m_batchDirty = true;
        return true;
    }
    // Compared again only when ducking may have changed something (it was
    // a second full compare of every clip on every drag step).
    const bool needDuck = !m_skipAutoDuck && (!clipsShared || m_hasAutoDuck || m_forceDuck);
    const bool ducked = needDuck && updateAutoDuck(next);
    m_forceDuck = false;
    if (ducked ? next == m_state : same)
        return false;
    m_undo->push(new StateCommand(this, m_active, m_state, next, label, mergeKey, m_gesture));
    return true;
}

// Clips on a locked or frozen track stay as they were, whatever an edit
// wrote into them: one check for every writer (mask points and handles,
// rubber-band and color keys, pasted masks, key offsets wrote straight into
// clips and slipped past TimelineState's per-call checks). A track locked
// before and after the edit (locking, freezing and their undo change the
// track, not this).
void Timeline::keepLockedClips(TimelineState &next) const
{
    QVector<bool> held(next.tracks.size(), false);
    bool any = false;
    for (int t = 0; t < next.tracks.size() && t < m_state.tracks.size(); ++t)
        any |= held[t] = !next.editable(t) && !m_state.editable(t);
    if (!any || next.clips.isSharedWith(m_state.clips))
        return;
    QHash<int, const Clip *> before;
    for (const Clip &c : m_state.clips)
        if (c.track >= 0 && c.track < held.size() && held[c.track])
            before.insert(c.id, &c);
    if (before.isEmpty())
        return;
    for (int i = 0; i < next.clips.size(); ++i) {
        const Clip &c = next.clips.at(i);
        if (const Clip *was = before.value(c.id); was && was->track == c.track && !(*was == c))
            next.clips[i] = *was;
    }
}

void Timeline::patchHistory(const std::function<void(TimelineState &)> &fix)
{
    for (int i = 0; i < m_undo->count(); ++i) {
        auto *command = const_cast<QUndoCommand *>(m_undo->command(i));
        if (auto *state = dynamic_cast<StateCommand *>(command))
            state->patch(fix);
        else if (auto *library = dynamic_cast<LibraryCommand *>(command))
            library->patch(fix);
    }
}

// For Timeline code kept in other files, where the template isn't seen.
bool Timeline::editWith(const QString &label, const std::function<void(TimelineState &)> &apply, const QString &mergeKey)
{
    return edit(label, apply, mergeKey);
}

bool Timeline::editAllWith(const QString &label, const std::function<void(QVector<SequenceEntry> &)> &apply)
{
    flushBatch();
    QVector<SequenceEntry> next = library();
    apply(next);
    for (SequenceEntry &entry : next)
        entry.state.assignMarkerIds();
    // A different count or order, a renamed sequence, or a changed state,
    // against the live entries (no second library() copy to compare with;
    // an untouched state compares by its shared data).
    bool changed = next.size() != m_sequences.size();
    for (int i = 0; i < next.size() && !changed; ++i)
        changed = next[i].id != m_sequences[i].id || next[i].name != m_sequences[i].name || !(next[i].state == stateOf(m_sequences[i]));
    return changed && editLibrary(label, next, m_active);
}

bool Timeline::setViewStateUndoable(const QString &key, const QVariant &input, const QString &label, const QString &mergeKey)
{
    if (!m_pool)
        return false;
    const QVariant value = input.metaType() == QMetaType::fromType<QJSValue>() ? input.value<QJSValue>().toVariant() : input;
    const QVariant before = m_pool->viewState(key);
    if (QJsonValue::fromVariant(before) == QJsonValue::fromVariant(value))
        return false;
    if (m_readOnly) {
        // A read-only project still takes view settings, not undo steps.
        m_pool->setViewState(key, value);
        return true;
    }
    m_undo->push(new ViewStateCommand(m_pool, key, before, value, label, mergeKey)); // redo() sets it
    return true;
}

int Timeline::clipRevision(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return 0;
    auto it = m_clipSeen.find(id);
    // Clips compare cheaply when unchanged: their effect lists are shared.
    if (it != m_clipSeen.end() && it->clip == *clip)
        return it->revision;
    if (it == m_clipSeen.end()) {
        if (m_clipSeen.size() >= 64)
            m_clipSeen.clear();
        it = m_clipSeen.insert(id, {});
    }
    it->clip = *clip;
    it->revision = ++m_clipRevisionCounter;
    return it->revision;
}

int Timeline::sequenceRevision(int id) const
{
    // Its own edits, those of every sequence nested in it (their copies
    // render inside it) and the changes that reach all of them.
    quint64 sum = m_allSequencesRevision;
    QSet<int> seen;
    QVector<int> todo{id};
    while (!todo.isEmpty()) {
        const int at = todo.takeLast();
        if (seen.contains(at))
            continue;
        seen.insert(at);
        sum += m_sequenceRevisions.value(at);
        if (const TimelineState *state = sequenceState(at))
            for (const Clip &clip : state->clips)
                if (clip.kind == QLatin1String("sequence") && clip.sequenceId > 0)
                    todo.append(clip.sequenceId);
    }
    return int(sum & 0x7fffffff);
}

const TimelineState *Timeline::sequenceState(int id) const
{
    if (id == m_active)
        return &m_state;
    const int index = entryIndex(id);
    return index < 0 ? nullptr : &m_sequences[index].state;
}

bool Timeline::sequenceContains(int outer, int target) const
{
    // Whether sequence `outer` is `target` or nests it at any depth; each
    // sequence is looked into once.
    QSet<int> visited;
    std::function<bool(int)> walk = [&](int id) {
        if (id == target)
            return true;
        if (visited.contains(id))
            return false;
        visited.insert(id);
        const int i = entryIndex(id);
        if (i < 0)
            return false;
        const TimelineState &state = id == m_active ? m_state : m_sequences[i].state;
        for (const Clip &clip : state.clips)
            if (clip.kind == QLatin1String("sequence") && walk(clip.sequenceId))
                return true;
        return false;
    };
    return walk(outer);
}

bool Timeline::refuseReadOnly()
{
    if (!m_readOnly)
        return false;
    emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
    return true;
}

bool Timeline::editLibrary(const QString &label, QVector<SequenceEntry> next, int active)
{
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    // Master clip effects are the project's: every sequence gets the same.
    // A change made to all of them wins; otherwise new or copied sequences
    // take the ones the project has now.
    // `next` is this call's own (taken by value): edited in place and moved
    // into the command, no second copy of the list.
    QVector<SequenceEntry> &shared = next;
    bool allChanged = !shared.isEmpty(), consistent = true;
    for (const SequenceEntry &entry : shared) {
        allChanged &= !(entry.state.masterEffects == m_state.masterEffects);
        consistent &= entry.state.masterEffects == shared.first().state.masterEffects;
    }
    const auto masters = allChanged && consistent ? shared.first().state.masterEffects : m_state.masterEffects;
    // Only where it differs: writing every entry detached the list.
    for (int i = 0; i < shared.size(); ++i)
        if (!(std::as_const(shared)[i].state.masterEffects == masters))
            shared[i].state.masterEffects = masters;
    m_undo->push(new LibraryCommand(this, library(), m_active, std::move(next), active, label));
    return true;
}

int Timeline::newSequence(const QString &name, int width, int height, int fpsNum, int fpsDen, int videoTracks,
                          int audioTracks)
{
    // Refused up front when read-only: editLibrary would refuse after the
    // open tabs (and the returned id) had already changed.
    if (refuseReadOnly())
        return 0;
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = name.trimmed().isEmpty() ? tr("Sequence %1").arg(entry.id, 2, 10, QChar('0')) : name.trimmed().left(80);
    entry.state = TimelineState::makeDefault(qBound(1, videoTracks, 32), qBound(1, audioTracks, 32));
    entry.state.setFormat(width, height, fpsNum, fpsDen);
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("New Sequence"), next, entry.id);
    return entry.id;
}

void Timeline::openSequence(int id)
{
    if (entryIndex(id) < 0)
        return;
    if (!m_open.contains(id))
        m_open.append(id);
    switchTo(id);
    emit sequencesChanged();
}

void Timeline::closeSequence(int id)
{
    if (m_open.size() <= 1 || !m_open.contains(id))
        return;
    const int position = m_open.indexOf(id);
    m_open.removeAll(id);
    if (id == m_active)
        switchTo(m_open.value(qMin(position, int(m_open.size()) - 1)));
    emit sequencesChanged();
}

void Timeline::moveOpenSequence(int from, int to)
{
    if (from < 0 || from >= m_open.size() || to < 0 || to >= m_open.size() || from == to)
        return;
    m_open.move(from, to);
    emit sequencesChanged();
}

bool Timeline::renameSequence(int id, const QString &name)
{
    const int index = entryIndex(id);
    if (index < 0 || name.trimmed().isEmpty() || m_sequences[index].name == name.trimmed())
        return false;
    QVector<SequenceEntry> next = library();
    next[index].name = name.trimmed().left(80);
    return editLibrary(tr("Rename Sequence"), next, m_active);
}

bool Timeline::deleteSequence(int id)
{
    const int index = entryIndex(id);
    if (index < 0 || m_sequences.size() <= 1)
        return false;
    for (const SequenceEntry &entry : m_sequences)
        for (const Clip &clip : stateOf(entry).clips)
            if (clip.kind == "sequence" && clip.sequenceId == id && entry.id != id) {
                emit message(tr("%1 is nested in %2; remove it there first.").arg(m_sequences[index].name, entry.name));
                return false;
            }
    QVector<SequenceEntry> next = library();
    next.removeAt(index);
    const int active = id == m_active ? next.first().id : m_active;
    // The tab closes only once the delete is really made (read-only refuses).
    const QList<int> open = m_open;
    m_open.removeAll(id);
    if (!editLibrary(tr("Delete Sequence"), next, active)) {
        m_open = open;
        return false;
    }
    return true;
}

int Timeline::duplicateSequence(int id)
{
    const int index = entryIndex(id);
    if (index < 0 || refuseReadOnly())
        return 0;
    QVector<SequenceEntry> next = library();
    SequenceEntry copy = next[index];
    copy.id = m_nextSequence++;
    copy.name = tr("%1 Copy").arg(copy.name);
    next.append(copy);
    editLibrary(tr("Duplicate Sequence"), next, m_active);
    return copy.id;
}

QHash<int, int> Timeline::addSequences(const QVector<SequenceEntry> &entries, const QString &undoText)
{
    QHash<int, int> ids;
    if (entries.isEmpty())
        return ids;
    for (const SequenceEntry &entry : entries)
        ids.insert(entry.id, m_nextSequence++);
    QVector<SequenceEntry> next = library();
    QSet<QString> names;
    for (const SequenceEntry &entry : next)
        names.insert(entry.name);
    int dropped = 0;
    for (SequenceEntry entry : entries) {
        entry.id = ids.value(entry.id);
        // Same-named sequences get a number, as a second import would.
        const QString base = entry.name;
        for (int n = 2; names.contains(entry.name); ++n)
            entry.name = QString("%1 (%2)").arg(base).arg(n);
        names.insert(entry.name);
        // A nest of a sequence that came along follows its new id; one of a
        // sequence already here keeps it; one of a sequence that's nowhere
        // goes (a nest of sequence 0 was a broken clip with no word).
        const qsizetype before = entry.state.clips.size();
        entry.state.clips.removeIf([&](const Clip &clip) {
            return clip.kind == QLatin1String("sequence") && !ids.contains(clip.sequenceId) && entryIndex(clip.sequenceId) < 0;
        });
        dropped += int(before - entry.state.clips.size());
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "sequence" && ids.contains(clip.sequenceId))
                clip.sequenceId = ids.value(clip.sequenceId);
        next.append(entry);
    }
    if (!editLibrary(undoText, next, m_active))
        return {};
    if (dropped)
        emit message(tr("%n nested clip(s) left out: the sequence they nest wasn't included.", "", dropped));
    return ids;
}

bool Timeline::setSequenceFormat(int width, int height, int fpsNum, int fpsDen)
{
    return edit(tr("Sequence Settings"), [&](TimelineState &state) { state.setFormat(width, height, fpsNum, fpsDen); });
}

bool Timeline::setAudioUnits(bool on)
{
    if (m_state.settings.audioSamples == on)
        return false;
    return edit(tr("Show Audio Time Units"), [&](TimelineState &state) { state.settings.audioSamples = on; });
}

QString Timeline::audioTimecode(double frame) const
{
    const bool negative = frame < 0;
    const double seconds = std::abs(frame) * m_state.fpsDen / std::max(1, m_state.fpsNum);
    const qint64 whole = qint64(std::floor(seconds + 1e-9));
    const bool ms = audioDisplayFormat() == "ms";
    const int rate = std::max(1, m_state.settings.audioRate);
    const qint64 part = ms ? std::min<qint64>(999, std::llround((seconds - whole) * 1000))
                           : std::min<qint64>(rate - 1, std::llround((seconds - whole) * rate));
    return QString("%1%2:%3:%4:%5")
        .arg(negative ? "-" : "")
        .arg(whole / 3600, 2, 10, QChar('0'))
        .arg(whole / 60 % 60, 2, 10, QChar('0'))
        .arg(whole % 60, 2, 10, QChar('0'))
        .arg(part, ms ? 3 : 5, 10, QChar('0'));
}

namespace {
// Sequence Settings' change to one state (format, settings, Premiere's
// "Scale motion effects proportionally").
void applyFormat(TimelineState &state, int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings, bool scaleMotion)
{
    const int oldWidth = state.width, oldHeight = state.height;
    state.setFormat(width, height, fpsNum, fpsDen);
    state.settings = SequenceSettings::fromMap(settings, state.settings);
    if (!scaleMotion || (oldWidth == state.width && oldHeight == state.height))
        return;
    // Positions follow the frame's width and height, scale the smaller change.
    const double fx = double(state.width) / qMax(1, oldWidth), fy = double(state.height) / qMax(1, oldHeight);
    const double fs = std::min(fx, fy);
    auto scaleParam = [](Param &param, double factor) {
        param.value *= factor;
        for (Keyframe &key : param.keys)
            key.value *= factor;
    };
    for (Clip &clip : state.clips) {
        if (!clip.video)
            continue;
        if (!clip.effect("motion"))
            state.addEffect(clip.id, "motion");
        Effect *motion = clip.effect("motion");
        if (!motion)
            continue;
        for (const auto &[key, factor] : {std::pair<QString, double>{"x", fx}, {"y", fy}, {"anchorX", fx}, {"anchorY", fy}})
            if (motion->params.contains(key))
                scaleParam(motion->params[key], factor);
        if (motion->params.contains("scale"))
            scaleParam(motion->params["scale"], fs);
        else
            motion->params["scale"].value = 100 * fs;
    }
}
}

bool Timeline::applySequenceSettings(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings, bool scaleMotion)
{
    const bool changed = edit(tr("Sequence Settings"), [&](TimelineState &state) {
        applyFormat(state, width, height, fpsNum, fpsDen, settings, scaleMotion);
    });
    emit formatChanged();
    return changed;
}

bool Timeline::applySequenceDialog(int width, int height, int fpsNum, int fpsDen, const QVariantMap &settings, bool scaleMotion,
                                   bool dropFrame, const QString &name)
{
    auto change = [&](TimelineState &state) {
        applyFormat(state, width, height, fpsNum, fpsDen, settings, scaleMotion);
        state.dropFrame = dropFrame;
    };
    const QString trimmed = name.trimmed().left(80);
    const int index = entryIndex(m_active);
    bool changed;
    if (trimmed.isEmpty() || index < 0 || m_sequences[index].name == trimmed) {
        changed = edit(tr("Sequence Settings"), change);
    } else {
        // The name lives in the library: one library step carries both.
        QVector<SequenceEntry> next = library();
        change(next[index].state);
        next[index].name = trimmed;
        changed = editLibrary(tr("Sequence Settings"), next, m_active);
    }
    emit formatChanged();
    return changed;
}

int Timeline::newSequenceFrom(const QVariantMap &spec)
{
    // Refused up front when read-only: editLibrary would refuse after the
    // open tabs (and the returned id) had already changed.
    if (refuseReadOnly())
        return 0;
    const QVariantList audio = spec.value("audioTracks").toList();
    const int videoTracks = qBound(1, spec.value("videoTracks", 3).toInt(), 32);
    const int audioCount = qBound(1, audio.isEmpty() ? spec.value("audioTrackCount", 3).toInt() : int(audio.size()), 32);
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    const QString name = spec.value("name").toString().trimmed();
    entry.name = name.isEmpty() ? tr("Sequence %1").arg(entry.id, 2, 10, QChar('0')) : name.left(80);
    entry.state = TimelineState::makeDefault(videoTracks, audioCount);
    entry.state.setFormat(spec.value("width", 1920).toInt(), spec.value("height", 1080).toInt(), spec.value("fpsNum", 30).toInt(),
                          qMax(1, spec.value("fpsDen", 1).toInt()));
    entry.state.settings = SequenceSettings::fromMap(spec.value("settings").toMap());
    if (spec.contains("dropFrame"))
        entry.state.dropFrame = spec.value("dropFrame").toBool();
    int audioIndex = 0;
    for (Track &track : entry.state.tracks) {
        if (track.video || audioIndex >= audio.size())
            continue;
        const QVariantMap t = audio[audioIndex++].toMap();
        track.name = t.value("name").toString().left(80);
        track.pan = qBound(-100.0, t.value("pan").toDouble(), 100.0);
        const QString kind = t.value("kind").toString();
        track.kind = QStringList{"mono", "adaptive", "5.1"}.contains(kind) ? kind : QString();
    }
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("New Sequence"), next, entry.id);
    return entry.id;
}

bool Timeline::remapMedia(const QHash<QString, QString> &moves, bool undoable)
{
    QVector<SequenceEntry> next = library();
    bool changed = false;
    for (SequenceEntry &entry : next)
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "media" && moves.contains(clip.path)) {
                clip.path = moves.value(clip.path);
                changed = true;
            }
    if (!changed)
        return false;
    if (undoable)
        return editLibrary(tr("Link Media"), next, m_active);
    applyLibrary(next, m_active);
    // Outside the history: the states it holds get the new paths too, or
    // undoing an older edit would point clips at the old file again.
    patchHistory([&moves](TimelineState &state) {
        for (Clip &clip : state.clips)
            if (clip.kind == QLatin1String("media") && moves.contains(clip.path))
                clip.path = moves.value(clip.path);
    });
    return true;
}

bool Timeline::lacksChannels(const Clip &clip, int channels)
{
    if (clip.video || clip.kind != "media")
        return false;
    if (channels <= 0)
        return true;
    if (clip.channels >= Clip::PairChannel)
        return 2 * (clip.channels - Clip::PairChannel) + 2 > channels;
    if (clip.channels >= Clip::PickChannel)
        return clip.channels - Clip::PickChannel + 1 > channels;
    if (clip.channels == Clip::Surround51)
        return channels < 6;
    // Right only and swapped need a second channel; stereo, left and the
    // mono mix play from one.
    return (clip.channels == 2 || clip.channels == 4) && channels < 2;
}

int Timeline::orphanedAudioClips(const QString &path, int channels) const
{
    int count = 0;
    for (const SequenceEntry &entry : m_sequences)
        for (const Clip &clip : stateOf(entry).clips)
            count += clip.path == path && lacksChannels(clip, channels) ? 1 : 0;
    return count;
}

bool Timeline::remapMediaChannels(const QString &from, const QString &to, int channels, const QString &orphans)
{
    QVector<SequenceEntry> next = library();
    bool changed = false;
    for (SequenceEntry &entry : next) {
        QSet<int> removed;
        for (Clip &clip : entry.state.clips) {
            if (clip.kind != "media" || clip.path != from)
                continue;
            if (lacksChannels(clip, channels)) {
                if (orphans == "remove")
                    removed.insert(clip.id);
                else
                    clip.enabled = false;
            }
            clip.path = to;
            if (!clip.video)
                clip.sourceChannels = channels;
            changed = true;
        }
        if (!removed.isEmpty())
            entry.state.remove(QList<int>(removed.cbegin(), removed.cend()), false);
    }
    if (!changed)
        return false;
    return editLibrary(tr("Link Media"), next, m_active);
}

void Timeline::updateSourceLength(const QString &path, qint64 durationUs)
{
    // A growing file reports its length every few seconds: patched in place
    // (a model reset rebuilt every clip delegate and dropped the selection
    // on each tick).
    const auto grows = [&](const Clip &clip) {
        return clip.kind == QLatin1String("media") && clip.path == path && clip.sourceUs >= 0 && clip.sourceUs != durationUs;
    };
    bool elsewhere = false;
    for (SequenceEntry &entry : m_sequences) {
        if (entry.id == m_active)
            continue;
        bool any = false;
        for (const Clip &clip : std::as_const(entry.state.clips))
            any = any || grows(clip);
        if (any) {
            elsewhere = true;
            for (Clip &clip : entry.state.clips)
                if (grows(clip))
                    clip.sourceUs = durationUs;
        }
    }
    // The length isn't an edit: the undo history's states learn it too, so
    // undoing an unrelated older edit doesn't bring the shorter length back.
    patchHistory([&](TimelineState &state) {
        if (std::any_of(state.clips.cbegin(), state.clips.cend(), grows))
            for (Clip &clip : state.clips)
                if (grows(clip))
                    clip.sourceUs = durationUs;
    });
    QVector<int> rows;
    for (int row = 0; row < m_state.clips.size(); ++row)
        if (grows(std::as_const(m_state.clips)[row]))
            rows.append(row);
    if (rows.isEmpty()) {
        if (elsewhere)
            { ++m_allSequencesRevision; emit stateChanged(); } // nested copies of it render longer too
        return;
    }
    for (const int row : rows)
        m_state.clips[row].sourceUs = durationUs;
    m_derivedValid = false;
    for (const int row : rows)
        emit dataChanged(index(row), index(row), {SourceUsRole, ShortfallInRole, ShortfallOutRole});
    emit changed();
    emit stateChanged();
}

int Timeline::nestSelection()
{
    // Refused up front when read-only: editLibrary would refuse after the
    // open tabs (and the returned id) had already changed.
    if (refuseReadOnly())
        return 0;
    if (m_selection.isEmpty()) {
        emit message(tr("Select clips to nest."));
        return 0;
    }
    // A clip on a locked track would stay here and play again in the nest.
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id) && !m_state.editable(clip.track)) {
            emit message(tr("Some selected clips are on locked tracks; unlock them to nest."));
            return 0;
        }
    qint64 first = std::numeric_limits<qint64>::max(), last = 0;
    int videoTrack = -1, audioTrack = -1;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id)) {
            first = qMin(first, clip.start);
            last = qMax(last, clip.end());
            int &track = clip.video ? videoTrack : audioTrack;
            track = track < 0 ? clip.track : qMin(track, clip.track);
        }
    SequenceEntry nested;
    nested.id = m_nextSequence++;
    nested.name = tr("Nested Sequence %1").arg(nested.id, 2, 10, QChar('0'));
    nested.state = TimelineState::makeDefault(0, 0);
    nested.state.tracks = m_state.tracks;
    for (Track &track : nested.state.tracks)
        {
        Track fresh;
        fresh.video = track.video;
        track = fresh;
    }
    nested.state.setFormat(m_state.width, m_state.height, m_state.fpsNum, m_state.fpsDen);
    nested.state.nextId = m_state.nextId;
    nested.state.nextLink = m_state.nextLink;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id)) {
            Clip copy = clip;
            copy.start -= first;
            nested.state.clips.append(copy);
        }

    TimelineState current = m_state;
    current.remove(QList<int>(m_selection.begin(), m_selection.end()), false);
    const MediaInfo info = sequenceMedia(nested);
    const QList<int> ids = current.place(info, -1, -1, first, videoTrack >= 0 ? videoTrack : m_videoTarget,
                                         audioTrack >= 0 ? audioTrack : m_audioTarget, false, videoTrack >= 0,
                                         audioTrack >= 0);
    QVector<SequenceEntry> next = library();
    next[entryIndex(m_active)].state = current;
    next.append(nested);
    editLibrary(tr("Nest"), next, m_active);
    setSelection(QSet<int>(ids.begin(), ids.end()));
    return nested.id;
}

// The video clip a frame-hold command works on: the selected one under
// the playhead, else the one on the targeted video track.
const Clip *Timeline::holdTarget(qint64 frame) const
{
    // Of the selected video clips under the playhead, the topmost (the one
    // seen), the same every time (the selection is a set, in hash order).
    const Clip *top = nullptr;
    for (const int id : m_selection)
        if (const Clip *clip = m_state.find(id); clip && clip->video && clip->start <= frame && frame < clip->end())
            if (!top || m_state.displayRow(clip->track) < m_state.displayRow(top->track)
                || (clip->track == top->track && clip->id < top->id))
                top = clip;
    if (top)
        return top;
    const Clip *clip = m_state.clipAt(m_videoTarget, frame);
    return clip && clip->video ? clip : nullptr;
}

bool Timeline::addFrameHold(qint64 frame)
{
    const Clip *clip = holdTarget(frame);
    if (!clip) {
        emit message(tr("Put the playhead over a video clip to add a frame hold."));
        return false;
    }
    const int id = clip->id;
    const double hold = clip->holdAt >= 0 ? clip->holdAt : clip->sourceAt(double(frame));
    return edit(tr("Add Frame Hold"), [&](TimelineState &state) {
        // The video from the playhead on becomes a hold of that frame; the
        // sound plays on.
        int held = id;
        if (const Clip *c = state.find(id); c && c->start < frame) {
            const QList<int> made = state.split({id}, frame);
            if (made.isEmpty())
                return;
            held = made.first();
        }
        if (Clip *c = state.find(held)) {
            c->holdAt = hold;
            c->link = 0;
        }
    });
}

bool Timeline::insertFrameHold(qint64 frame, qint64 frames)
{
    const Clip *clip = holdTarget(frame);
    if (!clip) {
        emit message(tr("Put the playhead over a video clip to insert a frame hold."));
        return false;
    }
    if (frames <= 0)
        frames = qMax<qint64>(1, qRound64(2 * m_state.fps()));
    Clip segment = *clip;
    return edit(tr("Insert Frame Hold Segment"), [&](TimelineState &state) {
        // Everything after the playhead moves along; the gap on the clip's
        // track holds the playhead's frame.
        // The linked sound's track opens too (sync lock or not), so the
        // clips after it stay in step with their pictures.
        QSet<int> receivers{segment.track};
        if (segment.link)
            for (const Clip &c : std::as_const(state.clips))
                if (c.link == segment.link && c.id != segment.id && state.editable(c.track))
                    receivers.insert(c.track);
        state.openGap(frame, frames, receivers);
        segment.holdAt = segment.holdAt >= 0 ? segment.holdAt : segment.sourceAt(double(frame));
        segment.id = state.nextId++;
        segment.start = frame;
        segment.duration = frames;
        segment.in = qint64(std::floor(segment.holdAt));
        segment.speed = 1;
        segment.reverse = false;
        segment.link = 0;
        segment.group = 0;
        segment.transIn = segment.transOut = 0;
        state.clips.append(segment);
    });
}

bool Timeline::setFrameHold(const QVariantList &ids, const QVariantList &holds, bool holdFilters)
{
    const QList<int> list = idList(ids);
    return edit(tr("Frame Hold Options"), [&](TimelineState &state) {
        for (int i = 0; i < list.size(); ++i) {
            state.setClipValue(list[i], "holdAt", i < holds.size() ? holds[i].toDouble() : -1.0);
            state.setClipValue(list[i], "holdFilters", holdFilters);
        }
    });
}

bool Timeline::setToFrameSize(const QVariantList &ids)
{
    // Set to Frame Size: the media at its own size with Motion's Scale
    // set so it fills the frame, keyframable like any scale.
    const QList<int> list = idList(ids);
    return edit(tr("Set to Frame Size"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || clip->kind != "media" || !state.editable(clip->track))
                continue;
            const QSizeF native = MediaInfo::knownDisplaySize(clip->path);
            if (native.isEmpty())
                continue;
            const double fit = qMin(state.width / native.width(), state.height / native.height());
            clip->fit = 0;
            for (int i = 0; i < clip->effects.size(); ++i)
                if (clip->effects[i].type == "motion") {
                    Param &scale = clip->effects[i].params["scale"];
                    scale.keys.clear();
                    scale.value = fit * 100;
                }
        }
    });
}

bool Timeline::setClipColor(const QVariantList &ids, const QVariantMap &values, bool allInstances)
{
    // Color Management > Sequence Clip: `values` merge into each clip's
    // settings (a null value removes that key). With allInstances, every
    // clip of the same media in the sequence gets them too.
    QList<int> list = idList(ids);
    if (allInstances) {
        QSet<QString> paths;
        for (const int id : list)
            if (const Clip *clip = m_state.peek(id); clip && clip->kind == "media")
                paths.insert(clip->path);
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.video && paths.contains(clip.path) && !list.contains(clip.id))
                list.append(clip.id);
    }
    return edit(allInstances ? tr("Apply Color Settings to All Instances") : tr("Clip Color Settings"), [&](TimelineState &state) {
        for (const int id : list) {
            const Clip *clip = state.find(id);
            if (!clip || !clip->video)
                continue;
            QVariantMap next = clip->colorClip;
            for (auto it = values.begin(); it != values.end(); ++it) {
                if (it.value().isNull())
                    next.remove(it.key());
                else
                    next[it.key()] = it.value();
            }
            state.setClipValue(id, "colorClip", next);
        }
    });
}

bool Timeline::fitToFrame(const QVariantList &ids, bool fill)
{
    // Fit to Frame and Fill Frame (25.x): Motion's Scale so the whole
    // picture shows (fit) or the frame has no empty edges (fill), centered.
    const QList<int> list = idList(ids);
    return edit(fill ? tr("Fill Frame") : tr("Fit to Frame"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            QSizeF native = clip->kind == "media" ? MediaInfo::knownDisplaySize(clip->path) : QSizeF();
            if (native.isEmpty())
                native = QSizeF(state.width, state.height);
            const double sx = state.width / native.width(), sy = state.height / native.height();
            const double scale = fill ? qMax(sx, sy) : qMin(sx, sy);
            clip->fit = 0;
            for (Effect &effect : clip->effects)
                if (effect.type == "motion") {
                    Param &s = effect.params["scale"];
                    s.keys.clear();
                    s.value = scale * 100;
                    for (const char *key : {"x", "y"}) {
                        Param &p = effect.params[key];
                        p.keys.clear();
                        p.value = 0;
                    }
                    effect.params["uniform"].value = 1;
                }
        }
    });
}

int Timeline::makeSubsequence()
{
    // Refused up front when read-only: editLibrary would refuse after the
    // open tabs (and the returned id) had already changed.
    if (refuseReadOnly())
        return 0;
    if (m_selection.isEmpty()) {
        emit message(tr("Select clips to make a subsequence from."));
        return 0;
    }
    qint64 first = std::numeric_limits<qint64>::max();
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id))
            first = qMin(first, clip.start);
    // A copy of the selected clips on the same tracks in a sequence of
    // their own; the open sequence keeps them, unlike Nest.
    SequenceEntry sub;
    sub.id = m_nextSequence++;
    int count = 1;
    for (const SequenceEntry &entry : m_sequences)
        if (entry.name.startsWith(activeName() + tr("_Sub_")))
            ++count;
    sub.name = activeName() + tr("_Sub_") + QString("%1").arg(count, 2, 10, QChar('0'));
    sub.state = TimelineState::makeDefault(0, 0);
    for (const Track &track : m_state.tracks) {
        Track fresh = track;
        fresh.height = 0;
        fresh.volumeAuto = Param();
        fresh.panAuto = Param();
        sub.state.tracks.append(fresh);
    }
    sub.state.setFormat(m_state.width, m_state.height, m_state.fpsNum, m_state.fpsDen);
    sub.state.dropFrame = m_state.dropFrame;
    sub.state.nextId = m_state.nextId;
    sub.state.nextLink = m_state.nextLink;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id)) {
            Clip copy = clip;
            copy.start -= first;
            sub.state.clips.append(copy);
        }
    QVector<SequenceEntry> next = library();
    next.append(sub);
    editLibrary(tr("Make Subsequence"), next, m_active);
    emit message(tr("Made %1").arg(sub.name));
    return sub.id;
}

namespace {
// The clips under each range ([[start, end]...] or [{start, end}...]
// frames, in the order given), cut at its edges by the sequence's own split
// on a copy with every track open, laid end to end from 0. New ids and
// links come from *nextId / *nextLink; *length is the total.
QVector<Clip> rangePieces(const TimelineState &state, const QVariantList &ranges, qint64 *length, int *nextId, int *nextLink)
{
    QVector<Clip> out;
    // The cutting copy holds only the clips under the range: the sequence
    // without its clips, captions and markers, copied once.
    TimelineState base = state;
    base.clips.clear();
    base.captions.clear();
    base.markers.clear();
    for (Track &track : base.tracks) {
        track.locked = false;
        track.frozen.clear();
    }
    qint64 cursor = 0;
    for (const QVariant &v : ranges) {
        const QVariantList r = v.toList();
        const QVariantMap m = v.toMap();
        const qint64 a = r.size() >= 2 ? r[0].toLongLong() : m.value("start").toLongLong();
        const qint64 b = r.size() >= 2 ? r[1].toLongLong() : m.value("end").toLongLong();
        if (b <= a)
            continue;
        TimelineState cut = base;
        for (const Clip &clip : state.clips)
            if (clip.start < b && clip.end() > a)
                cut.clips.append(clip);
        auto under = [&] {
            QList<int> ids;
            for (const Clip &clip : cut.clips)
                if (clip.start < b && clip.end() > a)
                    ids.append(clip.id);
            return ids;
        };
        cut.split(under(), a);
        cut.split(under(), b);
        QHash<int, int> links;
        for (const Clip &clip : std::as_const(cut.clips)) {
            if (clip.start < a || clip.end() > b || clip.duration <= 0)
                continue;
            Clip copy = clip;
            copy.id = (*nextId)++;
            copy.start = cursor + clip.start - a;
            copy.group = 0;
            if (clip.link) {
                auto it = links.find(clip.link);
                if (it == links.end())
                    it = links.insert(clip.link, (*nextLink)++);
                copy.link = *it;
            }
            // No transition across a cut made here.
            if (clip.start == a)
                copy.transIn = 0;
            if (clip.end() == b)
                copy.transOut = 0;
            out.append(copy);
        }
        cursor += b - a;
    }
    std::sort(out.begin(), out.end(), [](const Clip &x, const Clip &y) { return x.start != y.start ? x.start < y.start : x.track < y.track; });
    *length = cursor;
    return out;
}
}

int Timeline::sequenceFromRanges(const QVariantList &ranges, const QString &name)
{
    // Refused up front when read-only: editLibrary would refuse after the
    // open tabs (and the returned id) had already changed.
    if (refuseReadOnly())
        return 0;
    SequenceEntry sub;
    sub.id = m_nextSequence++;
    sub.name = name.trimmed().isEmpty() ? activeName() + tr(" Paper Edit") : name.trimmed();
    sub.state = TimelineState::makeDefault(0, 0);
    for (const Track &track : m_state.tracks) {
        Track fresh = track;
        fresh.height = 0;
        fresh.volumeAuto = Param();
        fresh.panAuto = Param();
        fresh.locked = false;
        fresh.frozen.clear();
        sub.state.tracks.append(fresh);
    }
    sub.state.setFormat(m_state.width, m_state.height, m_state.fpsNum, m_state.fpsDen);
    sub.state.dropFrame = m_state.dropFrame;
    sub.state.nextId = m_state.nextId;
    sub.state.nextLink = m_state.nextLink;
    qint64 length = 0;
    sub.state.clips = rangePieces(m_state, ranges, &length, &sub.state.nextId, &sub.state.nextLink);
    if (sub.state.clips.isEmpty()) {
        --m_nextSequence;
        emit message(tr("Nothing on the sequence under that selection."));
        return 0;
    }
    QVector<SequenceEntry> next = library();
    next.append(sub);
    editLibrary(tr("Create Sequence from Paper Edit"), next, m_active);
    emit message(tr("Made %1").arg(sub.name));
    return sub.id;
}

int Timeline::copySequenceRanges(const QVariantList &ranges)
{
    int nextId = 1, nextLink = 1;
    qint64 length = 0;
    m_rangeClipboard = rangePieces(m_state, ranges, &length, &nextId, &nextLink);
    m_rangeClipboardLength = m_rangeClipboard.isEmpty() ? 0 : length;
    emit rangeClipboardChanged();
    return int(m_rangeClipboard.size());
}

bool Timeline::pasteSequenceRanges(qint64 frame)
{
    if (m_rangeClipboard.isEmpty() || m_rangeClipboardLength <= 0)
        return false;
    frame = std::max<qint64>(0, frame);
    return edit(tr("Paste Transcript Text"), [&](TimelineState &state) {
        // Every track opens at the frame (locked ones stay as they are).
        QSet<int> receivers;
        for (int t = 0; t < state.tracks.size(); ++t)
            receivers.insert(t);
        state.openGap(frame, m_rangeClipboardLength, receivers);
        QHash<int, int> links;
        for (Clip copy : std::as_const(m_rangeClipboard)) {
            // A track of the clip's kind that takes it here (the copied index
            // could name an audio track in this sequence), and no nest of
            // this sequence inside itself.
            if (!state.validTrack(copy.track) || state.tracks[copy.track].video != copy.video)
                copy.track = state.trackOfKind(copy.video, 999);
            if (!copy.video && copy.track >= 0 && !state.accepts(copy.track, copy))
                copy.track = state.compatibleAudioTrack(copy.track, copy.layout(), copy.start + frame, copy.end() + frame);
            if (copy.track < 0 || !state.editable(copy.track))
                continue;
            if (copy.kind == QLatin1String("sequence") && sequenceContains(copy.sequenceId, m_active))
                continue;
            copy.id = state.nextId++;
            copy.start += frame;
            if (copy.link) {
                auto it = links.find(copy.link);
                if (it == links.end())
                    it = links.insert(copy.link, state.nextLink++);
                copy.link = *it;
            }
            state.clips.append(copy);
        }
    });
}

qint64 Timeline::reverseMatchFrame(const QString &path, qint64 sourceFrame) const
{
    // The sequence frame showing that source frame: the targeted video
    // track first, then any track, earliest use first.
    // Through the clip's own mapping (speed, reverse, Time Remapping), and
    // not frame holds, which show one frame wherever they are.
    const Clip *best = nullptr;
    double bestAt = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.path != path || clip.kind != "media" || clip.holdAt >= 0)
            continue;
        const double at = clip.frameAt(double(sourceFrame));
        if (at < clip.start || at >= clip.end())
            continue;
        const bool targeted = clip.track == m_videoTarget || clip.track == m_audioTarget;
        const bool bestTargeted = best && (best->track == m_videoTarget || best->track == m_audioTarget);
        if (!best || (targeted && !bestTargeted) || (targeted == bestTargeted && clip.start < best->start)) {
            best = &clip;
            bestAt = at;
        }
    }
    if (!best)
        return -1;
    return qint64(std::floor(bestAt + 1e-6));
}

// ---- Properties ---------------------------------------------------------------------

QString Timeline::formatText() const
{
    const double rate = m_state.fps();
    return QString("%1 × %2 · %3 fps")
        .arg(m_state.width)
        .arg(m_state.height)
        .arg(rate, 0, 'f', std::abs(rate - std::round(rate)) < 0.001 ? 0 : 2);
}


// How much an insert chain delays its track (enabled effects only), in ms,
// for the mixer to show.
static double chainLatencyMs(const QVector<Effect> &chain, int rate)
{
    int samples = 0;
    for (const Effect &e : chain)
        if (e.enabled && !e.type.isEmpty())
            samples += audiorack::latency(e, 0, rate);
    return samples * 1000.0 / rate;
}

int Timeline::rowOfTrack(int track) const
{
    // Each track's row on screen, worked out once per change of the tracks
    // (displayRow made two vectors and searched one, per clip per read).
    if (!m_rowOfTrackKey.isSharedWith(m_state.tracks) || m_rowOfTrack.size() != m_state.tracks.size()) {
        m_rowOfTrackKey = m_state.tracks;
        m_rowOfTrack = QVector<int>(m_state.tracks.size(), -1);
        const QVector<int> order = m_state.displayOrder();
        for (int row = 0; row < order.size(); ++row)
            m_rowOfTrack[order[row]] = row;
    }
    return track >= 0 && track < m_rowOfTrack.size() ? m_rowOfTrack[track] : -1;
}

QVariantList Timeline::tracks() const
{
    // Which tracks hold a clip, in one pass; with the tracks themselves
    // unchanged (shared data) and the same rate, the list made last time
    // stands. It was a scan of every clip per track on each of ~20 reads.
    const int rate = m_state.sampleRate();
    // The same tracks and clips as last time: no scan at all. A track edit
    // (a fader step) has twenty-odd readers, and each scanned all 2,000
    // clips again to find which tracks hold one.
    if (m_tracksCacheValid && m_tracksKey.isSharedWith(m_state.tracks) && m_tracksClipsKey.isSharedWith(m_state.clips)
        && m_tracksRate == rate)
        return m_tracksCache;
    QVector<bool> used(m_state.tracks.size(), false);
    for (const Clip &clip : m_state.clips)
        if (clip.track >= 0 && clip.track < used.size())
            used[clip.track] = true;
    m_tracksClipsKey = m_state.clips;
    if (m_tracksCacheValid && m_tracksKey.isSharedWith(m_state.tracks) && m_tracksUsed == used && m_tracksRate == rate)
        return m_tracksCache;
    QVariantList list;
    list.reserve(m_state.tracks.size());
    for (const int track : m_state.displayOrder()) {
        const Track &t = m_state.tracks[track];
        list.append(QVariantMap{{"index", track}, {"uid", t.uid}, {"kind", m_state.tracks[track].kind}, {"name", m_state.trackName(track)}, {"label", m_state.trackLabel(track)},
                                {"video", t.video}, {"hidden", t.hidden}, {"muted", t.muted}, {"solo", t.solo},
                                {"locked", t.locked}, {"volume", t.volume}, {"pan", t.pan}, {"height", t.height},
                                {"surroundY", t.surroundY}, {"center", t.center}, {"lfe", t.lfe},
                                {"routes", [&t] { QVariantList r; for (int v : t.routes) r.append(v); return r; }()},
                                {"syncLock", t.syncLock}, {"styleOmit", t.styleOmit}, {"keyframes", t.keyframes}, {"empty", !used[track]},
                                {"automation", t.automation}, {"output", t.output}, {"effectCount", int(t.effects.size())},
                                {"safe", t.safe}, {"frozen", !t.frozen.isEmpty()}, {"description", t.description},
                                {"effectNames", [&t] {
                                     QStringList names;
                                     for (const Effect &e : t.effects) {
                                         const EffectDef *def = effects::find(e.type);
                                         names.append(def ? def->name : e.type);
                                     }
                                     return names;
                                 }()},
                                {"effectsOn", [&t] {
                                     QVariantList on;
                                     for (const Effect &e : t.effects)
                                         on.append(e.enabled);
                                     return on;
                                 }()},
                                {"fxLatencyMs", chainLatencyMs(t.effects, rate)}});
    }
    m_tracksKey = m_state.tracks;
    m_tracksUsed = used;
    m_tracksRate = rate;
    m_tracksCache = list;
    m_tracksCacheValid = true;
    return list;
}

QVariantList Timeline::captions() const
{
    // Read by twenty-odd bindings: the list the property check last made
    // stands while the captions, tracks, active track and display format
    // it was made from do.
    const Announced &a = m_announced;
    if (a.valid && a.captionsKey.isSharedWith(m_state.captions) && a.captionTracksKey.isSharedWith(m_state.captionTracks)
        && a.captionStylesKey.isSharedWith(m_state.captionStyles) && a.captionTrackKey == m_state.activeCaptionTrack
        && a.formatKey == m_state.displayTime(107892))
        return a.captions;
    QVariantList list;
    // Over the track's standard (too many characters on a line, or lines):
    // flagged for the Text panel.
    const CaptionFormat limits = m_state.activeCaptionTrack >= 0 && m_state.activeCaptionTrack < m_state.captionTracks.size()
                                     ? captionFormat(m_state.captionTracks[m_state.activeCaptionTrack].format) : CaptionFormat();
    for (const Caption &c : m_state.captions)
        if (c.track == m_state.activeCaptionTrack) {
            const QStringList lines = c.text.split('\n');
            bool over = limits.maxLines > 0 && lines.size() > limits.maxLines;
            for (const QString &line : lines)
                over |= limits.maxChars > 0 && line.size() > limits.maxChars;
            list.append(QVariantMap{{"id", c.id}, {"start", c.start}, {"duration", c.duration}, {"text", c.text},
                                    {"timecode", m_state.displayTime(c.start)}, {"endTimecode", m_state.displayTime(c.end())},
                                    {"style", c.style}, {"overLimit", over}});
        }
    return list;
}

void Timeline::setShowCaptions(bool on)
{
    if (on != m_state.showCaptions)
        edit(on ? tr("Show Captions") : tr("Hide Captions"), [&](TimelineState &state) { state.showCaptions = on; });
}

int Timeline::addCaption(qint64 start, qint64 duration, const QString &text)
{
    int id = 0;
    edit(tr("Add Caption"), [&](TimelineState &state) { id = state.addCaption(start, duration, text); });
    return id;
}

bool Timeline::setCaption(int id, qint64 start, qint64 duration, const QString &text)
{
    return edit(tr("Edit Caption"), [&](TimelineState &state) { state.setCaption(id, start, duration, text); },
                QString("caption:%1").arg(id));
}

bool Timeline::removeCaption(int id)
{
    return edit(tr("Delete Caption"), [&](TimelineState &state) { state.removeCaption(id); });
}

std::function<QString(const QString &)> &Timeline::captionSource()
{
    static std::function<QString(const QString &)> source;
    return source;
}

std::function<QString(const QString &)> &Timeline::captionKindSource()
{
    static std::function<QString(const QString &)> source;
    return source;
}

int Timeline::addClipCaptions(int id, const QString &srt, const QString &kind)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || srt.isEmpty() || clip->speed != 1 || clip->reverse)
        return 0;
    const qint64 shift = clip->start - clip->in, from = clip->in, to = clip->in + clip->duration;
    int count = 0;
    edit(tr("Include Captions"), [&](TimelineState &state) {
        // Closed captions go on a track of their standard, made if need be.
        if (kind == "cea608" || kind == "cea708") {
            int index = -1;
            for (int i = 0; i < state.captionTracks.size() && index < 0; ++i)
                if (state.captionTracks[i].format == kind)
                    index = i;
            if (index < 0) {
                const bool unused = state.captionTracks.size() == 1 && state.captionTracks[0].format == "subtitle"
                                    && std::none_of(state.captions.begin(), state.captions.end(), [](const Caption &c) { return c.track == 0; });
                CaptionTrack track{kind == "cea608" ? QStringLiteral("CEA-608 CC1") : QStringLiteral("CEA-708 Service 1"), 0};
                track.format = kind;
                track.stream = captionFormat(kind).streams.value(0);
                if (unused) {
                    state.captionTracks[0] = track;
                    index = 0;
                } else {
                    state.captionTracks.append(track);
                    index = int(state.captionTracks.size()) - 1;
                }
            }
            state.activeCaptionTrack = index;
        }
        count = state.addSrt(srt, shift, from, to);
    });
    return count;
}

int Timeline::importSrt(const QString &path, qint64 at)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(tr("Couldn't read %1.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    const QByteArray data = file.readAll();
    // SubRip goes straight in; every other caption format is read to cues
    // and goes in the same way.
    const QString format = captionimport::detect(path, data);
    QString text;
    if (format == "srt") {
        text = QString::fromUtf8(data);
    } else if (!format.isEmpty()) {
        const QVector<captionexport::Cue> cues = captionimport::read(data, format);
        if (!cues.isEmpty())
            text = QString::fromUtf8(captionexport::write("srt", cues, m_state.fps(), false));
    }
    int count = 0;
    qint64 shift = 0;
    if (at >= 0) {
        // The earliest cue (files aren't always in order).
        static const QRegularExpression timing("(\\d+):(\\d+):(\\d+)[,.](\\d+)\\s*-->");
        qint64 first = -1;
        for (auto it = timing.globalMatch(text); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            const qint64 ms = m.captured(1).toLongLong() * 3'600'000 + m.captured(2).toLongLong() * 60'000 + m.captured(3).toLongLong() * 1000
                              + m.captured(4).leftJustified(3, '0').left(3).toLongLong();
            const qint64 f = m_state.usToFrames(ms * 1000);
            first = first < 0 ? f : std::min(first, f);
        }
        if (first >= 0)
            shift = at - first;
    }
    if (!text.isEmpty())
        edit(tr("Import Captions"), [&](TimelineState &state) { count = state.addSrt(text, shift); });
    emit message(count ? tr("Imported %n caption(s).", "", count) : tr("%1 has no captions this can read.").arg(QFileInfo(path).fileName()));
    return count;
}

bool Timeline::fileMissing(const QString &path) const
{
    return !path.isEmpty() && !QFileInfo::exists(path);
}

bool Timeline::exportSrt(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(m_state.toSrt().toUtf8());
    return file.commit();
}

int Timeline::importInterchange(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(tr("Couldn't open %1.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    const QByteArray bytes = file.readAll();
    const bool aaf = bytes.startsWith(QByteArray::fromHex("d0cf11e0a1b11ae1"));
    const bool xml = !aaf && bytes.trimmed().startsWith('<');
    interchange::Imported imported = aaf ? avidexport::parseAaf(bytes)
                                   : xml ? interchange::parseFcpXml(bytes)
                                         : interchange::parseEdl(QString::fromUtf8(bytes), m_state.fps());
    if (!imported.error.isEmpty()) {
        emit message(imported.error);
        return 0;
    }
    // Where each clip's media is: the named file, else the project's media
    // with that clip name (or reel name, or file name).
    QHash<QString, QString> byName;
    if (m_pool)
        for (const QString &p : m_pool->paths()) {
            const QFileInfo info(p);
            byName.insert(info.fileName().toLower(), p);
            byName.insert(info.completeBaseName().toLower(), p);
            if (const MediaInfo *media = m_pool->info(p))
                byName.insert(media->name.toLower(), p);
        }
    // Each path's existence asked once (a stat per placement, slow on a
    // network volume).
    QHash<QString, bool> exists;
    auto resolve = [&](const interchange::Placement &p) -> QString {
        if (!p.path.isEmpty()) {
            auto it = exists.constFind(p.path);
            if (it == exists.constEnd())
                it = exists.insert(p.path, QFileInfo::exists(p.path));
            if (*it)
                return p.path;
        }
        for (const QString &key : {QFileInfo(p.path).fileName(), p.name, QFileInfo(p.name).completeBaseName(), p.reel})
            if (!key.isEmpty() && byName.contains(key.toLower()))
                return byName.value(key.toLower());
        return {};
    };
    // The sequence's format: the list's own rate when it gives one, else
    // (an EDL) the open sequence's, or the first picture's media when
    // nothing has set one yet, the list read again at that rate.
    // The files the pool doesn't know yet: each probed once, side by side
    // on the pool's threads (one after another, per placement, before).
    QHash<QString, MediaInfo> probed;
    {
        QStringList unknown;
        QSet<QString> seen;
        for (const interchange::Placement &p : imported.clips) {
            const QString media = resolve(p);
            if (!media.isEmpty() && !seen.contains(media) && !(m_pool && m_pool->info(media))) {
                seen.insert(media);
                unknown.append(media);
            }
        }
        const QList<MediaInfo> infos = MediaPool::probeAll(unknown);
        for (int i = 0; i < unknown.size(); ++i)
            probed.insert(unknown[i], infos[i]);
    }
    MediaInfo picture;
    for (const interchange::Placement &p : imported.clips) {
        const QString media = p.video ? resolve(p) : QString();
        if (media.isEmpty())
            continue;
        const MediaInfo *known = m_pool ? m_pool->info(media) : nullptr;
        picture = known ? *known : probed.value(media);
        if (picture.valid && picture.hasVideo)
            break;
        picture = {};
    }
    int fpsNum = m_state.fpsNum, fpsDen = m_state.fpsDen;
    if (imported.fps > 0) {
        // Whole, NTSC (x1000/1001 of a whole rate), or any other in
        // thousandths (12.5 became 13000/1001 and drifted).
        const bool whole = std::abs(imported.fps - std::round(imported.fps)) < 1e-3;
        const double ntscBase = imported.fps * 1001.0 / 1000.0;
        const bool ntsc = !whole && std::abs(ntscBase - std::round(ntscBase)) < 1e-3;
        fpsNum = whole ? int(std::lround(imported.fps)) : ntsc ? int(std::lround(ntscBase) * 1000) : int(std::lround(imported.fps * 1000));
        fpsDen = whole ? 1 : ntsc ? 1001 : 1000;
    } else if (!m_state.formatSet && picture.valid) {
        TimelineState probe = TimelineState::makeDefault();
        probe.adoptFormat(picture);
        if (probe.fpsNum * qint64(fpsDen) != qint64(fpsNum) * probe.fpsDen) {
            fpsNum = probe.fpsNum;
            fpsDen = probe.fpsDen;
            // Only an EDL is read again at the new rate: an XML or AAF read
            // as EDL text lost every clip.
            if (!xml && !aaf)
                imported = interchange::parseEdl(QString::fromUtf8(bytes), double(fpsNum) / fpsDen);
        }
    }
    int videoTracks = 1, audioTracks = 1;
    for (const interchange::Placement &p : imported.clips)
        (p.video ? videoTracks : audioTracks) = qMax(p.video ? videoTracks : audioTracks, p.track);
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = (imported.title.isEmpty() ? QFileInfo(path).completeBaseName() : imported.title).left(80);
    entry.state = TimelineState::makeDefault(qBound(1, qMax(3, videoTracks), 32), qBound(1, qMax(3, audioTracks), 32));
    entry.state.setFormat(!m_state.formatSet && picture.valid ? picture.width : m_state.width,
                          !m_state.formatSet && picture.valid ? picture.height : m_state.height, fpsNum, fpsDen);
    TimelineState &state = entry.state;
    int placed = 0;
    QStringList missing;
    for (const interchange::Placement &p : imported.clips) {
        const QString media = resolve(p);
        if (media.isEmpty()) {
            missing.append(p.name.isEmpty() ? p.reel : p.name);
            continue;
        }
        if (m_pool && !m_pool->info(media) && probed.contains(media))
            m_pool->addProbed(probed.value(media));
        const MediaInfo *known = m_pool ? m_pool->info(media) : nullptr;
        const MediaInfo info = known ? *known : probed.value(media);
        if (!info.valid || (p.video && !info.hasVideo) || (!p.video && !info.hasAudio)) {
            missing.append(QFileInfo(media).fileName());
            continue;
        }
        qint64 sourceIn = p.sourceIn;
        // EDL source times count from the file's own start timecode (an
        // AAF's from the file's start).
        // EDL source times are timecode (the media's start is taken off);
        // XML <in> is already a frame offset into the file.
        if (!aaf && !xml && !info.startTimecode.isEmpty()) {
            const qint64 origin = interchange::timecodeFrames(info.startTimecode, state.fps());
            if (origin > 0 && sourceIn >= origin)
                sourceIn -= origin;
        }
        // No timecode of its own but read as one starting at an hour (as
        // most lists are): the hours go.
        const qint64 mediaFrames = state.usToFrames(info.durationUs);
        const qint64 hour = qint64(std::llround(state.fps())) * 3600;
        if (mediaFrames > 0 && sourceIn >= mediaFrames && hour > 0)
            sourceIn %= hour;
        const qint64 length = p.recordOut - p.recordIn;
        // Half a frame in: place() truncates, and the EDL's source In came
        // back a frame early at NTSC rates.
        const qint64 inUs = state.framesToUs(qMax<qint64>(0, sourceIn)) + state.framesToUs(1) / 2;
        // Half a frame over, so rounding back to frames keeps the length.
        const qint64 outUs = state.framesToUs(qMax<qint64>(0, sourceIn) + qint64(std::llround(length * p.speed))) + state.framesToUs(1) / 2;
        const int track = state.trackOfKind(p.video, p.track);
        if (track < 0) {
            // Past the 32 tracks a sequence takes: said, not dropped silently.
            missing.append(tr("%1 (on %2 %3, past the last track)").arg(p.name.isEmpty() ? QFileInfo(media).fileName() : p.name,
                                                                          p.video ? QStringLiteral("V") : QStringLiteral("A"))
                               .arg(p.track));
            continue;
        }
        const QList<int> ids = state.place(info, inUs, outUs, p.recordIn, p.video ? track : -1, p.video ? -1 : track, false,
                                           p.video, !p.video);
        if (ids.isEmpty())
            continue;
        if (std::abs(p.speed - 1) > 1e-6 || p.reverse)
            state.setSpeed(ids, p.speed, p.reverse, false);
        if (!p.enabled)
            for (const int id : ids)
                if (Clip *placed = state.find(id))
                    placed->enabled = false;
        for (const int id : ids)
            if (Clip *clip = state.find(id)) {
                clip->link = 0;
                if (p.transIn > 0)
                    clip->transIn = qMin(p.transIn, clip->duration);
            }
        ++placed;
    }
    for (const Marker &marker : imported.markers) {
        if (state.markerAt(marker.frame) >= 0)
            continue;
        state.markers.append(marker);
    }
    if (!imported.markers.isEmpty()) {
        std::sort(state.markers.begin(), state.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
        state.assignMarkerIds();
    }
    if (placed == 0) {
        emit message(tr("None of the clips in %1 were found among the project's media.").arg(QFileInfo(path).fileName()));
        return 0;
    }
    QVector<SequenceEntry> next = library();
    next.append(entry);
    m_open.append(entry.id);
    editLibrary(tr("Import %1").arg(aaf ? "AAF" : xml ? "XML" : "EDL"), next, entry.id);
    missing.removeDuplicates();
    emit message(missing.isEmpty() ? tr("Imported %n clip(s) into “%1”.", "", placed).arg(entry.name)
                                   : tr("Imported %n clip(s) into “%1”; not found: %2.", "", placed).arg(entry.name, missing.mid(0, 8).join(", ")));
    return entry.id;
}

bool Timeline::exportInterchange(const QString &kind, const QString &path) const
{
    QString text;
    QByteArray bytes;
    if (kind == "edl") {
        text = interchange::edl(activeName(), m_state, m_videoTarget);
    } else if (kind == "xml") {
        QHash<int, QString> names;
        for (const SequenceEntry &entry : m_sequences)
            names.insert(entry.id, entry.name);
        text = interchange::fcpXml(scene(), m_active, names);
    } else if (kind == "ale") {
        text = avidexport::ale(m_state);
    } else if (kind == "aaf") {
        bytes = avidexport::aaf(activeName(), m_state);
        // The AAF carries each clip's media range at 100%, forward: say so
        // when the sequence has speed changes or reversed clips.
        int changed = 0;
        for (const Clip &clip : m_state.clips)
            changed += clip.kind == "media" && (std::abs(clip.speed - 1) > 1e-9 || clip.reverse) ? 1 : 0;
        if (changed)
            emit const_cast<Timeline *>(this)->message(
                tr("%n clip(s) with a speed change or reverse play at 100% forward in the AAF.", "", changed));
    } else if (kind == "markers") {
        text = path.endsWith(".html", Qt::CaseInsensitive) || path.endsWith(".htm", Qt::CaseInsensitive)
                   ? interchange::markersHtml(activeName(), m_state)
                   : interchange::markersCsv(m_state);
    } else {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(bytes.isEmpty() ? text.toUtf8() : bytes);
    return file.commit();
}

QVariantList Timeline::clipSummaries() const
{
    QVariantList out;
    out.reserve(m_state.clips.size());
    for (const Clip &clip : m_state.clips) {
        QStringList names;
        for (const Effect &effect : clip.effects)
            if (const EffectDef *def = effects::find(effect.type); def && !def->name.isEmpty())
                names.append(def->name);
        out.append(QVariantMap{{"id", clip.id}, {"name", clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name},
                               {"start", clip.start}, {"track", clip.track}, {"video", clip.video}, {"kind", clip.kind},
                               {"effects", names}});
    }
    return out;
}

QVariantMap Timeline::searchClips(const QString &needle, const QString &kind, int limit) const
{
    QVariantList clips, found;
    const QString q = needle.trimmed();
    if (!q.isEmpty() && limit > 0)
        for (const Clip &clip : m_state.clips) {
            if ((kind == "video" && !clip.video) || (kind == "audio" && clip.video))
                continue;
            if (clips.size() >= limit && found.size() >= limit)
                break;
            const QString name = clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name;
            if (clips.size() < limit && name.contains(q, Qt::CaseInsensitive))
                clips.append(QVariantMap{{"id", clip.id}, {"name", name}, {"start", clip.start}, {"timecode", m_state.displayTime(clip.start)},
                                         {"video", clip.video}, {"path", clip.path}, {"in", clip.in},
                                         {"sourceDuration", qint64(qRound64(clip.duration * qAbs(clip.speed)))}});
            if (found.size() < limit)
                for (const Effect &effect : clip.effects) {
                    const EffectDef *def = effects::find(effect.type);
                    if (def && !def->name.isEmpty() && def->name.contains(q, Qt::CaseInsensitive)) {
                        found.append(QVariantMap{{"id", clip.id}, {"name", def->name}, {"clip", name}, {"start", clip.start},
                                                 {"timecode", m_state.displayTime(clip.start)}});
                        break;
                    }
                }
        }
    return {{"clips", clips}, {"effects", found}};
}

static seqindex::Query indexQuery(const QVariantMap &m)
{
    return seqindex::parse(m);
}

QVector<seqindex::Row> Timeline::indexRows(int flashFrames) const
{
    auto offline = [this](const QString &path) { return m_pool && m_pool->isOffline(path); };
    return seqindex::rows(m_state, offline, flashFrames);
}

QVariantMap Timeline::sequenceIndex(const QVariantMap &queryMap) const
{
    const seqindex::Query q = indexQuery(queryMap);
    auto offline = [this](const QString &path) { return m_pool && m_pool->isOffline(path); };
    const QVector<seqindex::Row> all = seqindex::rows(m_state, offline, q.flashFrames);
    const QVector<seqindex::Row> shown = seqindex::query(all, q, m_state);
    int flash = 0, offlineCount = 0;
    for (const seqindex::Row &row : all) {
        flash += row.flash;
        offlineCount += row.offline;
    }
    QVariantList list;
    list.reserve(shown.size());
    for (seqindex::Row row : shown) {
        seqindex::withText(row, m_state);
        const int label = seqindex::shownLabel(row, q);
        list.append(QVariantMap{{"id", row.id}, {"name", row.name}, {"track", row.track}, {"trackName", row.trackName},
                                {"type", row.type}, {"label", label}, {"start", row.start}, {"end", row.end}, {"duration", row.duration},
                                {"startText", row.startText}, {"endText", row.endText},
                                {"durationText", row.durationText}, {"sourceInText", row.sourceInText},
                                {"labelName", seqindex::cell(row, "label", q, m_state)}, {"effects", row.effects},
                                {"effectsText", row.effectNames.join(", ")}, {"transition", row.transition},
                                {"speedText", seqindex::cell(row, "speed", q, m_state)}, {"status", row.status()},
                                {"flash", row.flash}});
    }
    return {{"rows", list}, {"total", int(all.size())}, {"flash", flash}, {"offline", offlineCount}};
}

bool Timeline::exportSequenceIndex(const QString &path, const QVariantMap &queryMap, const QStringList &columns, const QStringList &headers) const
{
    const seqindex::Query q = indexQuery(queryMap);
    auto offline = [this](const QString &p) { return m_pool && m_pool->isOffline(p); };
    const QVector<seqindex::Row> shown = seqindex::query(seqindex::rows(m_state, offline, q.flashFrames), q, m_state);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(seqindex::csv(shown, columns.isEmpty() ? seqindex::columnKeys() : columns, headers, q, m_state).toUtf8());
    return file.commit();
}

QVariantList Timeline::markers() const
{
    // The display format's fingerprint: a frame's timecode text.
    const QString format = m_state.displayTime(107892);
    if (m_markersCached && m_markersKey.isSharedWith(m_state.markers) && format == m_markersFormat)
        return m_markersCache;
    QVariantList list;
    list.reserve(m_state.markers.size());
    for (const Marker &marker : m_state.markers)
        list.append(QVariantMap{{"id", marker.id}, {"frame", marker.frame}, {"duration", marker.duration}, {"name", marker.name},
                                {"comment", marker.comment}, {"color", marker.color},
                                {"type", marker.type.isEmpty() ? QStringLiteral("Comment") : marker.type},
                                {"url", marker.url}, {"target", marker.target},
                                {"timecode", m_state.displayTime(marker.frame)}});
    m_markersKey = m_state.markers;
    m_markersFormat = format;
    m_markersCache = list;
    m_markersCached = true;
    return list;
}

const Timeline::SelectionIndex &Timeline::selectionIndex() const
{
    auto &index = m_selectionIndex;
    if (!index.clips.isSharedWith(m_state.clips)) {
        index = {};
        index.clips = m_state.clips;
        index.rows.reserve(m_state.clips.size());
        for (int row = 0; row < m_state.clips.size(); ++row) {
            const Clip &clip = m_state.clips[row];
            index.rows.insert(clip.id, row);
            if (clip.group)
                index.groups[clip.group].append(row);
            if (clip.link)
                index.links[clip.link].append(row);
        }
    }
    return index;
}

QList<int> Timeline::selectionRows(const QSet<int> &ids) const
{
    QList<int> rows;
    if (ids.isEmpty())
        return rows;
    rows.reserve(ids.size());
    if (ids.size() * 8 < m_state.clips.size()) {
        const auto &lookup = selectionIndex().rows;
        for (int id : ids)
            if (const int row = lookup.value(id, -1); row >= 0)
                rows.append(row);
        std::sort(rows.begin(), rows.end());
    } else {
        for (int row = 0; row < m_state.clips.size(); ++row)
            if (ids.contains(m_state.clips[row].id))
                rows.append(row);
    }
    return rows;
}

QVariantList Timeline::selection() const
{
    if (m_selectionListValid)
        return m_selectionList;
    QVariantList list;
    list.reserve(m_selection.size());
    for (int row : selectionRows(m_selection))
        list.append(m_state.clips[row].id);
    m_selectionList = list;
    m_selectionListValid = true;
    return list;
}

void Timeline::setLinkedSelection(bool on)
{
    if (m_linkedSelection == on)
        return;
    m_linkedSelection = on;
    emit linkedSelectionChanged(); // the selection itself didn't change
}

QStringList Timeline::history() const
{
    QStringList list{tr("Open")};
    for (int i = 0; i < m_undo->count(); ++i)
        list.append(m_undo->text(i));
    return list;
}

QVariantList Timeline::historyEntries() const
{
    QVariantList list{QVariantMap{{"serial", 0}, {"text", tr("Open")}}};
    QHash<const QUndoCommand *, quint64> live;
    live.reserve(m_undo->count());
    for (int i = 0; i < m_undo->count(); ++i) {
        const QUndoCommand *command = m_undo->command(i);
        quint64 serial = m_historySerials.value(command);
        if (!serial)
            serial = ++m_historySerial;
        live.insert(command, serial);
        list.append(QVariantMap{{"serial", serial}, {"text", command->text()}});
    }
    m_historySerials = std::move(live); // steps gone (the cap, a new branch) drop out
    return list;
}

QList<int> Timeline::idList(const QVariantList &ids) const
{
    QList<int> list;
    list.reserve(ids.size());
    const auto lookup = m_state.finder(ids.size());
    for (const QVariant &id : ids)
        if (lookup(id.toInt()))
            list.append(id.toInt());
    return list;
}

QList<int> Timeline::expand(const QList<int> &ids) const
{
    // Keep each expansion in storage order, including groups joined
    // through a link. Large batches are cheaper to scan directly.
    if (!ids.isEmpty() && m_state.clips.size() >= 128 && ids.size() * 8 < m_state.clips.size()) {
        const auto &index = selectionIndex();
        QSet<int> seen;
        QList<int> result;
        for (int id : ids)
            if (index.rows.contains(id) && !seen.contains(id)) {
                seen.insert(id);
                result.append(id);
            }
        auto extend = [&](const auto &members, int Clip::*key) {
            QSet<int> visited;
            QList<int> rows;
            for (int id : std::as_const(result)) {
                const int group = index.clips[index.rows.value(id)].*key;
                if (group && !visited.contains(group)) {
                    visited.insert(group);
                    rows.append(members.value(group));
                }
            }
            std::sort(rows.begin(), rows.end());
            for (int row : std::as_const(rows)) {
                const int id = index.clips[row].id;
                if (!seen.contains(id)) {
                    seen.insert(id);
                    result.append(id);
                }
            }
        };
        extend(index.groups, &Clip::group);
        if (m_linkedSelection) {
            extend(index.links, &Clip::link);
            extend(index.groups, &Clip::group);
        }
        return result;
    }
    // Groups always travel together; links only while Linked Selection is on.
    QList<int> result = m_state.withGroups(ids);
    if (m_linkedSelection)
        result = m_state.withGroups(m_state.withLinked(result));
    return result;
}

void Timeline::fixTargets()
{
    const int oldVideo = m_videoTarget, oldAudio = m_audioTarget;
    if (!m_state.validTrack(m_videoTarget) || !m_state.tracks.at(m_videoTarget).video)
        m_videoTarget = m_state.trackOfKind(true, 1);
    if (!m_state.validTrack(m_audioTarget) || m_state.tracks.at(m_audioTarget).video)
        m_audioTarget = m_state.trackOfKind(false, 1);
    bool pruned = false;
    for (auto it = m_extraTargets.begin(); it != m_extraTargets.end();) {
        if (!m_state.validTrack(*it) || *it == m_videoTarget || *it == m_audioTarget) {
            it = m_extraTargets.erase(it);
            pruned = true;
        } else {
            ++it;
        }
    }
    if (pruned || oldVideo != m_videoTarget || oldAudio != m_audioTarget)
        emit targetsChanged();
}

void Timeline::setTarget(int track)
{
    if (!m_state.validTrack(track))
        return;
    m_extraTargets.remove(track);
    (m_state.tracks[track].video ? m_videoTarget : m_audioTarget) = track;
    (m_state.tracks[track].video ? m_videoTargeted : m_audioTargeted) = true;
    emit targetsChanged();
}

QList<int> Timeline::targetedTracks() const
{
    QList<int> out;
    for (const bool video : {true, false}) {
        const int primary = targetOf(video);
        if (primary < 0)
            continue;
        out.append(primary);
        QList<int> extra;
        for (const int track : m_extraTargets)
            if (m_state.validTrack(track) && m_state.tracks[track].video == video && track != primary)
                extra.append(track);
        std::sort(extra.begin(), extra.end());
        out += extra;
    }
    return out;
}

QVariantList Timeline::targetedTracksVariant() const
{
    // Kept until the targets or the tracks change (a sorted list per read).
    if (m_targetsCacheValid && m_targetsCacheTracks.isSharedWith(m_state.tracks))
        return m_targetsCache;
    QVariantList out;
    for (const int track : targetedTracks())
        out.append(track);
    m_targetsCache = out;
    m_targetsCacheTracks = m_state.tracks;
    m_targetsCacheValid = true;
    return out;
}

bool Timeline::isTrackTargeted(int track) const
{
    if (!m_state.validTrack(track))
        return false;
    const bool video = m_state.tracks[track].video;
    const int primary = targetOf(video);
    return primary >= 0 && (track == primary || m_extraTargets.contains(track));
}

void Timeline::setTrackTargeted(int track, bool on)
{
    if (!m_state.validTrack(track) || isTrackTargeted(track) == on)
        return;
    const bool video = m_state.tracks[track].video;
    if (on) {
        if (targetOf(video) < 0)
            setTarget(track);
        else {
            m_extraTargets.insert(track);
            emit targetsChanged();
        }
        return;
    }
    if (m_extraTargets.remove(track)) {
        emit targetsChanged();
        return;
    }
    // The primary goes dark: another lit track of the kind takes over.
    for (const int other : targetedTracks()) {
        if (other != track && m_state.tracks[other].video == video) {
            setTarget(other);
            return;
        }
    }
    setTargeted(video, false);
}

void Timeline::setTargeted(bool video, bool on)
{
    bool &flag = video ? m_videoTargeted : m_audioTargeted;
    if (flag == on)
        return;
    flag = on;
    if (!on) {
        for (auto it = m_extraTargets.begin(); it != m_extraTargets.end();) {
            if (m_state.validTrack(*it) && m_state.tracks[*it].video == video)
                it = m_extraTargets.erase(it);
            else
                ++it;
        }
    }
    emit targetsChanged();
}

int Timeline::targetOf(bool video) const
{
    if (!(video ? m_videoTargeted : m_audioTargeted))
        return -1;
    return video ? m_videoTarget : m_audioTarget;
}

double Timeline::keyTime(const Clip &clip, qint64 frame) const
{
    return clip.sourceAt(double(qBound(clip.start, frame, clip.end() - 1)));
}

// ---- Editing ----------------------------------------------------------------------

QVariantList Timeline::placeSequenceClips(const TimelineState &source, qint64 frame, int track, bool insert, qint64 inUs,
                                          qint64 outUs, int streams)
{
    TimelineState copy = source;
    const qint64 from = inUs >= 0 ? copy.usToFrames(inUs) : 0;
    const qint64 to = outUs > 0 ? copy.usToFrames(outUs) : copy.duration();
    if (to <= from)
        return {};
    for (int t = 0; t < copy.tracks.size(); ++t) {
        copy.clearRange(t, to, std::numeric_limits<qint64>::max() / 4);
        if (from > 0)
            copy.clearRange(t, 0, from);
    }
    // Track numbers count from the targeted (or dropped-on) tracks.
    int videoBase = 1, audioBase = 1;
    if (m_state.validTrack(track)) {
        (m_state.tracks[track].video ? videoBase : audioBase) = m_state.trackNumber(track);
    } else {
        if (m_state.validTrack(m_videoTarget))
            videoBase = m_state.trackNumber(m_videoTarget);
        if (m_state.validTrack(m_audioTarget))
            audioBase = m_state.trackNumber(m_audioTarget);
    }
    QVector<Clip> clips;
    for (Clip clip : std::as_const(copy.clips)) {
        if ((clip.video && streams == 2) || (!clip.video && streams == 1))
            continue;
        if ((clip.video && !m_videoPatched && track < 0) || (!clip.video && !m_audioPatched && track < 0))
            continue;
        clip.start -= from;
        const int number = copy.trackNumber(clip.track) + (clip.video ? videoBase : audioBase) - 1;
        clip.track = number;          // a number for now; a track below
        clips.append(clip);
    }
    if (clips.isEmpty())
        return {};
    QList<int> ids;
    edit(insert ? tr("Insert Sequence Clips") : tr("Overwrite Sequence Clips"), [&](TimelineState &state) {
        // Tracks up to the highest number needed, then numbers to tracks.
        int needVideo = 0, needAudio = 0;
        for (const Clip &c : std::as_const(clips))
            (c.video ? needVideo : needAudio) = qMax(c.video ? needVideo : needAudio, c.track);
        int haveVideo = 0, haveAudio = 0;
        for (const Track &t : std::as_const(state.tracks))
            (t.video ? haveVideo : haveAudio)++;
        if (needVideo > haveVideo)
            state.addTracks(true, needVideo - haveVideo, 999);
        if (needAudio > haveAudio)
            state.addTracks(false, needAudio - haveAudio, 999);
        QVector<Clip> placed = clips;
        for (Clip &c : placed)
            c.track = state.trackOfKind(c.video, c.track);
        ids = state.paste(placed, frame, insert);
    });
    // Nothing placed (read-only, every track locked): the selection stays
    // as it was, and says so.
    if (ids.isEmpty()) {
        emit message(tr("Nothing was placed: the target tracks are locked or the project is read-only."));
        return {};
    }
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList out;
    for (const int id : std::as_const(ids))
        out.append(id);
    return out;
}

QVariantList Timeline::dropEdit(const QString &zone, const QString &path, qint64 frame, qint64 inUs, qint64 outUs, int streams)
{
    if (zone == "insert" || zone == "overwrite")
        return placeMedia(path, frame, -1, zone == "insert", inUs, outUs, 0, streams);
    if (zone == "append")
        return placeMedia(path, m_state.duration(), -1, false, inUs, outUs, 0, streams);
    if (zone != "placeOnTop" && zone != "appendAbove")
        return {};
    // Which kind of track leads: the picture, unless there's none.
    const MediaInfo *info = path.startsWith("sequence://") || !m_pool ? nullptr : m_pool->info(path);
    const bool video = streams != 2 && (!info || info->hasVideo);
    const double fps = m_state.fps();
    qint64 length = 0;
    if (info && !info->isStill && info->durationUs > 0) {
        const qint64 a = inUs >= 0 ? inUs : 0, b = outUs > a ? outUs : info->durationUs;
        length = std::max<qint64>(1, std::llround((b - a) / 1e6 * fps));
    } else {
        const double still = m_pool ? m_pool->property("stillSeconds").toDouble() : 0;
        length = std::max<qint64>(1, std::llround((still > 0 ? still : 5) * fps));
    }
    int number = 0;
    qint64 at = frame;
    if (zone == "placeOnTop") {
        // Above every clip of that kind overlapping where it would go.
        int highest = 0;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.video == video && clip.start < frame + length && clip.end() > frame)
                highest = std::max(highest, m_state.trackNumber(clip.track));
        number = highest > 0 ? highest + 1 : m_state.trackNumber(video ? m_videoTarget : m_audioTarget);
    } else {
        // After the topmost clip under the playhead, one track up.
        const Clip *top = nullptr;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.video == video && clip.start <= frame && clip.end() > frame
                && (!top || m_state.trackNumber(clip.track) > m_state.trackNumber(top->track)))
                top = &clip;
        if (!top)
            return placeMedia(path, m_state.duration(), -1, false, inUs, outUs, 0, streams);
        number = m_state.trackNumber(top->track) + 1;
        at = top->end();
    }
    number = std::max(1, number);
    // Short of tracks: add them, in the same undo step as the edit.
    beginGesture();
    int have = 0;
    for (const Track &t : std::as_const(m_state.tracks))
        have += t.video == video;
    const bool adding = have < number;
    const bool added = adding && edit(tr("Add Tracks"), [&](TimelineState &state) { state.addTracks(video, number - have, 999); });
    const int target = m_state.trackOfKind(video, number);
    // No such track (the add was refused: the track cap, a read-only
    // sequence): nothing placed, rather than on whatever track -1 meant.
    const QVariantList placed = target >= 0 ? placeMedia(path, at, target, false, inUs, outUs, 0, streams) : QVariantList();
    endGesture();
    // Nothing placed: the tracks added for it go again (they stayed as an
    // undo step of their own).
    if (added && placed.isEmpty())
        m_undo->undo();
    return placed;
}

QVariantList Timeline::placeMedia(const QString &path, qint64 frame, int track, bool insert, qint64 inUs, qint64 outUs,
                                  qint64 fitLength, int streams)
{
    // The placement, the Default Audio Tracks breakout and the clip's
    // captions are one undo step (the first Ctrl+Z left a stereo clip the
    // preference says shouldn't exist).
    beginGesture();
    const auto gestureDone = qScopeGuard([this] { endGesture(); });
    MediaInfo info;
    if (path.startsWith("sequence://")) {
        const int id = path.mid(11).toInt();
        const int index = entryIndex(id);
        if (index < 0)
            return {};
        // A sequence can't contain itself, directly or through another.
        // Each sequence looked into once (diamond-shaped nesting was
        // exponential), and a cycle in a broken file can't recurse forever.
        QSet<int> visited;
        std::function<bool(int, int)> contains = [&](int outer, int target) {
            if (outer == target)
                return true;
            if (visited.contains(outer))
                return false;
            visited.insert(outer);
            const int i = entryIndex(outer);
            if (i < 0)
                return false;
            const TimelineState &state = outer == m_active ? m_state : m_sequences[i].state;
            for (const Clip &clip : state.clips)
                if (clip.kind == "sequence" && contains(clip.sequenceId, target))
                    return true;
            return false;
        };
        if (contains(id, m_active)) {
            emit message(tr("A sequence can't be nested inside itself."));
            return {};
        }
        SequenceEntry entry = m_sequences[index];
        if (id == m_active)
            entry.state = m_state;
        // "Insert and overwrite sequences as nests or individual clips" off:
        // the sequence's own clips (in its marked range) come in, each on the
        // track of its number counted from the target.
        if (!m_nestSequences && fitLength == 0 && id != m_active)
            return placeSequenceClips(entry.state, frame, track, insert, inUs, outUs, streams);
        info = sequenceMedia(entry);
    } else {
        const MediaInfo *found = m_pool ? m_pool->info(path) : nullptr;
        if (!found || !found->valid) {
            emit message(tr("%1 can't be placed: it isn't imported or can't be read.").arg(path));
            return {};
        }
        info = *found;
    }
    // Default Audio Tracks: stereo, 5.1 or other multichannel media as a
    // mono clip per channel, each on its own track. Clips about to break
    // out go on the target like stereo, so no 5.1 track is made for them.
    // Modify > Audio Channels on the media wins over the preference.
    const int sourceChannels = info.channels;
    const int format = m_pool && !path.startsWith("sequence://") ? m_pool->audioFormat(path) : -1;
    bool breakout = sourceChannels == 2 ? m_prefs.stereoAsMono
                  : sourceChannels == 6 ? m_prefs.surroundAsMono
                  : sourceChannels > 2 && (m_prefs.multiAsMono || m_prefs.multiAsStereo);
    bool pairs = sourceChannels > 2 && sourceChannels != 6 && m_prefs.multiAsStereo && !m_prefs.multiAsMono;
    bool monoStereo = sourceChannels == 1 && m_prefs.monoAsStereo;
    // 5.1: the first six channels as one 5.1 clip, on a 5.1 track.
    const bool surround = format == 4 && sourceChannels >= 6;
    if (format >= 0) {
        breakout = sourceChannels > 1 && (format == 1 || (format == 2 && sourceChannels > 2));
        pairs = format == 2 && sourceChannels > 2;
        monoStereo = sourceChannels == 1 && format == 3;
    }
    if (surround)
        info.channels = 6;
    if (breakout && info.channels > 2)
        info.channels = 2;
    // Mono media as Stereo: a stereo clip, the one channel on both sides,
    // that goes on stereo tracks.
    if (monoStereo)
        info.channels = 2;
    const double stillSeconds = m_pool ? m_pool->property("stillSeconds").toDouble() : 0;
    // Speed/Duration set on the master clip: placed like Fit to Fill, over
    // the marked source at that speed.
    bool masterReverse = false;
    if (m_pool && !path.startsWith("sequence://") && fitLength <= 0 && !info.isStill && info.durationUs > 0) {
        const double speed = m_pool->masterSpeed(path);
        masterReverse = m_pool->masterReverse(path);
        if (std::abs(speed - 1) > 1e-9 || masterReverse) {
            if (inUs < 0)
                inUs = 0;
            if (outUs <= inUs)
                outUs = info.durationUs;
            const qint64 natural = m_state.usToFrames(outUs) - m_state.usToFrames(inUs);
            fitLength = std::max<qint64>(1, qint64(std::llround(natural / speed)));
        }
    }
    const bool wasEmpty = m_state.clips.isEmpty();
    const QString spaceBefore = m_state.settings.workingColorSpace;
    QList<int> ids;
    // Set to Frame Size: the scale that fits the media in the frame, put on
    // the clip's Motion > Scale with the renderer's own fitting off.
    const QSizeF display = path.startsWith("sequence://") ? QSizeF() : QSizeF(MediaInfo::knownDisplaySize(path));
    const auto setToFrame = [&](TimelineState &state, const QList<int> &placed) {
        if (!m_prefs.setToFrame || !info.hasVideo || display.isEmpty() || state.width <= 0 || state.height <= 0)
            return;
        const double fit = std::min(state.width / display.width(), state.height / display.height());
        for (const int id : placed)
            if (Clip *clip = state.find(id); clip && clip->video) {
                clip->fit = 0;
                if (Effect *motion = clip->effect("motion"))
                    motion->params["scale"].value = std::round(fit * 1000) / 10;
            }
    };
    const auto markSurround = [&](TimelineState &state, const QList<int> &placed) {
        if (!surround)
            return;
        for (const int id : placed)
            if (Clip *clip = state.find(id); clip && !clip->video) {
                clip->channels = Clip::Surround51;
                clip->sourceChannels = sourceChannels;
            }
    };
    edit(insert ? tr("Insert %1").arg(info.name) : tr("Overwrite %1").arg(info.name), [&](TimelineState &state) {
        int video = m_videoTarget, audio = m_audioTarget;
        if (state.validTrack(track)) {
            const bool onVideo = state.tracks[track].video;
            const int number = state.trackNumber(track);
            // Dropped on V3 with sound but there's no A3: add the tracks
            // up to it, as Premiere does with the preference on.
            if (m_prefs.autoTracks && (onVideo ? info.hasAudio : info.hasVideo)) {
                int have = 0;
                for (const Track &t : std::as_const(state.tracks))
                    have += t.video != onVideo;
                if (have < number)
                    state.addTracks(!onVideo, number - have, 999);
            }
            const int at = state.trackOfKind(onVideo, number);
            (onVideo ? video : audio) = at;
            (onVideo ? audio : video) = state.trackOfKind(!onVideo, number);
        }
        const bool wantVideo = (track >= 0 || m_videoPatched) && streams != 2;
        const bool wantAudio = (track >= 0 || m_audioPatched) && streams != 1;
        if (fitLength > 0 && inUs >= 0 && outUs > inUs && !info.isStill) {
            // Fit to Fill: make room for exactly fitLength frames, place no
            // more than that, then stretch the clip over the marked source.
            const qint64 natural = state.usToFrames(outUs) - state.usToFrames(inUs);
            const QSet<int> receivers{wantVideo ? video : -1, wantAudio ? audio : -1};
            if (insert)
                state.openGap(frame, fitLength, receivers);
            else
                for (const int t : receivers)
                    if (state.validTrack(t) && state.editable(t))
                        state.clearRange(t, frame, frame + fitLength);
            const qint64 placeOut = natural > fitLength ? state.framesToUs(state.usToFrames(inUs) + fitLength) : outUs;
            ids = state.place(info, inUs, placeOut, frame, video, audio, false, wantVideo, wantAudio, 5);
            for (const int id : std::as_const(ids))
                if (Clip *clip = state.find(id)) {
                    clip->speed = double(natural) / double(fitLength);
                    clip->duration = fitLength;
                    clip->reverse = masterReverse;
                }
            setToFrame(state, ids);
            markSurround(state, ids);
            return;
        }
        ids = state.place(info, inUs, outUs, frame, video, audio, insert, wantVideo, wantAudio, stillSeconds > 0 ? stillSeconds : 5);
        setToFrame(state, ids);
        markSurround(state, ids);
    });
    if (ids.isEmpty()) {
        emit message(tr("Nothing was placed: the target tracks are locked."));
        return {};
    }
    if (wasEmpty && m_state.settings.workingColorSpace != spaceBefore && !m_state.settings.colorFromClip.isEmpty())
        emit colorSetupFromClip(m_state.settings.colorFromClip, m_state.settings.workingColorSpace);
    if (wasEmpty && m_prefs.mismatchWarning && m_state.formatSet && info.hasVideo && !info.isStill && info.width > 0
        && (info.width != m_state.width || info.height != m_state.height
            || (info.fpsNum > 0 && qint64(info.fpsNum) * m_state.fpsDen != qint64(m_state.fpsNum) * info.fpsDen)))
        emit clipMismatch(info.name, info.width, info.height, info.fpsNum, info.fpsDen);
    const QVariantList customMap = m_pool && !path.startsWith("sequence://") && format == 5 ? m_pool->audioChannelMap(path) : QVariantList{};
    if (!customMap.isEmpty()) {
        for (const int id : std::as_const(ids))
            if (!clipIsVideo(id))
                breakoutToChannelMap(id, sourceChannels, customMap);
    } else if (breakout)
        for (const int id : std::as_const(ids))
            if (!clipIsVideo(id)) {
                if (pairs)
                    breakoutToStereoPairs(id, sourceChannels);
                else
                    breakoutToMono(id, sourceChannels);
            }
    // The file's own captions (read on import) come along under the clip.
    if (captionSource() && !path.startsWith("sequence://")) {
        const QString srt = captionSource()(path);
        const QString kind = captionKindSource() ? captionKindSource()(path) : QString();
        if (!srt.isEmpty())
            for (const int id : std::as_const(ids))
                if (clipIsVideo(id) || !info.hasVideo) {
                    addClipCaptions(id, srt, kind);
                    break;
                }
    }
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList result;
    for (const int id : ids)
        result.append(id);
    return result;
}

QVariantList Timeline::placePunchIn(const QString &path, int track, qint64 takeFrame, qint64 in, qint64 out, double takeSeconds)
{
    if (takeSeconds >= 0)
        out = std::min(out, takeFrame + qint64(std::floor(takeSeconds * m_state.fps() + 1e-6)));
    if (out <= in) {
        QFile::remove(path);
        emit message(tr("The punch-in stopped before the In point; nothing was recorded."));
        return {};
    }
    // A take that began after In (In at the sequence's start leaves no room
    // for the preroll, so the file starts a few frames in) goes down from
    // where it began rather than not at all.
    if (takeFrame > in && takeFrame < out)
        in = takeFrame;
    // Said, not silent: the take is kept on disk either way.
    if (takeFrame > in || !m_state.validTrack(track) || m_state.tracks[track].video) {
        emit message(tr("The punch-in take %1 was kept but not placed: the record track or In point changed while recording.")
                         .arg(QFileInfo(path).fileName()));
        return {};
    }
    if (!m_pool || !m_pool->addNow(path)) {
        emit message(tr("The punch-in take %1 was kept but couldn't be read to place it.").arg(QFileInfo(path).fileName()));
        return {};
    }
    // The take's first sample is at takeFrame, so In is (in - takeFrame)
    // frames into the file; the handles either side stay in the media.
    // Half a frame in, so place()'s truncation lands on the recorded frame
    // (at 29.97 it was a frame early, the sound ~33 ms ahead of picture).
    const qint64 half = m_state.framesToUs(1) / 2;
    const qint64 inUs = m_state.framesToUs(in - takeFrame) + half, outUs = m_state.framesToUs(out - takeFrame) + half;
    return placeMedia(path, in, track, false, inUs, outUs, 0, 2);
}

int Timeline::addTitle(qint64 frame, const QString &text, qint64 frames)
{
    int id = 0;
    const qint64 length = frames > 0 ? frames : std::llround(5 * m_state.fps());
    edit(tr("New Title"), [&](TimelineState &state) {
        int track = state.overlayVideoTrack(frame, length, m_videoTarget);
        if (track < 0 && state.addTrack(true))
            track = state.overlayVideoTrack(frame, length, m_videoTarget);
        if (track < 0)
            track = m_videoTarget;
        id = state.placeTitle(frame, track, length, text);
    });
    if (id)
        setSelection({id});
    return id;
}

bool Timeline::setItemSettings(int id, const QVariantMap &item)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || clip->kind == "media")
        return false;
    const QVariantMap plain = QJsonObject::fromVariantMap(item).toVariantMap();
    return edit(tr("Edit Item"), [&](TimelineState &state) {
        for (const int member : state.withLinked({id}))
            if (Clip *c = state.find(member))
                for (auto it = plain.begin(); it != plain.end(); ++it)
                    c->item.insert(it.key(), it.value());
    });
}

QVariantList Timeline::addSynthetic(const QString &kind, qint64 frame, qint64 frames, const QVariantMap &item)
{
    QList<int> ids;
    const QVariantMap plain = QJsonObject::fromVariantMap(item).toVariantMap();
    edit(tr("New Item"), [&](TimelineState &state) { ids = state.placeSynthetic(kind, frame, m_videoTarget, m_audioTarget, frames, plain); });
    setSelection(QSet<int>(ids.begin(), ids.end()));
    QVariantList list;
    for (const int id : ids)
        list.append(id);
    return list;
}

// Picture and sound must slide the same distance, including in the preview.
static bool linkedSlideLimits(const TimelineState &state, const QList<int> &group, qint64 &low, qint64 &high)
{
    low = std::numeric_limits<qint64>::min();
    high = std::numeric_limits<qint64>::max();
    for (const int member : group) {
        qint64 l = 0, h = 0;
        if (!state.slideLimits(member, &l, &h))
            return false;
        low = std::max(low, l);
        high = std::min(high, h);
    }
    return !group.isEmpty() && low <= high;
}

QVariantMap Timeline::slidePreview(int id) const
{
    const auto group = m_state.withLinked({id});
    qint64 low, high;
    if (!linkedSlideLimits(m_state, group, low, high))
        return {};
    QVariantMap edges;
    for (const int member : group) {
        const Clip &clip = *m_state.find(member);
        edges.insert(QString::number(m_state.adjacentBefore(clip)->id), "tail");
        edges.insert(QString::number(member), "move");
        edges.insert(QString::number(m_state.adjacentAfter(clip)->id), "head");
    }
    return {{"min", double(low)}, {"max", double(high)}, {"edges", edges}};
}

bool Timeline::slideClip(int id, qint64 delta)
{
    const auto group = m_state.withLinked({id});
    qint64 low, high;
    if (!linkedSlideLimits(m_state, group, low, high))
        return false;
    const qint64 d = std::clamp(delta, low, high);
    if (d == 0)
        return false;
    return edit(tr("Slide"), [&](TimelineState &state) {
        for (const int member : group)
            state.slide(member, d);
    });
}

bool Timeline::rateStretch(int id, bool head, qint64 delta)
{
    return edit(tr("Rate Stretch"), [&](TimelineState &state) { state.rateStretch(id, head, delta); });
}

bool Timeline::setAudioLevel(const QVariantList &ids, double db, bool relative)
{
    const QList<int> list = expand(idList(ids));
    return edit(tr("Audio Gain"), [&](TimelineState &state) { state.setLevel(list, db, relative); });
}

namespace {
// The loudest sample of [first, first + count) of `path` at 16 kHz (count
// < 0: to the end): from the file's waveform peaks when they're ready
// (100 per second, already the loudest of each), else decoded; kept per
// file and range while the file is unchanged, so Audio Gain opening again
// doesn't decode again.
double loudestDb(const QString &path, qint64 first, qint64 count, const std::function<float()> &decode)
{
    static QMutex mutex;
    static QHash<QString, double> known;
    const QFileInfo file(path);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5").arg(path).arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch()).arg(first).arg(count);
    {
        QMutexLocker lock(&mutex);
        if (const auto it = known.constFind(key); it != known.constEnd())
            return *it;
    }
    float peak = -1;
    const QVector<float> peaks = WaveformStore::instance()->peaks(path);
    if (!peaks.isEmpty()) {
        constexpr int rate = 16000;
        const qint64 from = std::max<qint64>(0, first * WaveformStore::kBucketsPerSecond / rate);
        const qint64 to = count < 0 ? peaks.size() : std::min<qint64>(peaks.size(), (first + count) * WaveformStore::kBucketsPerSecond / rate + 1);
        if (from < to) {
            peak = 0;
            for (qint64 i = from; i < to; ++i)
                peak = std::max(peak, peaks[i]);
        }
    }
    if (peak < 0)
        peak = decode();
    const double db = peak <= 1e-6 ? -96 : 20 * std::log10(peak);
    QMutexLocker lock(&mutex);
    if (known.size() > 4096)
        known.clear();
    known.insert(key, db);
    return db;
}
}

namespace {
// The loudest sample of `count` samples (at 16 kHz) from `first` of the
// file (count < 0: all of it), in dB; safe on any thread.
double rangePeakDb(const QString &path, qint64 first, qint64 count)
{
    return loudestDb(path, first, count, [&]() -> float {
        constexpr int rate = 16000;
        AudioDecoder decoder(path, rate);
        if (!decoder.isOpen())
            return 0;
        const qint64 n = count >= 0 ? count : qint64(MediaInfo::probe(path).durationUs * rate / 1000000);
        std::vector<float> buffer(8192 * 2);
        float peak = 0;
        for (qint64 at = first; at < first + n; at += 8192) {
            const int chunk = int(qMin<qint64>(8192, first + n - at));
            decoder.read(at, chunk, buffer.data());
            for (int i = 0; i < chunk * 2; ++i)
                peak = qMax(peak, std::abs(buffer[i]));
        }
        return peak;
    });
}
}

double Timeline::peakDb(int id) const
{
    // Normalize needs the loudest sample the clip plays: decode its range
    // at a low rate, which keeps peaks close and is fast.
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || clip->kind != "media")
        return -96;
    constexpr int rate = 16000;
    const qint64 first = qint64(m_state.framesToUs(clip->in) * rate / 1e6);
    const qint64 count = qint64(m_state.framesToUs(qint64(std::ceil(clip->duration * clip->speed))) * rate / 1e6);
    return rangePeakDb(clip->path, first, count);
}

int Timeline::measurePeakLater(const QVariantList &ids, const QStringList &paths)
{
    // What to decode, worked out here; the decoding on a worker.
    struct Job { QString path; qint64 first = 0, count = -1; double gain = 0; };
    QVector<Job> jobs;
    constexpr int rate = 16000;
    for (const QString &path : paths)
        jobs.append({path, 0, -1, masterAudioGain(path)});
    for (const QVariant &value : ids)
        if (const Clip *clip = m_state.peek(value.toInt()); clip && !clip->video && clip->kind == "media")
            jobs.append({clip->path, qint64(m_state.framesToUs(clip->in) * rate / 1e6),
                         qint64(m_state.framesToUs(qint64(std::ceil(clip->duration * clip->speed))) * rate / 1e6), 0});
    const int token = ++m_peakToken;
    QPointer<Timeline> self(this);
    backgroundPool()->start([self, jobs, token] {
        double loudest = -96;
        for (const Job &job : jobs)
            loudest = std::max(loudest, rangePeakDb(job.path, job.first, job.count) + job.gain);
        QMetaObject::invokeMethod(qApp, [self, token, loudest] {
            if (self)
                emit self->peakMeasured(token, loudest);
        }, Qt::QueuedConnection);
    });
    return token;
}

namespace {
// The master Amplify that Audio Gain on a master clip keeps.
int masterGainIndex(const QVector<Effect> &list)
{
    for (int i = 0; i < list.size(); ++i)
        if (list[i].type == "gain" && list[i].strings.value("masterGain").toBool())
            return i;
    return -1;
}
}

bool Timeline::setMasterAudioGain(const QStringList &paths, double db, bool relative)
{
    if (paths.isEmpty() || !std::isfinite(db))
        return false;
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    auto next = m_state.masterEffects;
    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;
        QVector<Effect> list = next.value(path);
        const int at = masterGainIndex(list);
        const double before = at >= 0 ? list[at].params.value("gain").value : 0;
        const double value = std::clamp(relative ? before + db : db, -96.0, 30.0);
        if (std::abs(value) < 0.005) {
            if (at >= 0)
                list.removeAt(at);
        } else if (at >= 0) {
            list[at].params["gain"] = Param{value, {}};
        } else {
            Effect gain = effects::make("gain");
            gain.params["gain"] = Param{value, {}};
            gain.strings["masterGain"] = true;
            gain.strings["instanceName"] = tr("Audio Gain");
            list.prepend(gain);
        }
        if (list.isEmpty())
            next.remove(path);
        else
            next.insert(path, list);
    }
    if (next == m_state.masterEffects)
        return false;
    m_undo->push(new MasterCommand(this, m_state.masterEffects, next, tr("Audio Gain"), QString(), m_gesture));
    return true;
}

double Timeline::masterAudioGain(const QString &path) const
{
    const QVector<Effect> list = m_state.masterEffects.value(path);
    const int at = masterGainIndex(list);
    return at >= 0 ? list[at].params.value("gain").value : 0;
}

double Timeline::mediaPeakDb(const QString &path) const
{
    return rangePeakDb(path, 0, -1);
}

namespace {
// Puts dragged clips on their destination tracks: the `kind` clips `rows`
// rows over, each within its kind; with `mirror` the other kind's (the
// linked audio of dragged video) the other way, together, as Premiere's
// drag does (V1 up to V2 takes A1 down to A2).
void shiftRows(const TimelineState &state, QVector<Clip> &source, bool kind, int rows, bool mirror)
{
    if (rows == 0)
        return;
    const QVector<int> order = state.displayOrder();
    QVector<int> rowOf(state.tracks.size(), -1);
    int first[2] = {INT_MAX, INT_MAX}, last[2] = {-1, -1};
    for (int row = 0; row < order.size(); ++row) {
        rowOf[order[row]] = row;
        const int side = state.tracks[order[row]].video == kind ? 0 : 1;
        first[side] = qMin(first[side], row);
        last[side] = qMax(last[side], row);
    }
    const auto rowOfTrack = [&](int track) { return track >= 0 && track < rowOf.size() ? rowOf[track] : -1; };
    int low = INT_MAX, high = -1;
    for (const Clip &clip : std::as_const(source))
        if (clip.video != kind && rowOfTrack(clip.track) >= 0) {
            low = qMin(low, rowOfTrack(clip.track));
            high = qMax(high, rowOfTrack(clip.track));
        }
    const int other = mirror && high >= 0 ? qBound(first[1] - low, -rows, last[1] - high) : 0;
    for (Clip &clip : source) {
        const int row = rowOfTrack(clip.track);
        if (row < 0)
            continue;
        if (clip.video == kind && last[0] >= 0)
            clip.track = order[qBound(first[0], row + rows, last[0])];
        else if (clip.video != kind && other)
            clip.track = order[row + other];
    }
}
}

bool Timeline::moveClips(const QVariantList &ids, qint64 frames, int rows, bool mirror)
{
    const QList<int> list = idList(ids);
    return edit(tr("Move"), [&](TimelineState &state) { state.move(list, frames, rows, mirror); });
}

bool Timeline::duplicateClips(const QVariantList &ids, qint64 frames, int rows)
{
    const QList<int> list = expand(idList(ids)); // with links and groups, as a drag takes them
    if (list.isEmpty() || (frames == 0 && rows == 0))
        return false;
    QList<int> copies;
    const bool ok = edit(tr("Duplicate"), [&](TimelineState &state) {
        // Copies keep their links among themselves, under new link ids,
        // then move as the drag says, overwriting what's there.
        const TimelineState before = state;
        QHash<int, int> links, groups;
        // Groups too: copies form their own groups (they joined the
        // originals', so the next drag of a copy took the originals along).
        int nextGroup = 1;
        for (const Clip &clip : std::as_const(state.clips))
            nextGroup = qMax(nextGroup, clip.group + 1);
        QVector<Clip> made;
        for (const int id : list) {
            const Clip *clip = state.find(id);
            if (!clip)
                continue;
            Clip copy = *clip;
            copy.id = state.nextId++;
            if (copy.link) {
                auto it = links.find(copy.link);
                if (it == links.end())
                    it = links.insert(copy.link, state.nextLink++);
                copy.link = it.value();
            }
            if (copy.group) {
                auto it = groups.find(copy.group);
                if (it == groups.end())
                    it = groups.insert(copy.group, nextGroup++);
                copy.group = it.value();
            }
            made.append(copy);
            copies.append(copy.id);
        }
        state.clips += made;
        // Copies that can't move (a locked row) would sit on the originals.
        if (!state.move(copies, frames, rows, true)) {
            state = before;
            copies.clear();
        }
    });
    if (ok) {
        m_selection = QSet<int>(copies.begin(), copies.end());
        m_selectionListValid = false;
        m_selectionSummaryValid = false;
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::rearrangeClips(const QVariantList &ids, qint64 frames, int rows)
{
    const QList<int> list = expand(idList(ids));
    if (list.isEmpty() || (frames == 0 && rows == 0))
        return false;
    QList<int> placed;
    bool refused = false;
    const bool ok = edit(tr("Rearrange"), [&](TimelineState &state) {
        const TimelineState before = state;
        const Clip *primary = state.find(list.first());
        if (!primary)
            return;
        const bool kind = primary->video;
        qint64 earliest = std::numeric_limits<qint64>::max(), latest = 0;
        QVector<Clip> source;
        QSet<int> fromTracks;
        for (const int id : list)
            if (const Clip *clip = state.find(id)) {
                if (!state.editable(clip->track))
                    return;
                earliest = qMin(earliest, clip->start);
                latest = qMax(latest, clip->end());
                fromTracks.insert(clip->track);
                source.append(*clip);
            }
        if (source.isEmpty())
            return;
        const qint64 dropAt = qMax<qint64>(0, earliest + frames);
        for (Clip &clip : source)
            clip.start -= earliest;
        // The linked clips mirror the drag; when their mirror tracks can't
        // take them, they stay on their own.
        for (const bool mirror : {true, false}) {
            QVector<Clip> moved = source;
            shiftRows(state, moved, kind, rows, mirror);
            qint64 at = dropAt;
            // Extract: the clips go and what followed them on their tracks
            // closes up, unless something else sits in the gap.
            const QSet<int> moving(list.begin(), list.end());
            state.clips.removeIf([&](const Clip &clip) { return moving.contains(clip.id); });
            const qint64 gap = latest - earliest;
            bool closed = true;
            for (const int track : fromTracks)
                for (const Clip &clip : state.clips)
                    if (clip.track == track && clip.start < latest && clip.end() > earliest)
                        closed = false;
            if (closed) {
                for (Clip &clip : state.clips)
                    if (fromTracks.contains(clip.track) && clip.start >= latest)
                        clip.start -= gap;
                // A drop past where they were moves up with what closed the gap.
                if (at >= latest)
                    at -= gap;
                else if (at > earliest)
                    at = earliest;
            }
            placed = state.paste(moved, at, true);
            // A destination that can't take a clip (locked, frozen, or audio of
            // another layout) would drop it after it was extracted: no edit.
            if (placed.size() == moved.size()) {
                refused = false;
                break;
            }
            state = before;
            placed.clear();
            refused = true;
        }
    });
    if (refused)
        emit message(tr("Some clips can't go to those tracks (locked, or a different channel layout); nothing moved."));
    if (ok && !placed.isEmpty()) {
        m_selection = QSet<int>(placed.begin(), placed.end());
        m_selectionListValid = false;
        m_selectionSummaryValid = false;
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::insertMoveClips(const QVariantList &ids, qint64 frames, int rows, bool copy)
{
    const QList<int> list = expand(idList(ids));
    if (list.isEmpty())
        return false;
    QList<int> placed;
    bool refused = false;
    const bool ok = edit(copy ? tr("Duplicate and Insert") : tr("Insert Move"), [&](TimelineState &state) {
        const TimelineState before = state;
        const Clip *primary = state.find(list.first());
        if (!primary)
            return;
        const bool kind = primary->video;
        qint64 earliest = std::numeric_limits<qint64>::max();
        QVector<Clip> source;
        for (const int id : list)
            if (const Clip *clip = state.find(id)) {
                // A move takes clips off their tracks: not off locked ones.
                if (!copy && !state.editable(clip->track))
                    return;
                earliest = qMin(earliest, clip->start);
                source.append(*clip);
            }
        if (source.isEmpty())
            return;
        const qint64 at = qMax<qint64>(0, earliest + frames);
        for (Clip &clip : source)
            clip.start -= earliest;
        // The linked clips mirror the drag; when their mirror tracks can't
        // take them, they stay on their own.
        for (const bool mirror : {true, false}) {
            QVector<Clip> moved = source;
            shiftRows(state, moved, kind, rows, mirror);
            // The originals leave a gap where they were (a plain move); the
            // insert point opens up on the tracks they land on.
            if (!copy) {
                const QSet<int> moving(list.begin(), list.end());
                state.clips.removeIf([&](const Clip &clip) { return moving.contains(clip.id); });
            }
            placed = state.paste(moved, at, true);
            // Every clip lands or none moves: a moved clip that a locked or
            // incompatible track refused would otherwise be gone.
            if (placed.size() == moved.size()) {
                refused = false;
                break;
            }
            state = before;
            placed.clear();
            refused = true;
        }
    });
    if (refused)
        emit message(tr("Some clips can't go to those tracks (locked, or a different channel layout); nothing moved."));
    if (ok && !placed.isEmpty()) {
        m_selection = QSet<int>(placed.begin(), placed.end());
        m_selectionListValid = false;
        m_selectionSummaryValid = false;
        emit selectionChanged();
    }
    return ok;
}

bool Timeline::nudgeSelection(qint64 frames)
{
    const QList<int> list(m_selection.begin(), m_selection.end());
    return edit(tr("Nudge"), [&](TimelineState &state) { state.nudge(list, frames); });
}

QVariantMap Timeline::rollLimits(int id, bool head) const
{
    qint64 low = 0, high = 0;
    if (!m_state.rollLimits(id, head, &low, &high))
        return {};
    QVariantMap edges;
    for (const int member : m_state.withLinked({id})) {
        const Clip &clip = *m_state.find(member);
        const Clip *other = head ? m_state.adjacentBefore(clip) : m_state.adjacentAfter(clip);
        if (other && m_state.editable(clip.track)) {
            edges.insert(QString::number(member), head ? "head" : "tail");
            edges.insert(QString::number(other->id), head ? "tail" : "head");
        }
    }
    return {{"min", double(low)}, {"max", double(high)}, {"edges", edges}};
}

bool Timeline::trimClip(int id, bool head, qint64 delta, bool ripple, bool alone)
{
    return edit(ripple ? tr("Ripple Trim") : tr("Trim"), [&](TimelineState &state) {
        if (m_linkedSelection && !alone) {
            state.trim(id, head, delta, ripple);
            return;
        }
        const int link = state.find(id) ? state.find(id)->link : 0;
        if (Clip *clip = state.find(id))
            clip->link = 0;
        state.trim(id, head, delta, ripple);
        if (Clip *clip = state.find(id))
            clip->link = link;
    });
}

// A deliberate multi-selection trims by a common delta. Keep the usual
// linked trim for a single pair (merged media can have inset components).
QVariantMap Timeline::selectionTrimLimits(int id, bool head) const
{
    if (m_selection.size() < 2 || !m_selection.contains(id))
        return {};
    const auto lookup = m_state.finder(m_selection.size());
    const Clip *primary = lookup(id);
    if (!primary)
        return {};
    bool independent = !m_linkedSelection || !primary->link;
    qint64 low = -std::numeric_limits<qint64>::max(), high = std::numeric_limits<qint64>::max();
    QVariantMap edges;
    for (int member : m_selection) {
        const Clip *clip = lookup(member);
        if (!clip)
            return {};
        independent |= clip->link != primary->link;
        edges.insert(QString::number(member), head ? QStringLiteral("head") : QStringLiteral("tail"));
        if (!m_state.editable(clip->track)) {
            low = high = 0;
            continue;
        }
        const auto &gaps = derived(member);
        if (head) {
            const auto room = gaps.gapBefore < 0 ? clip->start : gaps.gapBefore;
            low = qMax(low, -qMin(room, m_state.roomBefore(*clip)));
            high = qMin(high, clip->duration - 1);
        } else {
            low = qMax(low, 1 - clip->duration);
            high = qMin(high, m_state.roomAfter(*clip));
            if (gaps.gapAfter >= 0)
                high = qMin(high, gaps.gapAfter);
        }
    }
    if (!independent)
        return {};
    return {{"min", double(low)}, {"max", double(high)}, {"edges", edges}};
}

bool Timeline::trimSelection(int id, bool head, qint64 delta)
{
    const auto limits = selectionTrimLimits(id, head);
    if (limits.isEmpty())
        return trimClip(id, head, delta);
    delta = qBound(limits.value("min").toLongLong(), delta, limits.value("max").toLongLong());
    if (!delta)
        return false;
    return edit(tr("Trim Selected Clips"), [&](TimelineState &state) {
        // Each selected edge is represented once, including linked audio.
        for (int member : std::as_const(m_selection)) {
            Clip *clip = state.find(member);
            const int link = clip->link;
            clip->link = 0;
            state.trim(member, head, delta, false);
            clip->link = link;
        }
    });
}

QVariantMap Timeline::rippleFollowers(int id, bool head) const
{
    QVariantMap followers;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return followers;
    QHash<int, qint64> before;
    before.reserve(m_state.clips.size());
    for (const Clip &c : m_state.clips)
        before.insert(c.id, c.start);
    // A frame each way: the edge may have no room to grow, or no room to shrink.
    for (const qint64 delta : {qint64(head ? 1 : -1), qint64(head ? -1 : 1)}) {
        TimelineState trial = m_state;
        if (!m_linkedSelection)
            if (Clip *c = trial.find(id))
                c->link = 0;
        if (!trial.trim(id, head, delta, true))
            continue;
        for (const Clip &c : std::as_const(trial.clips))
            if (c.id != id && before.contains(c.id) && before.value(c.id) != c.start)
                followers.insert(QString::number(c.id), true);
        break;
    }
    return followers;
}

bool Timeline::trimAudioToSample(int id, bool head, double sourceSec)
{
    const Clip *clip = m_state.peek(id);
    const double fps = m_state.fps();
    if (!clip || clip->video || clip->reverse || std::abs(clip->speed - 1) > 1e-9 || clip->remap() || sourceSec < 0 || fps <= 0
        || !m_state.editable(clip->track))
        return false;
    // The sequence frame (fractional) the sample plays at, and the frame
    // edge it falls in: within a 1/1000 frame of an edge counts as on it.
    const double at = double(clip->start) + (sourceSec * fps - double(clip->in));
    const qint64 edge = head ? qint64(std::floor(at + 1e-3)) : qint64(std::ceil(at - 1e-3));
    const qint64 delta = edge - (head ? clip->start : clip->end());
    const bool onEdge = std::abs(at - double(edge)) < 1e-3;
    if (head ? edge >= clip->end() : edge <= clip->start)
        return false;
    bool ok = true;
    const bool changed = edit(tr("Trim to Sample"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (delta != 0) {
            const int link = c->link;
            c->link = 0;
            state.trim(id, head, delta, false);
            c = state.find(id);
            c->link = link;
            if ((head ? c->start : c->end()) != edge) {
                ok = false; // a neighbour or the media's end is in the way
                state = m_state;
                return;
            }
        }
        (head ? c->headSec : c->tailSec) = onEdge ? -1 : sourceSec;
    });
    return changed && ok;
}

bool Timeline::rollEdit(int id, bool head, qint64 delta)
{
    return edit(tr("Rolling Edit"), [&](TimelineState &state) { state.roll(id, head, delta); });
}

bool Timeline::rollTransitionCut(int id, bool head, qint64 delta)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || delta == 0)
        return false;
    // Keyed on the cut's other clip too, so the drag's steps merge though
    // the clip's own start moves.
    const Clip *other = head ? m_state.adjacentBefore(*clip) : m_state.adjacentAfter(*clip);
    if (!other)
        return false;
    return edit(tr("Move Cut"), [&](TimelineState &state) { state.roll(id, head, delta); },
                QString("rollCut:%1:%2").arg(qMin(id, other->id)).arg(qMax(id, other->id)));
}

bool Timeline::slipClips(const QVariantList &ids, qint64 delta)
{
    const QList<int> list = idList(ids);
    return edit(tr("Slip"), [&](TimelineState &state) { state.slip(list, delta); });
}

namespace {
// The linked partner a clip's out-of-sync badge measures against.
const Clip *syncPartner(const TimelineState &state, const Clip &clip)
{
    if (!clip.link || clip.holdAt >= 0)
        return nullptr;
    for (const Clip &other : state.clips)
        if (other.link == clip.link && other.id != clip.id && other.video != clip.video && other.path == clip.path
            && other.holdAt < 0 && std::abs(other.speed - clip.speed) < 1e-9 && other.reverse == clip.reverse)
            return &other;
    return nullptr;
}
}

bool Timeline::rotateClips(const QVariantList &ids, double degrees)
{
    const QList<int> list = idList(ids);
    return edit(tr("Rotate"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            Effect *motion = clip->effect("motion");
            if (!motion) {
                clip->effects.prepend(effects::make("motion"));
                motion = clip->effect("motion");
            }
            Param &param = motion->params["rotation"];
            param.value += degrees;
            for (Keyframe &key : param.keys)
                key.value += degrees;
        }
    });
}

bool Timeline::kenBurns(const QVariantList &ids, const QString &style)
{
    static const QStringList styles{"zoomIn", "zoomOut", "panLeft", "panRight", "panUp", "panDown"};
    if (!styles.contains(style))
        return false;
    const QList<int> list = idList(ids);
    return edit(tr("Ken Burns"), [&](TimelineState &state) {
        // Zooms go 100 to 115 %; pans run at 120 % across most of the room
        // that leaves, so no edge of the picture comes into view.
        const double zoom = 115, panScale = 120;
        const double dx = (panScale / 100 - 1) * state.width / 2 * 0.8, dy = (panScale / 100 - 1) * state.height / 2 * 0.8;
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track) || clip->duration < 2)
                continue;
            Effect *motion = clip->effect("motion");
            if (!motion) {
                clip->effects.prepend(effects::make("motion"));
                motion = clip->effect("motion");
            }
            const double first = clip->sourceAt(double(clip->start)), last = clip->sourceAt(double(clip->end() - 1));
            const auto keyed = [&](const char *key, double from, double to) {
                Param &param = motion->params[QString::fromLatin1(key)];
                param.keys.clear();
                param.value = from;
                param.setKey(first, from, 0);
                param.setKey(last, to, 0);
            };
            const auto still = [&](const char *key, double value) {
                Param &param = motion->params[QString::fromLatin1(key)];
                param.keys.clear();
                param.value = value;
            };
            if (style == "zoomIn" || style == "zoomOut") {
                keyed("scale", style == "zoomIn" ? 100 : zoom, style == "zoomIn" ? zoom : 100);
                still("x", 0);
                still("y", 0);
            } else {
                still("scale", panScale);
                // The view travels one way, so the picture moves the other.
                const bool across = style == "panLeft" || style == "panRight";
                const double sign = style == "panRight" || style == "panDown" ? 1 : -1;
                keyed(across ? "x" : "y", sign * (across ? dx : dy), -sign * (across ? dx : dy));
                still(across ? "y" : "x", 0);
            }
        }
    });
}

bool Timeline::flipClips(const QVariantList &ids, bool horizontal)
{
    const QList<int> list = idList(ids);
    const QString type = horizontal ? QStringLiteral("flipH") : QStringLiteral("flipV");
    return edit(horizontal ? tr("Flip Horizontal") : tr("Flip Vertical"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            const int before = clip->effects.size();
            clip->effects.removeIf([&](const Effect &effect) { return effect.type == type; });
            if (clip->effects.size() == before)
                clip->effects.append(effects::make(type));
        }
    });
}

bool Timeline::moveIntoSync(int id)
{
    return edit(tr("Move into Sync"), [&](TimelineState &state) {
        const Clip *clip = state.find(id);
        const Clip *other = clip ? syncPartner(state, *clip) : nullptr;
        if (!other)
            return;
        const qint64 offset = qint64(std::llround(double(clip->start) - other->frameAt(clip->sourceAt(double(clip->start)))));
        if (offset != 0)
            state.move({id}, -offset, 0);
    });
}

bool Timeline::slipIntoSync(int id)
{
    return edit(tr("Slip into Sync"), [&](TimelineState &state) {
        Clip *clip = state.find(id);
        const Clip *other = clip ? syncPartner(state, *clip) : nullptr;
        if (!other || !state.editable(clip->track) || clip->sourceUs < 0)
            return;
        const qint64 delta = qint64(std::llround(other->sourceAt(double(clip->start)) - clip->sourceAt(double(clip->start))));
        const qint64 low = -clip->in;
        const qint64 high = state.sourceFrames(*clip) - clip->in - qint64(std::ceil(clip->duration * clip->speed));
        if (delta != 0 && low <= high)
            clip->in += qBound(low, delta, high);
    });
}

bool Timeline::splitClip(int id, qint64 frame)
{
    const QList<int> group = expand({id});
    return edit(tr("Razor"), [&](TimelineState &state) { state.split(group, frame); });
}

bool Timeline::splitClipOnly(int id, qint64 frame)
{
    if (!std::as_const(m_state).find(id))
        return false;
    return edit(tr("Razor"), [&](TimelineState &state) { state.split({id}, frame); });
}

bool Timeline::splitAt(qint64 frame, bool allTracks)
{
    QList<int> ids;
    if (!m_selection.isEmpty() && !allTracks)
        ids = QList<int>(m_selection.begin(), m_selection.end());
    else
        // Without a selection only the targeted tracks are cut: Add Edit
        // used to cut every track, a voice-over's neighbours included.
        // Only clips under the frame (every clip of the targeted tracks
        // went in before); each track's targeting asked once.
        {
            QHash<int, bool> targeted;
            for (const Clip &clip : std::as_const(m_state.clips)) {
                if (clip.start >= frame || frame >= clip.end())
                    continue;
                auto it = targeted.constFind(clip.track);
                if (it == targeted.constEnd())
                    it = targeted.insert(clip.track, allTracks || isTrackTargeted(clip.track));
                if (*it)
                    ids.append(clip.id);
            }
        }
    if (ids.isEmpty())
        return false;
    return edit(tr("Add Edit"), [&](TimelineState &state) { state.split(ids, frame); });
}

bool Timeline::deleteSelection(bool ripple)
{
    if (m_selection.isEmpty())
        return false;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(ripple ? tr("Ripple Delete") : tr("Clear"), [&](TimelineState &state) { state.remove(ids, ripple); });
}

bool Timeline::rippleDeleteGap(int track, qint64 frame)
{
    if (!m_state.editable(track)) {
        emit message(tr("Track is locked or frozen."));
        return false;
    }
    if (m_state.clipAt(track, frame)) {
        emit message(tr("There is a clip at this position, not a gap."));
        return false;
    }
    qint64 from = 0, to = -1;
    for (const Clip &clip : std::as_const(m_state.clips)) {
        if (clip.track != track)
            continue;
        if (clip.end() <= frame)
            from = qMax(from, clip.end());
        if (clip.start > frame)
            to = to < 0 ? clip.start : qMin(to, clip.start);
    }
    if (to <= from) {
        emit message(tr("There is no gap between clips here to close."));
        return false;
    }
    // The gap's track and every sync-locked one close it together.
    auto follows = [&](const TimelineState &state, int t) {
        return state.editable(t) && (t == track || state.tracks[t].syncLock);
    };
    bool blocked = false;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (follows(m_state, clip.track) && clip.start < to && clip.end() > from)
            blocked = true;
    if (blocked) {
        // Sync-locked tracks have clips across the gap: close it on this
        // track alone, taking linked partners along when they have room.
        const qint64 shift = to - from;
        QSet<int> moving, links;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.track == track && clip.start >= to) {
                moving.insert(clip.id);
                if (clip.link)
                    links.insert(clip.link);
            }
        QSet<int> partners;
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.link && links.contains(clip.link) && !moving.contains(clip.id))
                partners.insert(clip.id);
        // The clips staying put on each partner's track, sorted by start
        // once: each partner's shifted place is then checked by a search
        // (a scan of every clip per partner before).
        bool partnersFit = true;
        QHash<int, QVector<QPair<qint64, qint64>>> staying;
        for (const Clip &p : std::as_const(m_state.clips))
            if (partners.contains(p.id))
                staying.insert(p.track, {});
        for (const Clip &other : std::as_const(m_state.clips))
            if (const auto it = staying.find(other.track); it != staying.end() && !partners.contains(other.id) && !moving.contains(other.id))
                it->append({other.start, other.end()});
        // Each track's spans by start, with the furthest end so far.
        for (auto it = staying.begin(); it != staying.end(); ++it) {
            std::sort(it->begin(), it->end());
            qint64 furthest = std::numeric_limits<qint64>::min();
            for (auto &span : *it)
                span.second = furthest = std::max(furthest, span.second);
        }
        for (const Clip &p : std::as_const(m_state.clips)) {
            if (!partners.contains(p.id))
                continue;
            if (!m_state.editable(p.track) || p.start - shift < 0) {
                partnersFit = false;
                break;
            }
            // Overlap: a staying clip starting before my shifted end whose
            // reach (furthest end among those) passes my shifted start.
            const QVector<QPair<qint64, qint64>> &spans = staying[p.track];
            const qint64 a = p.start - shift, b = p.end() - shift;
            const auto past = std::lower_bound(spans.cbegin(), spans.cend(), qMakePair(b, std::numeric_limits<qint64>::min()));
            if (past != spans.cbegin() && std::prev(past)->second > a) {
                partnersFit = false;
                break;
            }
        }
        if (partnersFit)
            moving.unite(partners);
        return edit(tr("Ripple Delete"), [&](TimelineState &state) {
            for (Clip &clip : state.clips)
                if (moving.contains(clip.id))
                    clip.start -= shift;
        });
    }
    return edit(tr("Ripple Delete"), [&](TimelineState &state) {
        for (Clip &clip : state.clips)
            if (follows(state, clip.track) && clip.start >= to)
                clip.start -= to - from;
        state.rippleMarkers(to, from - to);
    });
}

QVariantMap Timeline::gapAt(int track, qint64 frame) const
{
    if (track < 0 || !m_state.validTrack(track) || m_state.clipAt(track, frame))
        return {};
    qint64 from = 0, to = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        if (clip.end() <= frame)
            from = qMax(from, clip.end());
        if (clip.start > frame)
            to = to < 0 ? clip.start : qMin(to, clip.start);
    }
    if (to <= from)
        return {};

    // Collect tracks sharing this empty gap: the clicked track plus editable
    // tracks that are empty across (from, to) and either hold a clip linked to
    // a bordering clip (when Linked Selection is on) or are sync-locked with
    // this track and carry clips (matching rippleDeleteGap).
    QSet<int> borderLinks;
    if (m_linkedSelection) {
        for (const Clip &clip : m_state.clips)
            if (clip.track == track && clip.link != 0 && (clip.end() == from || clip.start == to))
                borderLinks.insert(clip.link);
    }
    const bool trackSync = m_state.tracks[track].syncLock;
    QSet<int> linkedTracks, populatedTracks, overlappingTracks;
    for (const Clip &clip : m_state.clips) {
        populatedTracks.insert(clip.track);
        if (clip.start < to && clip.end() > from)
            overlappingTracks.insert(clip.track);
        if (clip.link != 0 && borderLinks.contains(clip.link))
            linkedTracks.insert(clip.track);
    }
    bool syncBlocked = false;
    if (trackSync) {
        for (int t = 0; t < int(m_state.tracks.size()); ++t)
            if (t != track && m_state.editable(t) && m_state.tracks[t].syncLock && overlappingTracks.contains(t)) {
                syncBlocked = true;
                break;
            }
    }
    QVariantList tracks;
    tracks.append(track);
    for (int t = 0; t < int(m_state.tracks.size()); ++t) {
        if (t == track || !m_state.editable(t) || overlappingTracks.contains(t))
            continue;
        const bool isLinkedPartner = linkedTracks.contains(t);
        const bool isSyncPartner = trackSync && !syncBlocked && m_state.tracks[t].syncLock && populatedTracks.contains(t);
        if (isLinkedPartner || isSyncPartner)
            tracks.append(t);
    }
    return {{"start", from}, {"end", to}, {"tracks", tracks}};
}

bool Timeline::liftInOut(bool extract)
{
    if (m_state.inPoint < 0 && m_state.outPoint < 0) {
        emit message(tr("Mark an In or Out point first."));
        return false;
    }
    const qint64 in = qMax<qint64>(0, m_state.inPoint);
    const qint64 end = m_state.outPoint >= 0 ? m_state.outPoint : m_state.duration();
    // What goes is copied first, as Premiere does (and Audacity's Split Cut
    // and Cut): the sequence with everything outside In..Out cleared.
    TimelineState range = m_state;
    range.lift(end, qint64(1) << 40, false);
    if (in > 0)
        range.lift(0, in, false);
    QVector<Clip> copied;
    for (const Clip &clip : std::as_const(range.clips))
        if (range.editable(clip.track) && clip.end() > in && clip.start < end) {
            copied.append(clip);
            copied.last().start -= in;
        }
    const bool done = edit(extract ? tr("Extract") : tr("Lift"), [&](TimelineState &state) { state.lift(in, end, extract); });
    if (done && !copied.isEmpty())
        m_clipboard = copied;
    return done;
}

bool Timeline::addTransition(qint64 frame, bool video, bool audio, const QString &type, qint64 frames, bool useSelection)
{
    const qint64 length = frames > 0 ? frames : qMax<qint64>(2, std::llround(m_state.fps()));
    QList<int> candidates;
    // Selected clips of the kind asked for (Apply Audio Transition leaves a
    // selected clip's picture alone); with none, the cut at the playhead.
    if (useSelection)
        for (const int id : std::as_const(m_selection))
            if (const Clip *clip = m_state.peek(id); clip && (clip->video ? video : audio))
                candidates.append(id);
    const bool picked = !candidates.isEmpty();
    if (!picked) {
        QList<int> tracks;
        for (const int track : targetedTracks())
            if (m_state.tracks[track].video ? video : audio)
                tracks.append(track);
        for (const int track : tracks) {
            int best = 0;
            qint64 bestDistance = std::numeric_limits<qint64>::max();
            for (const Clip &clip : std::as_const(m_state.clips)) {
                if (clip.track != track)
                    continue;
                const qint64 distance = qMin(std::abs(clip.start - frame), std::abs(clip.end() - frame));
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = clip.id;
                }
            }
            if (best)
                candidates.append(best);
        }
    }
    const bool done = edit(tr("Add Transition"), [&](TimelineState &state) {
        for (const int id : candidates) {
            const Clip *clip = state.find(id);
            if (!clip || (clip->video ? !video : !audio))
                continue;
            // Selected clips get one at every cut where they meet another
            // clip (Audacity's Crossfade Clips); a clip touching none gets
            // its end nearer the playhead, as an unselected pick does.
            const bool before = picked && state.adjacentBefore(*clip), after = picked && state.adjacentAfter(*clip);
            if (before)
                state.setTransition(id, true, length, type);
            if (after)
                state.setTransition(id, false, length, type);
            if (!before && !after)
                state.setTransition(id, std::abs(clip->start - frame) <= std::abs(clip->end() - frame), length, type);
        }
    });
    if (!done)
        emit message(tr("No edit to put a transition on. Select a clip or move the playhead to a cut."));
    return done;
}

bool Timeline::applyTransitionToClip(int id, qint64 frame, const QString &type, qint64 frames)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const bool head = std::abs(clip->start - frame) <= std::abs(clip->end() - frame);
    // Dropped on a transition already there, it replaces it, keeping its
    // duration (and its alignment, which belongs to the cut).
    const qint64 existing = head ? clip->transIn : clip->transOut;
    const qint64 length = existing > 0 ? existing : frames > 0 ? frames : qMax<qint64>(2, std::llround(m_state.fps()));
    if (!edit(tr("Apply %1").arg(effects::transitionName(type)),
              [&](TimelineState &state) { state.setTransition(id, head, length, type); }))
        return false;
    // Premiere's Insufficient Media warning: the clips run out of media
    // under the transition, so its ends hold frames.
    const QVariantMap handles = transitionHandles(id, head);
    const qint64 repeated = handles.value("outgoing").toMap().value("repeated").toLongLong()
                            + handles.value("incoming").toMap().value("repeated").toLongLong();
    if (repeated > 0)
        emit message(tr("Insufficient media: this transition repeats %n frame(s). Effect Controls shows where.", "", int(repeated)));
    return true;
}

QVariantMap Timeline::transitionHandles(int id, bool head) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    const qint64 frames = head ? clip->transIn : clip->transOut;
    const Clip *other = head ? m_state.adjacentBefore(*clip) : m_state.adjacentAfter(*clip);
    if (frames <= 0 || !other)
        return {};
    const Clip *outgoing = head ? other : clip, *incoming = head ? clip : other;
    // Frames before the cut play the incoming clip early; after it, the
    // outgoing clip late.
    const qint64 lead = ::transitionLead(*clip, head);
    auto side = [&](const Clip &c, qint64 needed, qint64 room) {
        const qint64 available = qMin(needed, room);
        return QVariantMap{{"name", c.name}, {"needed", needed}, {"available", available}, {"repeated", needed - available}};
    };
    return {{"frames", frames}, {"lead", lead},
            {"outgoing", side(*outgoing, frames - lead, m_state.roomAfter(*outgoing))},
            {"incoming", side(*incoming, lead, m_state.roomBefore(*incoming))}};
}

bool Timeline::setClipTransition(int id, bool head, qint64 frames, const QString &type)
{
    return edit(frames > 0 ? tr("Transition Duration") : tr("Clear Transition"),
                [&](TimelineState &state) { state.setTransition(id, head, frames, type); },
                frames > 0 ? QString("trans:%1:%2").arg(id).arg(head) : QString());
}

bool Timeline::setClipFades(const QVariantList &ids, bool head, qint64 frames, const QString &type)
{
    QList<int> list;
    for (const QVariant &v : ids)
        if (const Clip *clip = m_state.peek(v.toInt()))
            list.append(clip->id);
    if (list.isEmpty())
        return false;
    std::sort(list.begin(), list.end());
    QStringList key;
    for (const int id : list)
        key << QString::number(id);
    return edit(frames > 0 ? tr("Fade Selected Clips") : tr("Clear Fades"), [&](TimelineState &state) {
        for (const int id : list)
            state.setTransition(id, head, frames, frames > 0 ? type : QString());
    }, QString("fades:%1:%2").arg(head).arg(key.join(',')));
}

bool Timeline::setClipTransitionSetting(int id, bool head, const QString &key, const QVariant &value)
{
    const QVariant plain = value.canConvert<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    return edit(tr("Transition Settings"),
                [&](TimelineState &state) { state.setTransitionSetting(id, head, key, plain); },
                QString("transSetting:%1:%2:%3").arg(id).arg(head).arg(key));
}

bool Timeline::setClipTransitionCenter(int id, bool head, double x, double y)
{
    return edit(tr("Transition Center"), [&](TimelineState &state) {
        state.setTransitionSetting(id, head, "centerX", qBound(0.0, x, 100.0));
        state.setTransitionSetting(id, head, "centerY", qBound(0.0, y, 100.0));
    });
}

QVariantList Timeline::transitionSettings(const QString &type) const
{
    return transitions::settingsFor(type);
}

QVariantList Timeline::transitionCurve(const QString &type, double easeIn, double easeOut, int points) const
{
    const transitions::Info *info = transitions::find(type);
    const bool audio = info && !info->video;
    const bool eased = transitions::eases(type);
    points = qBound(1, points, 256);
    QVariantList curve;
    curve.reserve(points + 1);
    for (int i = 0; i <= points; ++i) {
        const double t = double(i) / points;
        curve.append(audio ? transitions::audioFadeGain(type, t, true) : eased ? transitions::easeCurve(easeIn, easeOut, t) : t);
    }
    return curve;
}

bool Timeline::transitionEases(const QString &type) const { return transitions::eases(type); }
double Timeline::transitionEaseDefault(const QString &type) const { return transitions::easeDefault(type); }

namespace {
// One transition preview frame as a PNG data URL, from `scene` (a copy),
// with `compositor` (whose decoders may stay open between calls). `typeChoice`
// / `alignment` preview a choice not made yet; empty / -1 use the clip's own.
QString renderTransitionPreview(Compositor *compositor, SequenceSet scene, int id, bool head, double at, const QString &typeChoice = {}, int alignment = -1)
{
    TimelineState &state = scene.sequences[scene.root];
    const Clip *clip = state.find(id);
    if (!clip || !clip->video)
        return {};
    const QString own = head ? clip->transInType : clip->transOutType;
    const QString type = typeChoice.isEmpty() ? own : typeChoice;
    // Another type's options aren't this one's: its defaults then.
    const QVariantMap settings = type == own ? (head ? clip->transInSettings : clip->transOutSettings) : QVariantMap();
    const QSize size(160, qMax(1, int(std::lround(160.0 * state.height / qMax(1, state.width)))));
    QImage from, to;
    if (compositor) {
        // The clips' own pictures: the transition made a two-sided one for
        // the moment, so the compositor hands both sides over separately.
        if (Clip *copy = state.find(id)) {
            (head ? copy->transInType : copy->transOutType) = "nonAdditive";
            if (alignment >= 0)
                (head ? copy->transInSettings : copy->transOutSettings)["alignment"] = alignment;
            const Clip *neighbor = head ? state.adjacentBefore(*copy) : state.adjacentAfter(*copy);
            if (Clip *other = neighbor ? state.find(neighbor->id) : nullptr)
                (head ? other->transOutType : other->transInType) = "nonAdditive";
            const qint64 length = qMax<qint64>(1, head ? copy->transIn : copy->transOut);
            const qint64 lead = neighbor ? ::transitionLead(*copy, head) : head ? 0 : length;
            const qint64 start = head ? copy->start - lead : copy->end() - lead;
            const qint64 frame = start + qBound<qint64>(0, std::llround(at * (length - 1)), length - 1);
            const FrameLayers layers = compositor->layers(scene, frame, double(size.width()) / qMax(1, state.width));
            for (const Layer &layer : layers.layers)
                if (layer.kind == Layer::Transition && layer.from && layer.to) {
                    from = Compositor::flatten(*layer.from, size);
                    to = Compositor::flatten(*layer.to, size);
                }
        }
    }
    if (from.isNull() || to.isNull()) {
        from = transitions::letterPicture("A", QColor(52, 96, 160), size);
        to = transitions::letterPicture("B", QColor(170, 70, 60), size);
    }
    const QImage image = transitions::preview(type, settings, at, from, to);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

// effectPreviewUrl's jobs, for the fxpreview provider's worker to render.
QMutex previewJobsMutex;
QHash<QString, std::function<QImage()>> previewJobs;
QStringList previewJobOrder;

// The worker behind requestTransitionPreview(): one thread, one compositor
// that keeps its decoders, and only the newest requests waiting (the last
// few distinct ones: Effect Controls asks for its A and B pictures at once).
struct PreviewRequest {
    SequenceSet scene;
    int id = 0;
    bool head = false;
    double at = 0;
};
struct PreviewWorker {
    QMutex mutex;
    bool running = false;
    QList<PreviewRequest> pending;
    std::unique_ptr<Compositor> compositor;
};
PreviewWorker &previewWorker()
{
    static PreviewWorker worker;
    return worker;
}
} // namespace

QString Timeline::transitionPreview(int id, bool head, double at, bool actual, const QString &typeChoice, int alignment) const
{
    // One compositor (its decoders open) serves every call.
    if (actual && !m_previewCompositor)
        m_previewCompositor = std::make_shared<Compositor>(RenderOptions{false});
    return renderTransitionPreview(actual ? m_previewCompositor.get() : nullptr, scene(), id, head, at, typeChoice, alignment);
}

QString Timeline::transitionPreviewUrl(int id, bool head, double at, bool actual, const QString &typeChoice, int alignment) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return {};
    const QString own = head ? clip->transInType : clip->transOutType;
    const QString type = typeChoice.isEmpty() ? own : typeChoice;
    const QVariantMap settings = type == own ? (head ? clip->transInSettings : clip->transOutSettings) : QVariantMap();
    const QSize size(160, qMax(1, int(std::lround(160.0 * m_state.height / qMax(1, m_state.width)))));
    // The scene set up for the moment here (cheap: shared copies); the
    // compose, the flattens and the transition run on the provider's
    // worker, not on the GUI thread per slider step, and the PNG/base64
    // round trip of a data URL is gone.
    SequenceSet set;
    qint64 frame = -1;
    if (actual) {
        set = scene();
        TimelineState &state = set.sequences[set.root];
        if (Clip *copy = state.find(id)) {
            (head ? copy->transInType : copy->transOutType) = "nonAdditive";
            if (alignment >= 0)
                (head ? copy->transInSettings : copy->transOutSettings)["alignment"] = alignment;
            const Clip *neighbor = head ? state.adjacentBefore(*copy) : state.adjacentAfter(*copy);
            if (Clip *other = neighbor ? state.find(neighbor->id) : nullptr)
                (head ? other->transOutType : other->transInType) = "nonAdditive";
            const qint64 length = qMax<qint64>(1, head ? copy->transIn : copy->transOut);
            const qint64 lead = neighbor ? ::transitionLead(*copy, head) : head ? 0 : length;
            const qint64 start = head ? copy->start - lead : copy->end() - lead;
            frame = start + qBound<qint64>(0, std::llround(at * (length - 1)), length - 1);
        }
    }
    const QString sides = QStringLiteral("%1|%2|%3|%4|%5|%6|%7").arg(m_revision).arg(m_active).arg(id).arg(head).arg(frame).arg(size.width()).arg(alignment);
    const QString token = QString::number(qHash(QStringLiteral("t|%1|%2|%3").arg(sides, type).arg(qRound(at * 1000))), 16);
    QMutexLocker lock(&previewJobsMutex);
    if (!previewJobs.contains(token)) {
        previewJobs.insert(token, [set, frame, size, sides, type, settings, at] {
            // The two sides kept per frame for the slider's next steps.
            static QMutex sidesMutex;
            static QHash<QString, std::pair<QImage, QImage>> kept;
            QImage from, to;
            if (frame >= 0) {
                {
                    QMutexLocker held(&sidesMutex);
                    if (const auto it = kept.constFind(sides); it != kept.constEnd()) {
                        from = it->first;
                        to = it->second;
                    }
                }
                if (from.isNull()) {
                    static thread_local std::unique_ptr<Compositor> compositor;
                    if (!compositor)
                        compositor = std::make_unique<Compositor>(RenderOptions{false});
                    const TimelineState *state = set.find(set.root);
                    const FrameLayers layers = compositor->layers(set, frame, double(size.width()) / qMax(1, state ? state->width : 1));
                    for (const Layer &layer : layers.layers)
                        if (layer.kind == Layer::Transition && layer.from && layer.to) {
                            from = Compositor::flatten(*layer.from, size);
                            to = Compositor::flatten(*layer.to, size);
                        }
                    QMutexLocker held(&sidesMutex);
                    if (kept.size() >= 64)
                        kept.clear();
                    kept.insert(sides, {from, to});
                }
            }
            if (from.isNull() || to.isNull()) {
                from = transitions::letterPicture("A", QColor(52, 96, 160), size);
                to = transitions::letterPicture("B", QColor(170, 70, 60), size);
            }
            return transitions::preview(type, settings, at, from, to);
        });
        previewJobOrder.append(token);
        while (previewJobOrder.size() > 48)
            previewJobs.remove(previewJobOrder.takeFirst());
    }
    return QStringLiteral("image://fxpreview/clip/") + token;
}

void Timeline::requestTransitionPreview(int id, bool head, double at)
{
    PreviewWorker &worker = previewWorker();
    {
        QMutexLocker lock(&worker.mutex);
        // A newer ask for the same picture replaces the older one; at most
        // four wait.
        for (int i = int(worker.pending.size()) - 1; i >= 0; --i)
            if (worker.pending[i].id == id && worker.pending[i].head == head
                && (std::abs(worker.pending[i].at - at) < 1e-9 || (at > 0 && at < 1 && worker.pending[i].at > 0 && worker.pending[i].at < 1)))
                worker.pending.removeAt(i);
        worker.pending.append({scene(), id, head, at});
        while (worker.pending.size() > 4)
            worker.pending.removeFirst();
        if (worker.running)
            return; // the running one picks these up when it's done
        worker.running = true;
    }
    QPointer<Timeline> self(this);
    QThread *thread = QThread::create([self, &worker] {
        for (;;) {
            PreviewRequest request;
            {
                QMutexLocker lock(&worker.mutex);
                if (worker.pending.isEmpty()) {
                    worker.running = false;
                    return;
                }
                request = worker.pending.takeFirst();
            }
            if (!worker.compositor)
                worker.compositor = std::make_unique<Compositor>(RenderOptions{false});
            const QString url = renderTransitionPreview(worker.compositor.get(), request.scene, request.id, request.head, request.at);
            const int id = request.id;
            const bool head = request.head;
            const double at = request.at;
            QMetaObject::invokeMethod(qApp, [self, id, head, at, url] {
                if (self)
                    emit self->transitionPreviewReady(id, head, at, url);
            }, Qt::QueuedConnection);
        }
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start(QThread::LowPriority);
}

QImage Timeline::builtInPreview(const QString &type, bool transition, double at, QSize size)
{
    at = qBound(0.0, at, 1.0);
    size = size.isValid() ? size.boundedTo(QSize(640, 360)) : QSize(192, 108);
    if (transition) {
        if (!transitions::find(type))
            return {};
        return transitions::preview(type, {}, at, transitions::letterPicture("A", QColor(52, 96, 160), size),
                                    transitions::letterPicture("B", QColor(170, 70, 60), size));
    }
    const EffectDef *def = effects::find(type);
    if (!def || !def->video)
        return {};
    // Color bars, two seconds long, for the animated ones, at four times
    // the size so lengths in pixels read as they would on a frame.
    TimelineState state = TimelineState::makeDefault();
    state.width = size.width() * 4;
    state.height = size.height() * 4;
    const QList<int> ids = state.placeSynthetic("hdBars", 0, 0, -1, 60);
    if (ids.isEmpty() || !state.addEffect(ids.first(), type))
        return {};
    Compositor compositor(RenderOptions{false});
    return Compositor::flatten(compositor.layers(state, qRound(at * 59), 0.25), size);
}

QImage Timeline::clipEffectPreview(SequenceSet set, const QString &type, bool transition, int clipId, qint64 frame, double at, QSize size)
{
    TimelineState &state = set.sequences[set.root];
    const Clip *source = state.find(clipId);
    if (!source || !source->video)
        return {};
    frame = qBound(source->start, frame, source->end() - 1);
    Compositor compositor(RenderOptions{false});
    if (transition) {
        if (!transitions::find(type))
            return {};
        const QImage from = Compositor::flatten(compositor.layers(set, frame, double(size.width()) / qMax(1, state.width)), size);
        return transitions::preview(type, {}, at, from, transitions::letterPicture("B", QColor(170, 70, 60), size));
    }
    const EffectDef *def = effects::find(type);
    if (!def || !def->video || !state.addEffect(clipId, type))
        return {};
    return Compositor::flatten(compositor.layers(set, frame, double(size.width()) / qMax(1, state.width)), size);
}


QString Timeline::effectPreviewUrl(const QString &type, bool transition, int clipId, qint64 frame, double at) const
{
    const Clip *source = m_state.find(clipId);
    if (!source || !source->video)
        return {};
    at = qBound(0.0, at, 1.0);
    const qint64 shown = qBound(source->start, frame, source->end() - 1);
    // One job per (clip, frame, type, step, edit): the URL stays the same
    // while nothing changes, so the image cache keeps it.
    const QString token = QString::number(qHash(QStringLiteral("%1:%2:%3:%4@%5:%6:%7").arg(transition).arg(type).arg(qRound(at * 100))
                                                    .arg(clipId).arg(shown).arg(m_revision).arg(m_active)), 16);
    {
        QMutexLocker lock(&previewJobsMutex);
        if (!previewJobs.contains(token)) {
            previewJobs.insert(token, [set = scene(), type, transition, clipId, shown, at] {
                return clipEffectPreview(set, type, transition, clipId, shown, at, QSize(192, 108));
            });
            previewJobOrder.append(token);
            while (previewJobOrder.size() > 48)
                previewJobs.remove(previewJobOrder.takeFirst());
        }
    }
    return QStringLiteral("image://fxpreview/clip/") + token;
}

QImage Timeline::renderEffectPreviewJob(const QString &token)
{
    std::function<QImage()> job;
    {
        QMutexLocker lock(&previewJobsMutex);
        job = previewJobs.value(token);
    }
    return job ? job() : QImage();
}

QString Timeline::effectPreview(const QString &type, bool transition, int clipId, qint64 frame, double at) const
{
    const QSize size(192, 108);
    at = qBound(0.0, at, 1.0);
    // Built-in previews: a few frames per effect, so the hover animation
    // loops from memory; bounded to about 6 MB of data URLs.
    static QCache<QString, QString> cache(6 * 1024 * 1024);
    const Clip *source = clipId > 0 ? m_state.find(clipId) : nullptr;
    // On the clip itself, the preview is kept per (clip, frame, type, at)
    // while nothing has been edited (each hover frame rendered and encoded
    // again before).
    const QString key = source ? QString("%1:%2:%3:%4@%5:%6:%7").arg(transition).arg(type).arg(qRound(at * 100)).arg(clipId)
                                     .arg(qBound(source->start, frame, source->end() - 1)).arg(m_revision).arg(m_active)
                               : QString("%1:%2:%3").arg(transition).arg(type).arg(qRound(at * 100));
    if (const QString *hit = cache.object(key))
        return *hit;
    auto encode = [](const QImage &image) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
    };
    QImage image;
    if (!source || !source->video) {
        image = builtInPreview(type, transition, at, size);
        if (image.isNull())
            return {};
    } else {
        image = clipEffectPreview(scene(), type, transition, clipId, frame, at, size);
        if (image.isNull())
            return {};
    }
    const QString url = encode(image);
    cache.insert(key, new QString(url), int(url.size() * 2));
    return url;
}

qint64 Timeline::transitionLead(int id, bool head) const
{
    const Clip *clip = m_state.find(id);
    return clip ? ::transitionLead(*clip, head) : 0;
}

QVariantMap Timeline::transitionShortfall(int id, bool head) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {{"start", 0}, {"end", 0}};
    const Clip *outgoing = head ? m_state.adjacentBefore(*clip) : clip;
    const Clip *incoming = head ? clip : m_state.adjacentAfter(*clip);
    if (!outgoing || !incoming)
        return {{"start", 0}, {"end", 0}}; // a fade within the clip needs no handles
    const qint64 frames = qMin(head ? clip->transIn : clip->transOut, clip->duration);
    const qint64 lead = ::transitionLead(*clip, head);
    return {{"start", qMax<qint64>(0, lead - m_state.roomBefore(*incoming))},
            {"end", qMax<qint64>(0, frames - lead - m_state.roomAfter(*outgoing))}};
}

bool Timeline::removeTransitions()
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(tr("Remove Transitions"), [&](TimelineState &state) {
        for (const int id : ids) {
            state.setTransition(id, true, 0);
            state.setTransition(id, false, 0);
        }
    });
}

bool Timeline::setSpeed(const QVariantList &ids, double speed, bool reverse, bool ripple)
{
    const QList<int> list = expand(idList(ids));
    const bool done = edit(tr("Speed/Duration"), [&](TimelineState &state) { state.setSpeed(list, speed, reverse, ripple); });
    if (!done && !list.isEmpty())
        emit message(tr("The speed didn't change: titles have no speed, and a clip can't run past its media."));
    return done;
}

namespace {
int pitchIndex(const Clip &clip)
{
    for (int i = 0; i < clip.effects.size(); ++i)
        if (clip.effects[i].type == QLatin1String("pitch"))
            return i;
    return -1;
}
}

bool Timeline::setClipPitch(const QVariantList &ids, double semitones)
{
    semitones = std::clamp(semitones, -24.0, 24.0);
    QList<int> audio;
    for (const int id : expand(idList(ids)))
        if (const Clip *clip = m_state.peek(id); clip && !clip->video && clip->kind != QLatin1String("transition"))
            audio.append(id);
    if (audio.isEmpty())
        return false;
    // Nothing to change: no shift asked and none there, or the same one.
    if (std::all_of(audio.begin(), audio.end(), [&](int id) {
            const Clip *c = m_state.peek(id);
            const int i = pitchIndex(*c);
            return i < 0 ? std::abs(semitones) < 1e-9 : std::abs(c->effects[i].param(QStringLiteral("semitones"), 0) - semitones) < 1e-9;
        }))
        return false;
    return edit(tr("Pitch"), [&](TimelineState &state) {
        for (const int id : audio) {
            int index = pitchIndex(*state.find(id));
            if (std::abs(semitones) < 1e-9) {
                if (index >= 0)
                    state.removeEffect(id, index);
                continue;
            }
            if (index < 0) {
                state.addEffect(id, QStringLiteral("pitch"));
                index = pitchIndex(*state.find(id));
            }
            if (index >= 0)
                state.find(id)->effects[index].params[QStringLiteral("semitones")] = Param{semitones, {}};
        }
    });
}

double Timeline::clipPitch(const QVariantList &ids) const
{
    for (const int id : expand(idList(ids)))
        if (const Clip *clip = m_state.find(id); clip && !clip->video)
            if (const int i = pitchIndex(*clip); i >= 0)
                return clip->effects[i].param(QStringLiteral("semitones"), 0);
    return 0;
}

bool Timeline::setClipValue(const QVariantList &ids, const QString &key, const QVariant &value)
{
    QList<int> list = idList(ids);
    // Ignore Transcript is the clip's, video and audio alike: it goes to
    // the linked halves too, so it reads the same from either.
    if (key == "ignoreTranscript") {
        QSet<int> links;
        QSet<int> listed(list.begin(), list.end());
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.link != 0 && listed.contains(clip.id))
                links.insert(clip.link);
        for (const Clip &clip : std::as_const(m_state.clips))
            if (clip.link != 0 && links.contains(clip.link) && !listed.contains(clip.id)) {
                listed.insert(clip.id);
                list.append(clip.id);
            }
    }
    const QString label = key == "name" ? tr("Rename") : key == "label" ? tr("Label")
                        : key == "maintainPitch" ? tr("Maintain Audio Pitch")
                        : key == "stretchQuality" || key == "stretchMode" ? tr("Audio Stretching") : key == "soundType" ? tr("Audio Type") : key == "ignoreTranscript" ? tr("Ignore Transcript")
                        : key == "channels" ? tr("Audio Channels") : key == "interpolation" ? tr("Time Interpolation") : key == "fieldMode" || key == "reverseFields" || key == "fieldOptions" ? tr("Field Options")
                        : key == "fit" ? tr("Scale to Frame Size") : key == "holdAt" || key == "holdFilters" ? tr("Frame Hold Options")
                        : tr("Enable");
    return edit(label, [&](TimelineState &state) {
        for (const int id : list)
            state.setClipValue(id, key, value);
    });
}

bool Timeline::setLinked(bool linked)
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(linked ? tr("Link") : tr("Unlink"), [&](TimelineState &state) { state.link(ids, linked); });
}

bool Timeline::setTrackFlag(int track, const QString &flag, const QVariant &value)
{
    const bool continuous = flag == "volume" || flag == "pan" || flag == "surroundY" || flag == "center" || flag == "lfe";
    return edit(continuous ? tr("Track %1").arg(flag == "pan" ? tr("Pan") : tr("Volume")) : tr("Track Setting"),
                [&](TimelineState &state) { state.setTrackFlag(track, flag, value); },
                continuous ? QString("track:%1:%2").arg(track).arg(flag) : QString());
}

void Timeline::setTrackHeight(int track, int height)
{
    if (track < 0 || track >= m_state.tracks.size())
        return;
    height = height <= 0 ? 0 : std::clamp(height, 22, 400);
    if (m_state.tracks[track].height == height)
        return;
    m_state.tracks[track].height = height;
    if (const int index = entryIndex(m_active); index >= 0)
        m_sequences[index].state.tracks = m_state.tracks;
    emit tracksChanged();
    emit viewEdited();
}

QVariantList Timeline::trackEffects(int track, double frame) const
{
    QVariantList list;
    if (!m_state.bus(track))
        return list;
    const QVector<Effect> &fx = m_state.bus(track)->effects;
    for (int i = 0; i < fx.size(); ++i) {
        const EffectDef *def = effects::find(fx[i].type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params)
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", fx[i].param(p.key, frame)},
                                      {"automated", fx[i].params.value(p.key).animated()},
                                      {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max}, {"step", p.step},
                                      {"decimals", p.decimals}, {"suffix", p.suffix}, {"choices", p.choices},
                                      {"animatable", p.animatable}});
        QVariantList strings;
        for (const StringDef &s : def->strings)
            strings.append(QVariantMap{{"key", s.key}, {"label", s.label}, {"kind", s.kind}, {"defaultValue", s.defaultValue},
                                       {"value", fx[i].strings.value(s.key, s.defaultValue)}});
        list.append(QVariantMap{{"slot", i}, {"type", fx[i].type}, {"name", def->name}, {"enabled", fx[i].enabled},
                                {"params", params}, {"strings", strings}});
    }
    return list;
}

QVariantMap Timeline::effectChannels(int clipId, int track, int index) const
{
    // A 5.1 or Adaptive track keeps its channels only in a wider mix;
    // in a stereo one it is mixed (and its clips read) as stereo.
    const int mix = Compositor::mixChannels(m_state.settings);
    const auto busWidth = [&](const Track &t, int fallback) {
        if (t.kind == QLatin1String("mono"))
            return 1;
        if (mix > 2 && t.kind == QLatin1String("5.1"))
            return 6;
        if (mix > 2 && t.kind == QLatin1String("adaptive"))
            return t.routes.isEmpty() ? mix : int(t.routes.size());
        return fallback;
    };
    const Effect *effect = nullptr;
    int channels = 2;
    if (clipId > 0) {
        const Clip *clip = m_state.find(clipId);
        if (!clip || clip->video || index < 0 || index >= clip->effects.size())
            return {};
        effect = &clip->effects[index];
        channels = clip->layout();
        if (channels > 2 && clip->track >= 0 && clip->track < m_state.tracks.size()) {
            const int wide = busWidth(m_state.tracks[clip->track], 2);
            channels = wide > 2 ? wide : 2;
        }
    } else {
        const Track *bus = m_state.bus(track);
        if (!bus || index < 0 || index >= bus->effects.size())
            return {};
        effect = &bus->effects[index];
        channels = busWidth(*bus, track == TimelineState::kMasterBus ? mix : 2);
    }
    const audiorack::ChannelCounts counts = audiorack::channelCounts(*effect, channels);
    return {{"in", counts.in}, {"out", counts.out}};
}

namespace {
// Safe During Write ids name an insert by its slot ("fx:<slot>:<key>"):
// when slots shift (a removal, a move), the ids follow their effect, and
// an effect that's gone takes its ids with it. `map` gives a slot's new
// place, or -1 when it's gone.
void remapSafeSlots(QStringList &safe, const std::function<int(int)> &map)
{
    QStringList out;
    for (const QString &id : std::as_const(safe)) {
        const qsizetype colon = id.startsWith(QLatin1String("fx:")) ? id.indexOf(u':', 3) : -1;
        if (colon < 0) {
            out.append(id);
            continue;
        }
        const int to = map(id.mid(3, colon - 3).toInt());
        if (to >= 0)
            out.append(QStringLiteral("fx:%1:%2").arg(to).arg(id.mid(colon + 1)));
    }
    safe = out;
}
}

bool Timeline::setTrackEffect(int track, int slot, const QString &type)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || m_state.bus(track)->video || slot < 0 || slot >= TimelineState::kMaxTrackEffects)
        return false;
    if (!type.isEmpty()) {
        const EffectDef *def = effects::find(type);
        if (!def || def->video || def->intrinsic)
            return false;
    }
    return edit(type.isEmpty() ? tr("Remove Track Effect") : tr("Track Effect"), [&](TimelineState &state) {
        QVector<Effect> &fx = (*state.bus(track)).effects;
        QStringList &safe = (*state.bus(track)).safe;
        if (type.isEmpty()) {
            if (slot < fx.size()) {
                fx.removeAt(slot);
                remapSafeSlots(safe, [slot](int s) { return s == slot ? -1 : s > slot ? s - 1 : s; });
            }
        } else if (slot < fx.size()) {
            fx[slot] = effects::make(type);
            remapSafeSlots(safe, [slot](int s) { return s == slot ? -1 : s; }); // another effect there now
        } else {
            fx.append(effects::make(type));
        }
    });
}

bool Timeline::moveTrackEffect(int fromTrack, int fromSlot, int toTrack, int toSlot, bool copy)
{
    const Track *from = m_state.bus(fromTrack), *to = m_state.bus(toTrack);
    if (!from || !to || from->video || to->video || !to->frozen.isEmpty() || (!copy && !from->frozen.isEmpty()))
        return false;
    if (fromSlot < 0 || fromSlot >= from->effects.size() || toSlot < 0 || toSlot >= TimelineState::kMaxTrackEffects)
        return false;
    const bool same = fromTrack == toTrack;
    if ((copy || !same) && to->effects.size() >= TimelineState::kMaxTrackEffects)
        return false;
    if (same && !copy && qMin(toSlot, int(to->effects.size()) - 1) == fromSlot)
        return false;
    return edit(copy ? tr("Copy Track Effect") : tr("Move Track Effect"), [&](TimelineState &state) {
        const Effect effect = state.bus(fromTrack)->effects[fromSlot];
        // The moved effect's safe ids, to take along (a copy starts with none).
        QStringList moving;
        if (!copy)
            for (const QString &id : std::as_const(state.bus(fromTrack)->safe))
                if (id.startsWith(QStringLiteral("fx:%1:").arg(fromSlot)))
                    moving.append(id.mid(id.indexOf(u':', 3) + 1));
        if (!copy) {
            state.bus(fromTrack)->effects.removeAt(fromSlot);
            remapSafeSlots(state.bus(fromTrack)->safe, [fromSlot](int s) { return s == fromSlot ? -1 : s > fromSlot ? s - 1 : s; });
        }
        QVector<Effect> &target = state.bus(toTrack)->effects;
        const int at = qMin(toSlot, int(target.size()));
        target.insert(at, effect);
        QStringList &safe = state.bus(toTrack)->safe;
        remapSafeSlots(safe, [at](int s) { return s >= at ? s + 1 : s; });
        for (const QString &key : std::as_const(moving))
            safe.append(QStringLiteral("fx:%1:%2").arg(at).arg(key));
    });
}

QJsonArray Timeline::trackEffectsJson(int track) const
{
    QJsonArray list;
    if (const Track *bus = m_state.bus(track))
        for (const Effect &e : bus->effects)
            if (!e.type.isEmpty())
                list.append(effectToJson(e));
    return list;
}

QJsonArray Timeline::clipAudioEffectsJson(int id) const
{
    QJsonArray list;
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video)
        return list;
    for (Effect e : clip->effects) {
        const EffectDef *def = effects::find(e.type);
        if (!def || def->video || def->intrinsic)
            continue;
        for (Param &p : e.params)
            p.keys.clear();
        list.append(effectToJson(e));
    }
    return list;
}

bool Timeline::pasteTrackEffects(int track, const QJsonArray &list, bool replace)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || m_state.bus(track)->video)
        return false;
    QVector<Effect> chain;
    for (const QJsonValue &v : list) {
        Effect e = effectFromJson(v.toObject());
        const EffectDef *def = effects::find(e.type);
        if (!def || def->video || def->intrinsic)
            continue;
        for (Param &p : e.params)
            p.keys.clear();
        chain.append(e);
    }
    if (chain.isEmpty())
        return false;
    return edit(tr("Paste Track Effects"), [&](TimelineState &state) {
        QVector<Effect> &fx = (*state.bus(track)).effects;
        if (replace)
            fx.clear();
        for (const Effect &e : std::as_const(chain))
            if (fx.size() < TimelineState::kMaxTrackEffects)
                fx.append(e);
    });
}

bool Timeline::setTrackEffectEnabled(int track, int slot, bool enabled)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) { (*state.bus(track)).effects[slot].enabled = enabled; });
}

bool Timeline::setTrackEffectParam(int track, int slot, const QString &key, double value)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        if (const EffectDef *def = effects::find(e.type))
            for (const ParamDef &p : def->params)
                if (p.key == key)
                    e.params[key].value = qBound(p.min, value, p.max);
    }, QString("trackfx:%1:%2:%3").arg(track).arg(slot).arg(key));
}

bool Timeline::setTrackEffectParams(int track, int slot, const QVariantMap &values, const QString &undoText)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(undoText.isEmpty() ? tr("Track Effect") : undoText, [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        if (const EffectDef *def = effects::find(e.type)) {
            for (const ParamDef &p : def->params)
                if (values.contains(p.key)) {
                    Param &param = e.params[p.key];
                    param.keys.clear(); // a preset sets the value outright
                    param.value = qBound(p.min, values.value(p.key).toDouble(), p.max);
                }
            for (const StringDef &d : def->strings)
                if (values.contains(d.key))
                    e.strings[d.key] = values.value(d.key).toString();
        }
    });
}

bool Timeline::setTrackEffectString(int track, int slot, const QString &key, const QString &value)
{
    if (!m_state.bus(track) || !m_state.bus(track)->frozen.isEmpty() || slot < 0 || slot >= m_state.bus(track)->effects.size())
        return false;
    return edit(tr("Track Effect"), [&](TimelineState &state) { (*state.bus(track)).effects[slot].strings[key] = value; });
}

bool Timeline::setTrackAutomation(int track, const QString &mode)
{
    if (!QStringList{"off", "read", "latch", "touch", "write"}.contains(mode))
        return false;
    if (track == TimelineState::kMasterBus)
        return edit(tr("Automation Mode"), [&](TimelineState &state) { state.masterAutomation = mode; });
    if (!m_state.bus(track))
        return false;
    return edit(tr("Automation Mode"), [&](TimelineState &state) { (*state.bus(track)).automation = mode; });
}

bool Timeline::writeTrackAutomation(int track, const QString &key, double value, qint64 frame)
{
    if (track == TimelineState::kMasterBus) {
        // The Mix track: volume only.
        if (key != "volume")
            return false;
        return edit(tr("Write Automation"), [&](TimelineState &state) {
            if (!state.masterAuto.animated())
                state.masterAuto.value = state.masterVolume;
            const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
            writeThinned(state.masterAuto, double(frame), qBound(-96.0, value, 15.0), m_thinLinear, 0.05, minFrames);
        }, QString("automation:master:volume"));
    }
    if (!m_state.bus(track) || (key != "volume" && key != "pan"))
        return false;
    return edit(tr("Write Automation"), [&](TimelineState &state) {
        Track &t = *state.bus(track);
        Param &param = key == "volume" ? t.volumeAuto : t.panAuto;
        const double bounded = key == "volume" ? qBound(-96.0, value, 15.0) : qBound(-100.0, value, 100.0);
        if (!param.animated())
            param.value = key == "volume" ? t.volume : t.pan;
        const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
        writeThinned(param, double(frame), bounded, m_thinLinear, key == "volume" ? 0.05 : 0.25, minFrames);
    }, QString("automation:%1:%2").arg(track).arg(key));
}

void Timeline::writeThinned(Param &param, double frame, double value, bool linear, double tolerance, double minFrames)
{
    // Minimum time interval: a point too soon after the last one is left out
    // (one already at this frame is still updated).
    if (minFrames > 0)
        for (const Keyframe &key : param.keys)
            if (key.time < frame - 0.5 && frame - key.time < minFrames)
                return;
    param.setKey(frame, value);
    if (!linear)
        return;
    // Linear thinning: the point before this one goes when it lies on the
    // straight line from the one before it to this one, so a steady fader
    // move leaves two points, not one per tick.
    int at = -1;
    for (int i = 0; i < param.keys.size(); ++i)
        if (std::abs(param.keys[i].time - frame) < 0.5)
            at = i;
    if (at < 2)
        return;
    const Keyframe &a = param.keys[at - 2], &b = param.keys[at - 1], &c = param.keys[at];
    if (a.interpolation != 0 || b.interpolation != 0 || c.time - a.time <= 0)
        return;
    const double expected = a.value + (c.value - a.value) * (b.time - a.time) / (c.time - a.time);
    if (std::abs(expected - b.value) <= tolerance)
        param.keys.removeAt(at - 1);
}

QVariantList Timeline::masterAutomationKeys() const
{
    QVariantList list;
    for (const Keyframe &key : m_state.masterAuto.keys)
        list.append(QVariantMap{{"frame", key.time}, {"value", key.value}});
    return list;
}

bool Timeline::clearTrackAutomation(int track, qint64 frame)
{
    if (track == TimelineState::kMasterBus)
        return edit(tr("Clear Automation"), [&](TimelineState &state) { state.masterAuto = Param{}; });
    if (!m_state.bus(track))
        return false;
    return edit(tr("Clear Automation"), [&](TimelineState &state) {
        Track &t = *state.bus(track);
        t.volumeAuto = Param{};
        t.panAuto = Param{};
        // The insert effects' parameters keep where they are now.
        for (Effect &e : t.effects)
            for (Param &p : e.params)
                if (p.animated()) {
                    p.value = p.at(double(frame));
                    p.keys.clear();
                }
    });
}

bool Timeline::writeTrackEffectAutomation(int track, int slot, const QString &key, double value, qint64 frame)
{
    const Track *t = m_state.bus(track);
    if (!t || !t->frozen.isEmpty() || slot < 0 || slot >= t->effects.size())
        return false;
    const EffectDef *def = effects::find(t->effects[slot].type);
    const ParamDef *found = nullptr;
    if (def)
        for (const ParamDef &p : def->params)
            if (p.key == key)
                found = &p;
    if (!found || !found->animatable)
        return false;
    const ParamDef p = *found;
    return edit(tr("Write Automation"), [&](TimelineState &state) {
        Effect &e = (*state.bus(track)).effects[slot];
        // Whether it was stored, asked before operator[] stores it (after,
        // contains() was always true and a new param started at 0).
        const bool stored = e.params.contains(key);
        Param &param = e.params[key];
        if (!stored)
            param.value = p.defaultValue;
        const double minFrames = m_thinIntervalMs > 0 ? m_thinIntervalMs / 1000.0 * state.fps() : 0;
        const double tolerance = qMax(1e-6, (p.max - p.min) * 0.0005);
        // Menus step; everything else glides between points.
        writeThinned(param, double(frame), qBound(p.min, value, p.max), m_thinLinear && p.choices.isEmpty(), tolerance, minFrames);
        if (!p.choices.isEmpty())
            for (Keyframe &k : param.keys)
                k.interpolation = 1;
    }, QString("automation:%1:fx:%2:%3").arg(track).arg(slot).arg(key));
}

bool Timeline::trackSafe(int track, const QString &id) const
{
    if (track == TimelineState::kMasterBus)
        return id == "volume" && m_state.masterSafe;
    const Track *t = m_state.bus(track);
    return t && t->safe.contains(id);
}

bool Timeline::setTrackSafe(int track, const QString &id, bool on)
{
    if (trackSafe(track, id) == on)
        return false;
    if (track == TimelineState::kMasterBus) {
        if (id != "volume")
            return false;
        return edit(tr("Safe During Write"), [&](TimelineState &state) { state.masterSafe = on; });
    }
    if (!m_state.bus(track) || id.isEmpty())
        return false;
    return edit(tr("Safe During Write"), [&](TimelineState &state) {
        QStringList &safe = (*state.bus(track)).safe;
        if (on)
            safe.append(id);
        else
            safe.removeAll(id);
    });
}

static bool effectsAutomated(const Track &t)
{
    for (const Effect &e : t.effects)
        for (const Param &p : e.params)
            if (p.animated())
                return true;
    return false;
}

QVariantList Timeline::trackValues(qint64 frame) const
{
    // The mixer asks on every playhead move: with nothing automated the
    // values don't depend on the frame, so the list stands until the
    // tracks change.
    if (m_trackValues.valid && !m_trackValues.automated && m_trackValues.tracks.isSharedWith(m_state.tracks)
        && m_trackValues.submixes.isSharedWith(m_state.submixes))
        return m_trackValues.list;
    QVariantList list;
    bool automated = false;
    for (int i = 0; i < m_state.tracks.size(); ++i) {
        const Track &t = m_state.tracks[i];
        const bool moving = t.volumeAuto.animated() || t.panAuto.animated() || effectsAutomated(t);
        automated |= moving;
        list.append(QVariantMap{{"index", i}, {"volume", t.volumeAt(double(frame))}, {"pan", t.panAt(double(frame))},
                                {"automated", moving}});
    }
    for (int i = 0; i < m_state.submixes.size(); ++i) {
        const Track &t = m_state.submixes[i];
        const bool moving = t.volumeAuto.animated() || t.panAuto.animated() || effectsAutomated(t);
        automated |= moving;
        list.append(QVariantMap{{"index", TimelineState::kSubmixBase + i}, {"volume", t.volumeAt(double(frame))},
                                {"pan", t.panAt(double(frame))}, {"automated", moving}});
    }
    m_trackValues = {m_state.tracks, m_state.submixes, list, automated, true};
    return list;
}

QVariantList Timeline::submixes() const
{
    QVariantList list;
    for (int i = 0; i < m_state.submixes.size(); ++i) {
        const Track &t = m_state.submixes[i];
        QStringList names;
        QVariantList on;
        for (const Effect &e : t.effects) {
            names.append(effects::find(e.type) ? effects::find(e.type)->name : e.type);
            on.append(e.enabled);
        }
        list.append(QVariantMap{{"index", TimelineState::kSubmixBase + i}, {"submix", i},
                                {"name", t.name.isEmpty() ? tr("Submix %1").arg(i + 1) : t.name},
                                {"label", QString("S%1").arg(i + 1)}, {"muted", t.muted}, {"solo", t.solo}, {"kind", t.kind},
                                {"surroundY", t.surroundY}, {"center", t.center}, {"lfe", t.lfe},
                                {"volume", t.volume}, {"pan", t.pan}, {"automation", t.automation}, {"safe", t.safe},
                                {"effectCount", int(t.effects.size())}, {"effectNames", names}, {"effectsOn", on},
                                {"fxLatencyMs", chainLatencyMs(t.effects, m_state.sampleRate())}});
    }
    return list;
}

int Timeline::addSubmix()
{
    int index = -1;
    edit(tr("Add Submix Track"), [&](TimelineState &state) {
        Track submix;
        submix.video = false;
        state.submixes.append(submix);
        index = state.submixes.size() - 1;
    });
    emit tracksChanged();
    return index;
}

bool Timeline::removeSubmix(int index)
{
    if (index < 0 || index >= m_state.submixes.size())
        return false;
    const bool done = edit(tr("Delete Submix Track"), [&](TimelineState &state) {
        state.submixes.removeAt(index);
        // What fed it goes to the Mix; later submixes move down one.
        for (Track &t : state.tracks) {
            t.output = t.output == index ? -1 : t.output > index ? t.output - 1 : t.output;
            for (Send &send : t.sends)
                send.target = send.target == index ? -1 : send.target > index ? send.target - 1 : send.target;
        }
    });
    emit tracksChanged();
    return done;
}

QVariantMap Timeline::editPointAt(qint64 frame, int track) const
{
    if (track < 0)
        track = m_videoTarget;
    if (!m_state.validTrack(track))
        return {};
    // The track's nearest cut through the span index (two passes over every
    // clip per trim key before).
    qint64 best = -1;
    int outgoing = 0, incoming = 0;
    if (!m_state.nearestTrackEdge(track, frame, &best, &outgoing, &incoming))
        return {};
    return {{"frame", best}, {"outgoing", outgoing}, {"incoming", incoming}, {"track", track}};
}

bool Timeline::trimEdit(int outgoing, int incoming, const QString &mode, qint64 delta)
{
    if (delta == 0)
        return false;
    if (mode == "roll") {
        if (outgoing)
            return rollEdit(outgoing, false, delta);
        return incoming ? rollEdit(incoming, true, delta) : false;
    }
    if (mode == "out" && outgoing)
        return trimClip(outgoing, false, delta, true);
    if (mode == "in" && incoming)
        return trimClip(incoming, true, delta, true);
    return false;
}

bool Timeline::canTrimEdit(int outgoing, int incoming, const QString &mode, qint64 delta) const
{
    if (delta == 0 || m_readOnly)
        return false;
    TimelineState next = m_state;
    if (mode == "roll" && (outgoing || incoming)) {
        next.roll(outgoing ? outgoing : incoming, !outgoing, delta);
    } else if ((mode == "out" && outgoing) || (mode == "in" && incoming)) {
        const int id = mode == "out" ? outgoing : incoming;
        const int link = next.find(id) ? next.find(id)->link : 0;
        if (!m_linkedSelection && next.find(id))
            next.find(id)->link = 0;
        next.trim(id, mode == "in", delta, true);
        if (!m_linkedSelection && next.find(id))
            next.find(id)->link = link;
    } else {
        return false;
    }
    return !(next == m_state);
}

bool Timeline::setTrackSend(int track, int slot, int target, double level, bool preFader)
{
    if (track < 0 || track >= m_state.tracks.size() || m_state.tracks[track].video || slot < 0 || slot >= 5)
        return false;
    return edit(tr("Track Send"), [&](TimelineState &state) {
        QVector<Send> &sends = state.tracks[track].sends;
        while (sends.size() <= slot)
            sends.append(Send{});
        sends[slot] = Send{target >= 0 && target < state.submixes.size() ? target : -1, qBound(-96.0, level, 15.0), preFader};
        while (!sends.isEmpty() && sends.last().target < 0)
            sends.removeLast();
    }, QString("send:%1:%2").arg(track).arg(slot));
}

QVariantList Timeline::trackSends(int track) const
{
    QVariantList list;
    if (track < 0 || track >= m_state.tracks.size())
        return list;
    for (const Send &send : m_state.tracks[track].sends)
        list.append(QVariantMap{{"target", send.target}, {"level", send.level}, {"pre", send.preFader}});
    return list;
}

namespace {

// RBJ biquad for K-weighting (high shelf +4 dB at 1.5 kHz, high-pass 38 Hz).
struct Kfilter {
    double b0, b1, b2, a1, a2, z1[2] = {0, 0}, z2[2] = {0, 0};
    double run(double x, int c)
    {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
};
Kfilter shelf(double rate)
{
    const double A = std::pow(10.0, 4.0 / 40), w = 2 * M_PI * 1500 / rate, cw = std::cos(w), sw = std::sin(w);
    const double alpha = sw / 2 * std::sqrt(2.0), sa = 2 * std::sqrt(A) * alpha;
    const double a0 = (A + 1) - (A - 1) * cw + sa;
    return {A * ((A + 1) + (A - 1) * cw + sa) / a0, -2 * A * ((A - 1) + (A + 1) * cw) / a0,
            A * ((A + 1) + (A - 1) * cw - sa) / a0, 2 * ((A - 1) - (A + 1) * cw) / a0, ((A + 1) - (A - 1) * cw - sa) / a0};
}
Kfilter highpass(double rate)
{
    const double w = 2 * M_PI * 38 / rate, cw = std::cos(w), alpha = std::sin(w) / (2 * 0.5);
    const double a0 = 1 + alpha;
    return {(1 + cw) / 2 / a0, -(1 + cw) / a0, (1 + cw) / 2 / a0, -2 * cw / a0, (1 - alpha) / a0};
}

// A clip's sound alone, ready to measure: what soloLoudnessScene() builds.
struct LoudnessJob {
    SequenceSet set;
    qint64 from = 0, to = 0;
    int rate = 48000;
};

// Integrated loudness of the job's root sequence between its samples, from
// copies only, so it runs on any thread.
double gatedLoudness(const LoudnessJob &job)
{
    Compositor compositor;
    const int rate = job.rate;
    const int block = rate * 4 / 10;
    std::vector<float> buffer(size_t(block) * 2);
    Kfilter k1 = shelf(rate), k2 = highpass(rate);
    QVector<double> blocks;
    for (qint64 at = job.from; at + block <= job.to; at += block) {
        compositor.mixAudio(job.set, at, block, buffer.data());
        double sum = 0;
        for (int i = 0; i < block; ++i)
            for (int ch = 0; ch < 2; ++ch) {
                const double y = k2.run(k1.run(buffer[size_t(i) * 2 + ch], ch), ch);
                sum += y * y;
            }
        blocks.append(sum / block);
    }
    auto loudness = [](double meanSquare) { return -0.691 + 10 * std::log10(std::max(meanSquare, 1e-12)); };
    // Gates: absolute at -70 LUFS, then relative 10 LU under the result.
    double total = 0;
    int counted = 0;
    for (double b : blocks)
        if (loudness(b) > -70) { total += b; ++counted; }
    if (!counted)
        return -70;
    const double relative = loudness(total / counted) - 10;
    double gated = 0;
    int kept = 0;
    for (double b : blocks)
        if (loudness(b) > -70 && loudness(b) > relative) { gated += b; ++kept; }
    return kept ? loudness(gated / kept) : loudness(total / counted);
}

}

// The clip alone, at unity: its effects count, its volume and the track's
// don't, since those are what matching will set. False for a video clip or
// one that isn't there.
static bool soloLoudnessScene(const SequenceSet &scene, const TimelineState &state, int id, LoudnessJob *job)
{
    const Clip *clip = state.find(id);
    if (!clip || clip->video)
        return false;
    job->set = scene;
    TimelineState alone = state;
    alone.clips = {*clip};
    Clip &c = alone.clips.first();
    if (Effect *volume = c.effect("volume"))
        volume->params["level"] = Param{0, {}};
    for (Track &t : alone.tracks) {
        t.volume = 0;
        t.automation = "off";
        t.muted = false;
        t.solo = false;
        t.effects.clear();
        t.output = -1;
        t.sends.clear();
    }
    alone.masterVolume = 0;
    job->rate = alone.sampleRate();
    job->from = alone.framesToSamples(clip->start);
    job->to = alone.framesToSamples(clip->end());
    job->set.sequences.insert(job->set.root, alone);
    return true;
}

double Timeline::measureLoudness(int id)
{
    LoudnessJob job;
    return soloLoudnessScene(scene(), m_state, id, &job) ? gatedLoudness(job) : -70;
}

void Timeline::measureLoudnessLater(int id)
{
    const int request = ++m_loudnessRequest;
    LoudnessJob job;
    if (!soloLoudnessScene(scene(), m_state, id, &job)) {
        emit loudnessMeasured(id, -70);
        return;
    }
    QPointer<Timeline> self(this);
    // The latest request is read on the worker through a shared counter (a
    // QPointer isn't safe off its thread: the timeline may go meanwhile).
    m_loudnessLatest->store(request);
    backgroundPool()->start([self, latest = m_loudnessLatest, request, id, job = std::move(job)] {
        becomeBackgroundThread();
        if (latest->load() != request)
            return;
        const double lufs = gatedLoudness(job);
        QMetaObject::invokeMethod(qApp, [self, request, id, lufs] {
            if (self && self->m_loudnessRequest == request)
                emit self->loudnessMeasured(id, lufs);
        }, Qt::QueuedConnection);
    });
}

namespace {
// What a noise print or hum capture heard: the profile text, or the hum's
// base (0 = 50 Hz, 1 = 60 Hz) and harmonics; `error` when nothing usable.
struct NoiseCapture {
    bool hum = false;
    int which = 0, harmonics = 1;
    QString profile, error;
    double seconds = 0;
};

NoiseCapture measureNoise(const SequenceSet &set, qint64 from, qint64 frames, int rate, bool hum)
{
    NoiseCapture out;
    out.hum = hum;
    std::vector<float> buffer(size_t(frames) * 2);
    Compositor compositor;
    const int block = 4096;
    for (qint64 at = 0; at < frames; at += block)
        compositor.mixAudio(set, from + at, int(std::min<qint64>(block, frames - at)), buffer.data() + at * 2);
    out.seconds = double(frames) / rate;
    if (hum) {
        // The hum's profile: 50 or 60 Hz by which family of harmonics
        // stands further above the spectrum beside it, then how many of
        // that family's harmonics stand at least 10 dB clear.
        const qint64 n = std::min<qint64>(frames, qint64(rate) * 20);
        auto power = [&](double hz) {
            const double k = 2 * std::cos(2 * M_PI * hz / rate);
            double s1 = 0, s2 = 0;
            for (qint64 i = 0; i < n; ++i) {
                const double w = 0.5 - 0.5 * std::cos(2 * M_PI * double(i) / double(n - 1));
                const double s0 = w * 0.5 * (buffer[size_t(i) * 2] + buffer[size_t(i) * 2 + 1]) + k * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            return std::max(1e-20, s1 * s1 + s2 * s2 - k * s1 * s2);
        };
        // How far harmonic h of base stands above the spectrum a quarter
        // of the base either side, in dB.
        auto clearance = [&](double base, int h) {
            const double at = power(base * h), side = 0.5 * (power(base * h - base / 4) + power(base * h + base / 4));
            return 10 * std::log10(at / side);
        };
        double score[2] = {0, 0};
        for (int b = 0; b < 2; ++b)
            for (int h = 1; h <= 4; ++h)
                score[b] += std::max(0.0, clearance(b ? 60.0 : 50.0, h));
        out.which = score[1] > score[0] ? 1 : 0;
        if (std::max(score[0], score[1]) < 10) {
            out.error = QCoreApplication::translate("Timeline", "No mains hum found in what was heard.");
            return out;
        }
        const double base = out.which ? 60.0 : 50.0;
        for (int h = 1; h <= 8; ++h)
            if (clearance(base, h) >= 10)
                out.harmonics = h;
        return out;
    }
    const std::vector<float> profile = noiseprofile::measure(buffer.data(), int(frames), rate);
    if (profile.empty())
        out.error = QStringLiteral(" "); // nothing to say, nothing captured
    else
        out.profile = noiseprofile::encode(profile, rate);
    return out;
}
}

// The clip alone, through the effects before this one, at unity; false when
// it can't be captured.
bool Timeline::noiseCaptureScene(int id, int index, SequenceSet *set, qint64 *from, qint64 *frames, int *rate, bool *hum) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->video || index < 0 || index >= clip->effects.size()
        || (clip->effects[index].type != "noiseReduction" && clip->effects[index].type != "dehummer"))
        return false;
    *hum = clip->effects[index].type == "dehummer";
    *set = scene();
    TimelineState alone = m_state;
    alone.clips = {*clip};
    Clip &c = alone.clips.first();
    for (int i = c.effects.size() - 1; i >= index; --i) {
        const EffectDef *def = effects::find(c.effects[i].type);
        if (def && def->intrinsic)
            continue;
        c.effects.remove(i);
    }
    if (Effect *volume = c.effect("volume"))
        volume->params["level"] = Param{0, {}};
    for (Track &t : alone.tracks) {
        t.volume = 0;
        t.automation = "off";
        t.muted = false;
        t.solo = false;
        t.effects.clear();
        t.output = -1;
        t.sends.clear();
    }
    alone.masterVolume = 0;
    set->sequences.insert(set->root, alone);
    qint64 fromFrame = clip->start, toFrame = clip->end();
    if (m_state.inPoint >= 0 && m_state.outPoint > m_state.inPoint) {
        const qint64 a = std::max(fromFrame, m_state.inPoint), b = std::min(toFrame, m_state.outPoint);
        if (b - a > 0) {
            fromFrame = a;
            toFrame = b;
        }
    }
    *rate = alone.sampleRate();
    *from = alone.framesToSamples(fromFrame);
    const qint64 to = alone.framesToSamples(toFrame);
    *frames = std::min<qint64>(to - *from, qint64(*rate) * 60); // a minute is plenty
    return *frames >= *rate / 10;
}

double Timeline::applyNoiseCapture(int id, int index, const NoiseCaptureResult &result)
{
    const NoiseCapture &capture = *static_cast<const NoiseCapture *>(result.data.get());
    if (!capture.error.isEmpty()) {
        if (!capture.error.trimmed().isEmpty())
            emit message(capture.error);
        return 0;
    }
    if (capture.hum) {
        if (!edit(tr("Learn Hum"), [&](TimelineState &state) {
                if (Clip *target = state.find(id); target && index < target->effects.size()) {
                    target->effects[index].params["frequency"] = Param{double(capture.which), {}};
                    target->effects[index].params["harmonics"] = Param{double(capture.harmonics), {}};
                }
            }))
            return 0;
        return capture.seconds;
    }
    if (!edit(tr("Get Noise Profile"), [&](TimelineState &state) {
            if (Clip *target = state.find(id); target && index < target->effects.size())
                target->effects[index].strings["profile"] = capture.profile;
        }))
        return 0;
    return capture.seconds;
}

double Timeline::captureNoiseProfile(int id, int index)
{
    SequenceSet set;
    qint64 from = 0, frames = 0;
    int rate = 0;
    bool hum = false;
    if (!noiseCaptureScene(id, index, &set, &from, &frames, &rate, &hum))
        return 0;
    return applyNoiseCapture(id, index, {std::make_shared<NoiseCapture>(measureNoise(set, from, frames, rate, hum))});
}

bool Timeline::captureNoiseProfileLater(int id, int index)
{
    SequenceSet set;
    qint64 from = 0, frames = 0;
    int rate = 0;
    bool hum = false;
    if (!noiseCaptureScene(id, index, &set, &from, &frames, &rate, &hum))
        return false;
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, id, index, set, from, frames, rate, hum] {
        NoiseCaptureResult result{std::make_shared<NoiseCapture>(measureNoise(set, from, frames, rate, hum))};
        QMetaObject::invokeMethod(qApp, [self, id, index, result] {
            if (self)
                emit self->noiseProfileCaptured(id, index, self->applyNoiseCapture(id, index, result));
        }, Qt::QueuedConnection);
    });
    return true;
}

namespace {
// Each clip's gated loudness, all of them measured side by side.
QHash<int, double> measureAll(const SequenceSet &scene, const TimelineState &state, const QList<int> &ids)
{
    QVector<QPair<int, LoudnessJob>> jobs;
    for (const int id : ids) {
        LoudnessJob job;
        if (soloLoudnessScene(scene, state, id, &job))
            jobs.append({id, std::move(job)});
    }
    const QList<double> measured = QtConcurrent::blockingMapped<QList<double>>(
        jobs, [](const QPair<int, LoudnessJob> &job) { return gatedLoudness(job.second); });
    QHash<int, double> out;
    for (int i = 0; i < jobs.size(); ++i)
        out.insert(jobs[i].first, measured[i]);
    return out;
}
}

int Timeline::matchLoudness(const QVariantList &ids, double target)
{
    // Measured on every core at once rather than one clip after another.
    const QHash<int, double> measured = measureAll(scene(), m_state, idList(ids));
    return applyLoudnessMatch(measured, target);
}

void Timeline::matchLoudnessLater(const QVariantList &ids, double target)
{
    // The measuring off the GUI thread; the one edit when it's done.
    QPointer<Timeline> self(this);
    const SequenceSet set = scene();
    const TimelineState state = m_state;
    const QList<int> list = idList(ids);
    backgroundPool()->start([self, set, state, list, target] {
        becomeBackgroundThread();
        const QHash<int, double> measured = measureAll(set, state, list);
        QMetaObject::invokeMethod(qApp, [self, measured, target] {
            if (self)
                emit self->loudnessMatched(self->applyLoudnessMatch(measured, target));
        }, Qt::QueuedConnection);
    });
}

int Timeline::applyLoudnessMatch(const QHash<int, double> &measured, double target)
{
    QHash<int, double> levels;
    for (auto it = measured.cbegin(); it != measured.cend(); ++it)
        if (it.value() > -69)
            levels.insert(it.key(), qBound(-96.0, target - it.value(), 15.0));
    if (levels.isEmpty()) {
        emit message(tr("Nothing to match: the clips are silent."));
        return 0;
    }
    int matched = 0;
    edit(tr("Match Loudness"), [&](TimelineState &state) {
        for (auto it = levels.begin(); it != levels.end(); ++it)
            if (Clip *clip = state.find(it.key()); clip && state.editable(clip->track))
                if (Effect *volume = clip->effect("volume")) {
                    ++matched;
                    Param &level = volume->params["level"];
                    // Keyframed volume keeps its shape, moved to the new level.
                    const double shift = it.value() - (level.animated() ? level.keys.first().value : level.value);
                    for (Keyframe &key : level.keys)
                        key.value = qBound(-96.0, key.value + shift, 15.0);
                    level.value = it.value();
                }
    });
    // Only what really changed (locked tracks and a read-only project don't).
    if (m_readOnly)
        matched = 0;
    emit message(tr("Matched %n clip(s) to %1 LUFS.", "", matched).arg(target, 0, 'f', 0));
    return matched;
}

struct RemixCut {
    double from = 0, to = 0, score = 0; // seconds into the media
};

QString Timeline::remixProblem(const Clip *clip, qint64 frames) const
{
    if (!clip || clip->video || clip->path.isEmpty() || frames <= 0 || frames == clip->duration)
        return QStringLiteral("-");
    if (std::abs(clip->speed - 1) > 1e-6 || clip->reverse)
        return tr("Remix works on clips at 100% speed.");
    const double fps = m_state.fps();
    // Room to grow: nothing on the track in the way.
    if (frames > clip->duration)
        for (const Clip &other : m_state.clips)
            if (other.track == clip->track && other.id != clip->id && other.start < clip->start + frames && other.end() > clip->end())
                return tr("There's no room on the track to make the music that long.");
    if (frames > clip->duration * 1.8 || clip->duration < 5 * fps || frames < 3 * fps)
        return tr("Remix needs at least five seconds of music and a target between 3 seconds and nearly twice its length.");
    return {};
}

bool Timeline::applyRemix(int id, qint64 frames, const QVector<RemixCut> &cuts)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || cuts.isEmpty())
        return false;
    const double fps = m_state.fps();
    const int track = clip->track;
    const qint64 fade = std::max<qint64>(2, std::llround(fps / 4));
    const qint64 sourceEnd = clip->in + clip->duration;
    // Each cut in frames: where the piece before ends in the source, and
    // where the next piece picks up.
    QVector<QPair<qint64, qint64>> joins;
    qint64 covered = 0, pos = clip->in;
    for (const RemixCut &cut : cuts) {
        const qint64 from = std::llround(cut.from * fps), to = std::llround(cut.to * fps);
        if (from <= pos || from >= sourceEnd || to < clip->in || to >= sourceEnd)
            return false;
        covered += from - pos;
        joins.append({from, to});
        pos = to;
    }
    // The last cut takes up any rounding so the result is exactly `frames`.
    covered += sourceEnd - pos;
    joins.last().second += covered - frames;
    if (joins.last().second < clip->in || joins.last().second >= sourceEnd)
        return false;
    // A locked track: split would refuse, and the fallback below would have
    // rewritten whatever neighbour starts at the cut.
    if (!m_state.editable(track))
        return false;
    bool whole = true;
    const bool done = edit(tr("Remix"), [&](TimelineState &state) {
        int current = id;
        qint64 at = state.find(id)->start;
        qint64 in = state.find(id)->in;
        for (int i = 0; i < joins.size(); ++i) {
            const qint64 cut = at + (joins[i].first - in);
            const QList<int> created = state.split({current}, cut);
            // Only the piece the split just made (any clip starting at the
            // cut was taken before, a neighbour when the split made none).
            Clip *right = nullptr;
            for (Clip &c : state.clips)
                if (c.track == track && c.start == cut && c.id != current && created.contains(c.id))
                    right = &c;
            if (!right) {
                whole = false;
                state = m_state; // nothing half done
                return;
            }
            right->in = joins[i].second;
            // To the end of the source; the next cut, if any, trims it.
            right->duration = sourceEnd - joins[i].second;
            // The seam, for checking by ear: a clip marker where it joins.
            Marker seam;
            seam.frame = qint64(std::llround(right->in));
            seam.name = tr("Remix");
            seam.comment = tr("Crossfade from %1; the sides match %2%").arg(m_state.displayTime(joins[i].first)).arg(std::lround(cuts[i].score * 100));
            seam.color = 3;
            right->markers.append(seam);
            state.setTransition(right->id, true, fade, "constantPower");
            current = right->id;
            at = right->start;
            in = right->in;
        }
    });
    return done && whole;
}

bool Timeline::remix(int id, qint64 frames, int segments, int variation)
{
    const Clip *clip = m_state.peek(id);
    const QString problem = remixProblem(clip, frames);
    if (!problem.isEmpty()) {
        if (problem != QLatin1String("-"))
            emit message(problem);
        return false;
    }
    const double fps = m_state.fps();
    const QVector<remix::Jump> jumps = remix::plan(clip->path, clip->in / fps, clip->duration / fps, frames / fps, {segments, variation});
    if (jumps.isEmpty()) {
        emit message(tr("Couldn't find a place to remix this music."));
        return false;
    }
    QVector<RemixCut> cuts;
    for (const remix::Jump &j : jumps)
        cuts.append({j.from, j.to, j.score});
    return applyRemix(id, frames, cuts);
}

void Timeline::remixAsync(int id, qint64 frames, int segments, int variation)
{
    const Clip *clip = m_state.peek(id);
    const QString problem = remixProblem(clip, frames);
    if (!problem.isEmpty()) {
        if (problem != QLatin1String("-"))
            emit message(problem);
        emit remixFinished(false, 0);
        return;
    }
    const quint64 generation = ++m_remixGeneration;
    m_remixBusy = true;
    const double fps = m_state.fps();
    const QString path = clip->path;
    const double in = clip->in / fps, duration = clip->duration / fps, target = frames / fps;
    const qint64 clipIn = clip->in, clipLength = clip->duration, clipStart = clip->start;
    const int clipTrack = clip->track, sequence = m_active;
    QPointer<Timeline> self(this);
    QThread *worker = QThread::create([self, generation, id, frames, path, in, duration, target, segments, variation, clipIn, clipLength, clipStart, clipTrack, sequence] {
        int variations = 0;
        const QVector<remix::Jump> jumps = remix::plan(path, in, duration, target, {segments, variation}, &variations);
        QVector<RemixCut> cuts;
        for (const remix::Jump &j : jumps)
            cuts.append({j.from, j.to, j.score});
        QMetaObject::invokeMethod(qApp, [self, generation, id, frames, cuts, variations, clipIn, clipLength, clipStart, clipTrack, path, sequence] {
            if (!self || generation != self->m_remixGeneration)
                return; // a newer remix replaced this one
            self->m_remixBusy = false;
            const Clip *now = self->m_state.find(id);
            // The same clip, where it was, cut from the same file, in the same
            // sequence: the cuts were planned for that.
            if (!now || now->in != clipIn || now->duration != clipLength || now->start != clipStart || now->track != clipTrack
                || now->path != path || self->m_active != sequence) {
                emit self->remixFinished(false, variations);
                return;
            }
            if (cuts.isEmpty())
                emit self->message(tr("Couldn't find a place to remix this music."));
            const bool ok = !cuts.isEmpty() && self->applyRemix(id, frames, cuts);
            emit self->remixFinished(ok, variations);
        });
    });
    QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->setPriority(QThread::LowPriority);
    worker->start();
}

// The stretches of `clip` louder than `thresholdDb`, in timeline frames.
static QVector<float> clipLevels(const Clip &clip, double fps, qint64 from, qint64 count);

// Where a clip is louder than the threshold, from the channel(s) it plays
// (the file's stereo mix before: a clip of the right channel alone was loud
// whenever the left mic spoke).
static QVector<QPair<qint64, qint64>> loudSpans(const Clip &clip, double fps, double thresholdDb)
{
    {
        AudioDecoder probe(clip.path, 48000);
        if (!probe.isOpen())
            return {{clip.start, clip.end()}};
    }
    const QVector<float> levels = clipLevels(clip, fps, clip.start, clip.duration);
    QVector<QPair<qint64, qint64>> spans;
    qint64 runStart = -1;
    for (qint64 f = clip.start; f <= clip.end(); ++f) {
        const bool loud = f < clip.end() && levels.value(int(f - clip.start), -120.0f) > thresholdDb;
        if (loud && runStart < 0)
            runStart = f;
        else if (!loud && runStart >= 0) {
            spans.append({runStart, f});
            runStart = -1;
        }
    }
    return spans;
}

// A clip's level (dBFS RMS) for each timeline frame from `from`, `count`
// of them, from the channel(s) it plays; -120 where it has no sound.
static QVector<float> clipLevels(const Clip &clip, double fps, qint64 from, qint64 count)
{
    QVector<float> levels(count, -120.0f);
    const int source = qMax(2, clip.sourceChannels);
    const bool pick = clip.channels >= Clip::PickChannel && clip.channels < Clip::PairChannel;
    const bool pair = clip.channels >= Clip::PairChannel;
    const bool raw = pick || pair;
    const int rawChannels = pick ? qMax(source, clip.channels - Clip::PickChannel + 1)
                          : pair ? qMax(source, (clip.channels - Clip::PairChannel) * 2 + 2) : 2;
    AudioDecoder decoder(clip.path, 48000, rawChannels, raw);
    if (!decoder.isOpen())
        return levels;
    const int out = decoder.outputChannels();
    const int perFrame = std::max(1, int(48000 / fps));
    std::vector<float> buffer(size_t(perFrame) * out);
    audiosync::BlockReader reader(decoder, out);
    for (qint64 i = 0; i < count; ++i) {
        const qint64 f = from + i;
        if (f < clip.start || f >= clip.end())
            continue;
        reader.read(std::llround(clip.sourceAt(double(f)) / fps * 48000), perFrame, buffer.data());
        double sum = 0;
        for (int n = 0; n < perFrame; ++n) {
            const float *x = buffer.data() + size_t(n) * out;
            double v;
            if (pick)
                v = x[clip.channels - Clip::PickChannel];
            else if (pair)
                v = 0.5 * (x[(clip.channels - Clip::PairChannel) * 2] + x[(clip.channels - Clip::PairChannel) * 2 + 1]);
            else if (clip.channels == 1)
                v = x[0];
            else if (clip.channels == 2)
                v = x[1];
            else
                v = 0.5 * (x[0] + x[1]);
            sum += v * v;
        }
        const double rms = std::sqrt(sum / perFrame);
        levels[i] = rms > 1e-6 ? float(20 * std::log10(rms)) : -120.0f;
    }
    return levels;
}

QVector<QPair<int, int>> Timeline::crosstalkSpans(const QVector<QVector<float>> &levelsDb, int index, double marginDb,
                                                  double floorDb, int minFrames, int fillFrames)
{
    if (index < 0 || index >= levelsDb.size())
        return {};
    const QVector<float> &mine = levelsDb[index];
    const int count = int(mine.size());
    std::vector<bool> dip(size_t(count), false);
    for (int f = 0; f < count; ++f) {
        float loudest = -1000;
        for (int o = 0; o < levelsDb.size(); ++o)
            if (o != index && f < levelsDb[o].size())
                loudest = std::max(loudest, levelsDb[o][f]);
        // Someone else is talking, and this mic hears them only as bleed.
        dip[size_t(f)] = loudest > floorDb && mine[f] < loudest - marginDb;
    }
    // Close short gaps (a breath in the other speaker's line), then drop
    // short runs (a word overlapping), so the dips hold steady.
    QVector<QPair<int, int>> runs;
    for (int f = 0; f < count;) {
        if (!dip[size_t(f)]) {
            ++f;
            continue;
        }
        int end = f;
        while (end < count && dip[size_t(end)])
            ++end;
        if (!runs.isEmpty() && f - runs.last().second < fillFrames)
            runs.last().second = end;
        else
            runs.append({f, end});
        f = end;
    }
    QVector<QPair<int, int>> kept;
    for (const auto &run : runs)
        if (run.second - run.first >= minFrames)
            kept.append(run);
    return kept;
}

int Timeline::separateCrosstalk(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames)
{
    return separateCrosstalkWith(ids, reduceDb, marginDb, fadeFrames, nullptr);
}

bool Timeline::separateCrosstalkLater(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames)
{
    QVector<Clip> mics;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.peek(id); clip && !clip->video && !clip->path.isEmpty() && m_state.editable(clip->track))
            mics.append(*clip);
    if (mics.size() < 2)
        return separateCrosstalkWith(ids, reduceDb, marginDb, fadeFrames, nullptr) > 0;
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    for (const Clip &clip : mics) {
        from = std::min(from, clip.start);
        to = std::max(to, clip.end());
    }
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, mics, from, to, fps = m_state.fps(), ids, reduceDb, marginDb, fadeFrames] {
        MeasuredLevels measured{from, to, {}};
        for (const Clip &clip : mics)
            measured.levels.append(clipLevels(clip, fps, from, to - from));
        QMetaObject::invokeMethod(qApp, [self, measured, ids, reduceDb, marginDb, fadeFrames] {
            if (self)
                emit self->levelEditDone(self->separateCrosstalkWith(ids, reduceDb, marginDb, fadeFrames, &measured));
        }, Qt::QueuedConnection);
    });
    return true;
}

int Timeline::separateCrosstalkWith(const QVariantList &ids, double reduceDb, double marginDb, int fadeFrames, const MeasuredLevels *measured)
{
    QVector<Clip> mics;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.peek(id); clip && !clip->video && !clip->path.isEmpty() && m_state.editable(clip->track))
            mics.append(*clip);
    // Only mics that share time with another can hear one another.
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    for (const Clip &clip : mics) {
        from = std::min(from, clip.start);
        to = std::max(to, clip.end());
    }
    bool overlap = false;
    for (int i = 0; i < mics.size(); ++i)
        for (int j = i + 1; j < mics.size(); ++j)
            overlap |= mics[i].start < mics[j].end() && mics[j].start < mics[i].end();
    if (mics.size() < 2 || !overlap) {
        emit message(tr("Select two or more audio clips recorded at the same time (one per mic) to separate their crosstalk."));
        return 0;
    }
    const double fps = m_state.fps();
    QVector<QVector<float>> levels;
    // Measured on a worker for these very clips and range (an edit since
    // may have moved them: then measured again here).
    if (measured && measured->from == from && measured->to == to && measured->levels.size() == mics.size())
        levels = measured->levels;
    else
        for (const Clip &clip : mics)
            levels.append(clipLevels(clip, fps, from, to - from));
    int changed = 0;
    edit(tr("Separate Crosstalk"), [&](TimelineState &state) {
        for (int i = 0; i < mics.size(); ++i) {
            Clip *clip = state.find(mics[i].id);
            Effect *volume = clip ? clip->effect("volume") : nullptr;
            if (!volume)
                continue;
            Param &level = volume->params["level"];
            // The level under the keys, as ducking keeps it: running it
            // again replaces the dips rather than adding to them.
            const double base = level.value;
            level.keys.clear();
            level.value = base;
            bool any = false;
            auto key = [&](double frame, double value) {
                if (frame < clip->start || frame > clip->end() - 1)
                    return;
                level.setKey(clip->sourceAt(frame), value, 0);
                any = true;
            };
            for (const auto &span : crosstalkSpans(levels, i, marginDb)) {
                const qint64 a = from + span.first, b = from + span.second;
                if (b <= clip->start || a >= clip->end())
                    continue;
                // Fades sit inside the span's ends, so the speaker's own
                // first and last syllables aren't dipped.
                if (a > clip->start)
                    key(std::max<double>(clip->start, a), base);
                key(std::min<double>(b - 1, std::max<double>(clip->start, a + fadeFrames)), base - reduceDb);
                key(std::max<double>(a, std::min<double>(clip->end() - 1, b - 1 - fadeFrames)), base - reduceDb);
                if (b < clip->end())
                    key(std::min<double>(clip->end() - 1, b - 1), base);
            }
            if (any)
                ++changed;
            else
                level.keys.clear();
        }
    });
    if (changed == 0)
        emit message(tr("No crosstalk found: no mic is clearly louder than another while they overlap."));
    return changed;
}

int Timeline::followEnvelope(const QVariantList &ids, double amountDb, bool invert, int releaseFrames)
{
    return followEnvelopeWith(ids, amountDb, invert, releaseFrames, nullptr);
}

bool Timeline::followEnvelopeLater(const QVariantList &ids, double amountDb, bool invert, int releaseFrames)
{
    const Clip *key = nullptr;
    qint64 from = std::numeric_limits<qint64>::max(), to = 0;
    int count = 0;
    for (const int id : idList(ids)) {
        const Clip *clip = m_state.peek(id);
        if (!clip || clip->video || clip->kind != "media")
            continue;
        ++count;
        from = std::min(from, clip->start);
        to = std::max(to, clip->end());
        if (!key || clip->track < key->track || (clip->track == key->track && clip->start < key->start))
            key = clip;
    }
    if (!key || count < 2)
        return followEnvelopeWith(ids, amountDb, invert, releaseFrames, nullptr) > 0;
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, copy = *key, from, to, fps = m_state.fps(), ids, amountDb, invert, releaseFrames] {
        MeasuredLevels measured{from, to, {clipLevels(copy, fps, from, to - from)}};
        QMetaObject::invokeMethod(qApp, [self, measured, ids, amountDb, invert, releaseFrames] {
            if (self)
                emit self->levelEditDone(self->followEnvelopeWith(ids, amountDb, invert, releaseFrames, &measured));
        }, Qt::QueuedConnection);
    });
    return true;
}

int Timeline::followEnvelopeWith(const QVariantList &ids, double amountDb, bool invert, int releaseFrames, const MeasuredLevels *measured)
{
    const Clip *key = nullptr;
    QList<int> targets;
    for (const int id : idList(ids)) {
        const Clip *clip = m_state.peek(id);
        if (!clip || clip->video || clip->kind != "media")
            continue;
        targets.append(id);
        if (!key || clip->track < key->track || (clip->track == key->track && clip->start < key->start))
            key = clip;
    }
    if (!key || targets.size() < 2) {
        emit message(tr("Select the clip to follow, on the top track, and the clips whose volume should follow it."));
        return 0;
    }
    targets.removeAll(key->id);
    qint64 from = key->start, to = key->end();
    for (const int id : std::as_const(targets)) {
        const Clip *clip = m_state.peek(id);
        from = std::min(from, clip->start);
        to = std::max(to, clip->end());
    }
    // The key's loudness, 0 at -60 dBFS or quieter up to 1 at its loudest,
    // following rises at once and falls over releaseFrames.
    const QVector<float> levels = measured && measured->from == from && measured->to == to && measured->levels.size() == 1
                                      ? measured->levels.first()
                                      : clipLevels(*key, m_state.fps(), from, to - from);
    const float loudest = levels.isEmpty() ? -120 : *std::max_element(levels.begin(), levels.end());
    if (loudest <= -60) {
        emit message(tr("The clip to follow is silent."));
        return 0;
    }
    std::vector<double> envelope(size_t(levels.size()));
    const double fall = 1.0 / std::max(1, releaseFrames);
    double held = 0;
    for (int i = 0; i < levels.size(); ++i) {
        const double v = std::clamp((levels[i] + 60.0) / (loudest + 60.0), 0.0, 1.0);
        held = v >= held ? v : std::max(v, held - fall);
        envelope[size_t(i)] = held;
    }
    amountDb = std::clamp(amountDb, 0.0, 96.0);
    int changed = 0;
    edit(invert ? tr("Volume Follows Clip") : tr("Duck Under Clip"), [&](TimelineState &state) {
        for (const int id : std::as_const(targets)) {
            Clip *clip = state.find(id);
            Effect *volume = clip && state.editable(clip->track) ? clip->effect("volume") : nullptr;
            if (!volume)
                continue;
            Param &level = volume->params["level"];
            // Following again replaces the keys rather than adding to them.
            const double base = level.value;
            level.keys.clear();
            level.value = base;
            double last = 1e9;
            for (qint64 f = clip->start; f < clip->end(); ++f) {
                const double e = envelope[size_t(f - from)];
                const double gain = std::clamp(base - amountDb * (invert ? 1 - e : e), -96.0, 15.0);
                // Keys only where the level moves, plus the last frame.
                if (std::abs(gain - last) >= 0.5 || f == clip->end() - 1) {
                    level.setKey(clip->sourceAt(double(f)), gain, 0);
                    last = gain;
                }
            }
            ++changed;
        }
    });
    return changed;
}

namespace {

// Where a clip is loud, as frame offsets from its start: measured once per
// (file, in, length, speed, threshold) and kept, so ducking drawn again on
// an edit reads it instead of decoding. At most a few thousand entries.
struct LoudCache {
    QMutex mutex;
    QHash<QString, QVector<QPair<qint64, qint64>>> spans;
};
LoudCache &loudCache()
{
    static LoudCache cache;
    return cache;
}
QString loudKey(const Clip &clip, double thresholdDb)
{
    // Direction and channels too: two clips cut from one dual-mono file (one
    // on L, one on R) or a reversed copy hear different sound.
    return QStringLiteral("%1|%2|%3|%4|%5|%6|%7").arg(clip.path).arg(clip.in).arg(clip.duration).arg(clip.speed).arg(thresholdDb, 0, 'f', 1)
        .arg(clip.reverse).arg(clip.channels);
}

struct DuckSettings {
    double reduce = 18;
    int fade = 0;
    QStringList against{"dialogue"};
    double sensitivity = -1;
    QString json() const
    {
        return QString::fromUtf8(QJsonDocument(QJsonObject{{"reduce", reduce}, {"fade", fade}, {"against", QJsonArray::fromStringList(against)},
                                                           {"sensitivity", sensitivity}}).toJson(QJsonDocument::Compact));
    }
    static DuckSettings parse(const QString &text)
    {
        const QJsonObject o = QJsonDocument::fromJson(text.toUtf8()).object();
        DuckSettings d;
        d.reduce = o.value("reduce").toDouble(18);
        d.fade = o.value("fade").toInt();
        d.against.clear();
        for (const QJsonValue &v : o.value("against").toArray())
            d.against.append(v.toString());
        d.sensitivity = o.value("sensitivity").toDouble(-1);
        return d;
    }
    double threshold() const { return -20 - std::clamp(sensitivity, 0.0, 10.0) * 4; }
};

// Where the clips to duck against play (or, with a sensitivity, are loud),
// merged across gaps shorter than two fades. With `measure` loudness not in
// the cache is decoded now; without, those clips go to `missing` and count
// as playing throughout until measured.
QVector<QPair<qint64, qint64>> duckSpans(const TimelineState &state, const QSet<int> &targets, const DuckSettings &d, bool measure,
                                         QVector<Clip> *missing)
{
    QVector<QPair<qint64, qint64>> talk;
    // Cached loudness is read under one lock for the whole pass (it was
    // taken per dialogue clip, on every edit).
    QMutexLocker cacheLock(&loudCache().mutex);
    for (const Clip &clip : state.clips) {
        if (clip.video || targets.contains(clip.id) || !d.against.contains(clip.soundType) || !clip.enabled
            || (clip.track >= 0 && clip.track < state.tracks.size() && state.tracks[clip.track].muted))
            continue;
        if (d.sensitivity < 0) {
            talk.append({clip.start, clip.end()});
            continue;
        }
        const QString key = loudKey(clip, d.threshold());
        QVector<QPair<qint64, qint64>> spans;
        bool found = false;
        if (auto it = loudCache().spans.constFind(key); it != loudCache().spans.constEnd()) {
            spans = *it;
            found = true;
        }
        if (!found && measure) {
            cacheLock.unlock(); // decoding takes a while: others may read meanwhile
            for (const auto &span : loudSpans(clip, state.fps(), d.threshold()))
                spans.append({span.first - clip.start, span.second - clip.start});
            cacheLock.relock();
            if (loudCache().spans.size() > 4096)
                loudCache().spans.clear();
            loudCache().spans.insert(key, spans);
            found = true;
        }
        if (!found) {
            if (missing)
                missing->append(clip);
            talk.append({clip.start, clip.end()});
            continue;
        }
        for (const auto &span : spans)
            talk.append({clip.start + span.first, clip.start + span.second});
    }
    std::sort(talk.begin(), talk.end());
    QVector<QPair<qint64, qint64>> merged;
    for (const auto &span : talk) {
        if (!merged.isEmpty() && span.first <= merged.last().second + d.fade * 2)
            merged.last().second = std::max(merged.last().second, span.second);
        else
            merged.append(span);
    }
    return merged;
}

// The dips on one clip's Volume level: its keys replaced by a dip of
// `reduce` dB over every span, faded over `fade` frames. False when no span
// touches it (its keys cleared).
bool duckClip(Clip *clip, const QVector<QPair<qint64, qint64>> &merged, double reduce, int fade)
{
    Effect *volume = clip->effect("volume");
    if (!volume)
        return false;
    Param &level = volume->params["level"];
    // The level under the keys: ducking keeps it there, so ducking
    // again replaces the dips rather than adding to them.
    const double base = level.value;
    level.keys.clear();
    level.value = base;
    bool any = false;
    auto key = [&](double frame, double value) {
        if (frame < clip->start || frame > clip->end() - 1)
            return;
        level.setKey(clip->sourceAt(frame), value, 0);
        any = true;
    };
    // Spans are in order: skip to the first that can touch the clip.
    auto it = std::lower_bound(merged.begin(), merged.end(), clip->start, [](const QPair<qint64, qint64> &span, qint64 at) { return span.second <= at; });
    for (; it != merged.end() && it->first < clip->end(); ++it) {
        const auto &span = *it;
        // A dip already under way where the clip starts, or still
        // down where it ends, has no fade on that side.
        if (span.first > clip->start)
            key(std::max<double>(clip->start, span.first - fade), base);
        key(std::max<double>(clip->start, span.first), base - reduce);
        key(std::min<double>(clip->end() - 1, span.second), base - reduce);
        if (span.second < clip->end() - 1)
            key(std::min<double>(clip->end() - 1, span.second + fade), base);
    }
    if (!any)
        level.keys.clear();
    return any;
}

const QString kAutoDuck = QStringLiteral("autoDuck");

}

int Timeline::duck(const QVariantList &ids, double reduceDb, int fadeFrames, const QStringList &against, double sensitivity, bool autoUpdate)
{
    const QList<int> targets = idList(ids);
    DuckSettings d;
    d.reduce = reduceDb;
    d.fade = fadeFrames;
    d.against = against;
    d.sensitivity = sensitivity;
    const QVector<QPair<qint64, qint64>> merged = duckSpans(m_state, QSet<int>(targets.cbegin(), targets.cend()), d, true, nullptr);
    if (merged.isEmpty()) {
        emit message(against == QStringList{"dialogue"} ? tr("Tag some clips as Dialogue first; ducking dips under them.")
                                                         : tr("Nothing to duck against: no clips of those types play."));
        return 0;
    }
    int ducked = 0;
    m_skipAutoDuck = true; // these keys are the new dips, not a hand edit
    edit(tr("Duck"), [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || clip->video || !state.editable(clip->track))
                continue;
            Effect *volume = clip->effect("volume");
            if (!volume)
                continue;
            if (autoUpdate)
                volume->strings.insert(kAutoDuck, d.json());
            else
                volume->strings.remove(kAutoDuck);
            if (duckClip(clip, merged, reduceDb, fadeFrames))
                ++ducked;
        }
    });
    m_skipAutoDuck = false;
    return ducked;
}

int Timeline::clearAutoDuck(const QVariantList &ids)
{
    const QList<int> targets = idList(ids);
    int cleared = 0;
    edit(tr("Clear Auto Ducking"), [&](TimelineState &state) {
        for (const int id : targets)
            if (Clip *clip = state.find(id))
                if (Effect *volume = clip->effect("volume"); volume && volume->strings.remove(kAutoDuck))
                    ++cleared;
    });
    return cleared;
}

bool Timeline::autoDucked(int id) const
{
    const Clip *clip = m_state.find(id);
    const Effect *volume = clip ? const_cast<Clip *>(clip)->effect("volume") : nullptr;
    return volume && volume->strings.contains(kAutoDuck);
}

bool Timeline::updateAutoDuck(TimelineState &next)
{
    // The ducked clips, grouped by their settings. Read-only: a sequence
    // with no ducking keeps its clip list shared (no copy per edit).
    QHash<QString, QList<int>> groups;
    for (const Clip &clip : std::as_const(next.clips)) {
        if (clip.video)
            continue;
        if (const Effect *volume = clip.effect("volume"))
            if (const auto it = volume->strings.constFind(kAutoDuck); it != volume->strings.constEnd())
                groups[it->toString()].append(clip.id);
    }
    m_hasAutoDuck = !groups.isEmpty();
    if (groups.isEmpty())
        return false;
    // Settings strings parsed once each (every edit parsed every group's).
    static QHash<QString, DuckSettings> parsed;
    for (auto group = groups.cbegin(); group != groups.cend(); ++group) {
        auto known = parsed.constFind(group.key());
        if (known == parsed.constEnd()) {
            if (parsed.size() > 256)
                parsed.clear();
            known = parsed.insert(group.key(), DuckSettings::parse(group.key()));
        }
        const DuckSettings d = *known;
        QVector<Clip> missing;
        const QVector<QPair<qint64, qint64>> merged = duckSpans(next, QSet<int>(group.value().cbegin(), group.value().cend()), d, false, &missing);
        for (const int id : group.value()) {
            Clip *clip = next.find(id);
            if (!clip || !next.editable(clip->track))
                continue;
            // Its keys edited by hand in this edit: the hand wins and the
            // clip stops auto-updating.
            const Clip *before = m_state.peek(id);
            Effect *volume = clip->effect("volume");
            const Effect *was = before ? before->effect("volume") : nullptr;
            if (was && was->strings.contains(kAutoDuck) && !(volume->params.value("level").keys == was->params.value("level").keys)) {
                volume->strings.remove(kAutoDuck);
                continue;
            }
            duckClip(clip, merged, d.reduce, d.fade);
        }
        if (!missing.isEmpty())
            measureForDuck(missing, d.threshold());
    }
    return true;
}

void Timeline::measureForDuck(const QVector<Clip> &clips, double thresholdDb)
{
    if (m_measuringDuck)
        return; // the next edit after this pass picks up what's left
    m_measuringDuck = true;
    const double fps = m_state.fps();
    QPointer<Timeline> self(this);
    // On the background pool (a thread of its own per pass before, which
    // also outlived the app at quit).
    const int sequence = m_active;
    backgroundPool()->start([self, clips, thresholdDb, fps, sequence] {
        becomeBackgroundThread();
        for (const Clip &clip : clips) {
            QVector<QPair<qint64, qint64>> spans;
            for (const auto &span : loudSpans(clip, fps, thresholdDb))
                spans.append({span.first - clip.start, span.second - clip.start});
            QMutexLocker lock(&loudCache().mutex);
            loudCache().spans.insert(loudKey(clip, thresholdDb), spans);
        }
        QMetaObject::invokeMethod(qApp, [self, sequence] {
            if (!self)
                return;
            self->m_measuringDuck = false;
            // Another sequence is open now: the one that was measured is
            // redrawn when it's shown again, not this one.
            if (self->m_active != sequence) {
                self->m_duckPending.insert(sequence);
                return;
            }
            // Draw the dips again now the loudness is known.
            self->m_forceDuck = true;
            self->edit(tr("Update Ducking"), [](TimelineState &) {}, QStringLiteral("autoDuck"));
        }, Qt::QueuedConnection);
    });
}

namespace {

// A loudness envelope at 100 per second over the first two minutes, for
// lining cameras up by sound (audiosync.cpp).
QVector<float> envelope(const QString &path, qint64 startUs)
{
    return audiosync::envelope(path, startUs);
}

// How far (in 1/100 s) `b` lags `a`, by cross-correlation within ±60 s.
int lagBetween(const QVector<float> &a, const QVector<float> &b)
{
    return audiosync::bestLag(a, b, -6000, 6000);
}

}

bool Timeline::multicamCameras(const QStringList &paths, QVector<MediaInfo> *cameras, QVector<qint64> *ins)
{
    if (!m_pool) { // a timeline without a media pool (headless, tests)
        emit message(tr("Multi-camera needs the project's media."));
        return false;
    }
    for (const QString &path : paths)
        if (const MediaInfo *info = m_pool->info(path); info && info->valid && info->hasVideo) {
            cameras->append(*info);
            ins->append(std::max<qint64>(0, m_pool->get(path).value("inUs").toLongLong()));
        }
    if (cameras->size() < 2) {
        emit message(tr("Pick two or more video clips for a multi-camera source sequence."));
        return false;
    }
    return true;
}

namespace {
// Where each camera starts (µs) so their sounds line up; any thread.
QVector<qint64> multicamStarts(const QVector<MediaInfo> &cameras, const QVector<qint64> &ins)
{
    QVector<qint64> starts(cameras.size(), 0);
    const QVector<float> reference = envelope(cameras[0].path, ins[0]);
    for (int i = 1; i < cameras.size(); ++i)
        if (cameras[i].hasAudio && cameras[0].hasAudio)
            starts[i] = -qint64(lagBetween(reference, envelope(cameras[i].path, ins[i]))) * 10'000;
    return starts;
}
}

int Timeline::createMulticam(const QStringList &paths, const QString &name, bool syncByAudio)
{
    QVector<MediaInfo> cameras;
    QVector<qint64> ins;
    if (!multicamCameras(paths, &cameras, &ins))
        return 0;
    return buildMulticam(cameras, ins, syncByAudio ? multicamStarts(cameras, ins) : QVector<qint64>(cameras.size(), 0), name);
}

bool Timeline::createMulticamLater(const QStringList &paths, const QString &name, bool syncByAudio)
{
    QVector<MediaInfo> cameras;
    QVector<qint64> ins;
    if (!multicamCameras(paths, &cameras, &ins)) {
        emit multicamReady(0);
        return false;
    }
    if (!syncByAudio) {
        emit multicamReady(buildMulticam(cameras, ins, QVector<qint64>(cameras.size(), 0), name));
        return true;
    }
    // Up to two minutes of each camera's sound decoded and compared: on a
    // worker, the sequence made when it's done.
    QPointer<Timeline> self(this);
    backgroundPool()->start([self, cameras, ins, name] {
        const QVector<qint64> starts = multicamStarts(cameras, ins);
        QMetaObject::invokeMethod(qApp, [self, cameras, ins, starts, name] {
            if (self)
                emit self->multicamReady(self->buildMulticam(cameras, ins, starts, name));
        }, Qt::QueuedConnection);
    });
    return true;
}

int Timeline::buildMulticam(const QVector<MediaInfo> &cameras, const QVector<qint64> &ins, const QVector<qint64> &starts, const QString &name)
{
    const qint64 earliest = *std::min_element(starts.begin(), starts.end());
    TimelineState state = TimelineState::makeDefault(int(cameras.size()), int(cameras.size()));
    state.setFormat(cameras[0].width, cameras[0].height, cameras[0].fpsNum, cameras[0].fpsDen);
    state.multicam = true;
    QVector<int> videoTracks, audioTracks;
    for (int t = 0; t < state.tracks.size(); ++t)
        (state.tracks[t].video ? videoTracks : audioTracks).append(t);
    for (int i = 0; i < cameras.size(); ++i) {
        const qint64 at = state.usToFrames(starts[i] - earliest);
        state.place(cameras[i], ins[i], -1, at, videoTracks[i], audioTracks[i], false);
        state.tracks[videoTracks[i]].name = QFileInfo(cameras[i].path).completeBaseName();
        // One camera's sound, as Premiere's default "Camera 1" audio.
        if (i > 0)
            state.tracks[audioTracks[i]].muted = true;
    }
    SequenceEntry entry;
    entry.id = m_nextSequence++;
    entry.name = name.trimmed().isEmpty() ? QFileInfo(cameras[0].path).completeBaseName() + tr(" Multicam") : name.trimmed();
    entry.state = state;
    QVector<SequenceEntry> next = library();
    next.append(entry);
    if (!editLibrary(tr("Create Multi-Camera Source Sequence"), next, m_active))
        return 0;
    return entry.id;
}

int Timeline::multicamClipAt(qint64 frame) const
{
    const Clip *best = nullptr;
    for (const Clip &clip : m_state.clips) {
        if (!clip.video || clip.kind != "sequence" || clip.angle < 0 || clip.start > frame || clip.end() <= frame)
            continue;
        const int index = entryIndex(clip.sequenceId);
        if (index < 0 || !m_sequences[index].state.multicam)
            continue;
        if (!best || clip.track == m_videoTarget || (best->track != m_videoTarget && clip.track > best->track))
            best = &clip;
    }
    return best ? best->id : 0;
}

QVariantList Timeline::multicamAngles(int id, qint64 frame) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "sequence")
        return list;
    const int index = entryIndex(clip->sequenceId);
    if (index < 0)
        return list;
    const TimelineState &inner = m_sequences[index].state;
    // Rounded to the nearest inner frame (two truncating conversions read
    // the frame before at matching NTSC rates).
    const qint64 innerFrame = qint64(std::llround(std::floor(clip->sourceAt(double(frame))) * inner.fps() / m_state.fps()));
    int angle = 0;
    for (int t = 0; t < inner.tracks.size(); ++t) {
        if (!inner.tracks[t].video)
            continue;
        QVariantMap entry{{"angle", angle}, {"name", inner.tracks[t].name.isEmpty() ? tr("Camera %1").arg(angle + 1) : inner.tracks[t].name},
                          {"path", QString()}, {"us", -1}};
        if (const Clip *camera = inner.clipAt(t, innerFrame); camera && camera->kind == "media") {
            entry["path"] = camera->path;
            entry["us"] = inner.framesToUs(qint64(camera->sourceAt(double(innerFrame))));
        }
        list.append(entry);
        ++angle;
    }
    return list;
}

bool Timeline::switchAngle(int id, qint64 frame, int angle)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || clip->kind != "sequence" || frame < clip->start || frame >= clip->end() || !m_state.editable(clip->track))
        return false;
    // An angle the source sequence has (one per video track), and a disabled
    // multicam (stored as -1 - angle) stays disabled.
    int cameras = 0;
    if (const int index = entryIndex(clip->sequenceId); index >= 0)
        for (const Track &t : m_sequences[index].state.tracks)
            cameras += t.video;
    const int chosen = std::clamp(angle, 0, std::max(0, cameras - 1));
    const int track = clip->track;
    return edit(tr("Switch Camera"), [&](TimelineState &state) {
        if (frame > state.find(id)->start)
            state.split({id}, frame);
        // The part that now starts at `frame` (or the whole clip) switches.
        for (Clip &c : state.clips)
            if (c.kind == "sequence" && c.track == track && c.start == frame)
                c.angle = c.angle < 0 ? -1 - chosen : chosen;
    });
}

bool Timeline::isMulticamClip(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "sequence")
        return false;
    const int index = entryIndex(clip->sequenceId);
    return index >= 0 && m_sequences[index].state.multicam;
}

bool Timeline::multicamEnabled(int id) const
{
    const Clip *clip = m_state.find(id);
    return isMulticamClip(id) && clip->angle >= 0;
}

bool Timeline::setMulticamEnabled(const QVariantList &ids, bool on)
{
    QList<int> list;
    for (const int id : expand(idList(ids)))
        if (isMulticamClip(id) && multicamEnabled(id) != on)
            list.append(id);
    if (list.isEmpty())
        return false;
    return edit(on ? tr("Enable Multi-Camera") : tr("Disable Multi-Camera"), [&](TimelineState &state) {
        for (const int id : list)
            if (Clip *clip = state.find(id))
                clip->angle = -1 - clip->angle;
    });
}

int Timeline::flattenMulticam(const QVariantList &ids)
{
    QList<int> list;
    for (const int id : expand(idList(ids)))
        if (isMulticamClip(id))
            list.append(id);
    if (list.isEmpty())
        return 0;
    int made = 0, skipped = 0;
    edit(tr("Flatten Multi-Camera"), [&](TimelineState &state) {
        QHash<int, int> newLinks; // the nest's link → the link its pieces share
        for (const int id : std::as_const(list)) {
            const Clip *found = state.find(id);
            if (!found)
                continue;
            const Clip nest = *found;
            // A reversed or time-remapped nest plays its inner frames in an
            // order pieces at one speed can't carry: left as it is (said
            // below), rather than flattened to the wrong frames.
            if (nest.reverse || nest.remap()) {
                ++skipped;
                continue;
            }
            const TimelineState &inner = m_sequences[entryIndex(nest.sequenceId)].state;
            // Inner frames per outer frame, for sequences at different rates.
            const double rate = inner.fps() / state.fps();
            // Video shows the angle's camera track; sound comes from the
            // inner audio tracks that play (camera 1's, unless changed).
            QVector<int> sources;
            int seen = 0;
            const int angle = nest.angle >= 0 ? nest.angle : -1 - nest.angle;
            for (int t = 0; t < inner.tracks.size(); ++t) {
                const Track &track = inner.tracks[t];
                if (nest.video && track.video && seen++ == angle)
                    sources.append(t);
                if (!nest.video && !track.video && !track.muted && sources.isEmpty())
                    sources.append(t);
            }
            const double from = nest.sourceAt(double(nest.start)) * rate;
            const double to = from + double(nest.duration) * nest.speed * rate;
            QVector<Clip> pieces;
            for (const Clip &c : inner.clips) {
                if (!sources.contains(c.track) || c.end() <= from || c.start >= to)
                    continue;
                const double a = qMax(double(c.start), from), b = qMin(double(c.end()), to);
                Clip piece = c;
                piece.track = nest.track;
                piece.start = nest.start + std::llround((a - from) / rate / nest.speed);
                piece.duration = qMax<qint64>(1, std::llround((b - a) / rate / nest.speed));
                piece.in = std::llround((double(c.in) + (a - c.start) * c.speed) / rate);
                piece.speed = c.speed * nest.speed;
                piece.label = nest.label;
                piece.group = nest.group;
                piece.transIn = a == double(c.start) ? c.transIn : 0;
                piece.transOut = b == double(c.end()) ? c.transOut : 0;
                // The camera clip keeps its own effects; the nest's are added
                // (its Motion/Opacity/Volume only where changed from their
                // defaults, replacing the piece's own of that kind).
                for (const Effect &e : nest.effects) {
                    const EffectDef *def = effects::find(e.type);
                    if (def && def->intrinsic) {
                        const Effect fresh = effects::make(e.type);
                        bool changed = e.enabled != fresh.enabled;
                        for (auto it = e.params.cbegin(); !changed && it != e.params.cend(); ++it)
                            changed = it->animated() || std::abs(it->value - fresh.params.value(it.key()).value) > 1e-9;
                        if (!changed)
                            continue;
                        bool replaced = false;
                        for (Effect &own : piece.effects)
                            if (own.type == e.type) {
                                own = e;
                                replaced = true;
                                break;
                            }
                        if (!replaced)
                            piece.effects.append(e);
                    } else {
                        piece.effects.append(e);
                    }
                }
                piece.markers.clear();
                pieces.append(piece);
            }
            state.clips.removeIf([&](const Clip &c) { return c.id == id; });
            for (Clip &piece : pieces) {
                piece.id = state.nextId++;
                piece.link = 0;
                if (nest.link) {
                    if (!newLinks.contains(nest.link))
                        newLinks.insert(nest.link, state.nextLink++);
                    piece.link = newLinks.value(nest.link);
                }
                state.clips.append(piece);
                ++made;
            }
        }
    });
    if (skipped)
        emit message(tr("%n reversed or time-remapped multi-camera clip(s) left as they are.", "", skipped));
    return made;
}

bool Timeline::breakoutToMono(int id, int channels)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || clip->video || (channels > 0 ? channels : clip->layout()) < 2)
        return false;
    // Stereo splits into left and right; 5.1 and multichannel media into a
    // clip per source channel. The first stays put, the rest go on the
    // audio tracks below that take mono and are free over the clip, with
    // tracks added when there aren't enough.
    const int count = channels > 0 ? channels : clip->layout();
    const bool stereo = count == 2;
    return edit(tr("Breakout to Mono"), [&](TimelineState &state) {
        const TimelineState before = state;
        Clip *original = state.find(id);
        if (!original || !state.editable(original->track))
            return; // a locked track's clip isn't rewritten
        const Clip base = *original;
        // A 5.1 or adaptive track won't hold the mono clips: they all move.
        int previous = state.kindAccepts(state.tracks[base.track].kind, 1) ? base.track : -1;
        QSet<int> used;
        auto nextTrack = [&]() {
            const QVector<int> order = state.displayOrder();
            bool seen = previous < 0;
            for (const int track : order) {
                if (track == previous) {
                    seen = true;
                    continue;
                }
                if (!seen || used.contains(track) || state.tracks[track].video || !state.editable(track)
                    || !state.kindAccepts(state.tracks[track].kind, 1))
                    continue;
                bool free = true;
                for (const Clip &other : state.clips)
                    if (other.track == track && other.id != id && other.start < base.end() && other.end() > base.start)
                        free = false;
                if (free)
                    return track;
            }
            // No track left to add (64 is the limit): none, and the
            // breakout is abandoned below rather than put on a wrong track.
            if (!state.addTrack(false))
                return -1;
            return int(state.tracks.size()) - 1;
        };
        for (int channel = 0; channel < count; ++channel) {
            Clip part = base;
            part.sourceChannels = count;
            part.channels = stereo ? channel + 1 : Clip::PickChannel + channel;
            part.name = base.name + (stereo ? (channel == 0 ? QStringLiteral(" (L)") : QStringLiteral(" (R)"))
                                            : QStringLiteral(" (%1)").arg(channel + 1));
            if (channel == 0 && previous >= 0) {
                *state.find(id) = part;
                used.insert(previous);
                continue;
            }
            const int track = nextTrack();
            if (track < 0) {
                state = before;
                return;
            }
            used.insert(track);
            previous = track;
            if (channel == 0) {
                part.track = track;
                *state.find(id) = part;
                continue;
            }
            part.id = state.nextId++;
            part.track = track;
            state.clips.append(part);
        }
    });
}

bool Timeline::breakoutToChannelMap(int id, int sourceChannels, const QVariantList &map)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || clip->video || map.isEmpty() || sourceChannels < 1)
        return false;
    return edit(tr("Apply Audio Channel Map"), [&](TimelineState &state) {
        if (!state.find(id) || !state.editable(state.find(id)->track))
            return;
        const Clip base = *state.find(id);
        QSet<int> used;
        auto trackFor = [&](int layout, int after) {
            const QVector<int> order = state.displayOrder();
            bool seen = after < 0;
            for (const int track : order) {
                if (track == after) { seen = true; continue; }
                if (!seen || used.contains(track) || state.tracks[track].video || !state.editable(track)
                    || !state.kindAccepts(state.tracks[track].kind, layout))
                    continue;
                bool free = true;
                for (const Clip &other : state.clips)
                    if (other.track == track && other.id != id && other.start < base.end() && other.end() > base.start)
                        free = false;
                if (free)
                    return track;
            }
            const int added = state.addTracks(false, 1, 999, layout == 1 ? QStringLiteral("mono") : QStringLiteral("standard"));
            return added >= 0 ? added : base.track;
        };
        int prevTrack = -1;
        bool firstUsed = false;
        const int linkGroup = base.link > 0 ? base.link : state.nextLink++;
        for (const QVariant &v : map) {
            const QVariantMap entry = v.toMap();
            const bool isStereo = entry.value("kind").toString() == QLatin1String("stereo");
            const int left = qBound(0, entry.value("left").toInt(), sourceChannels - 1);
            const int layout = isStereo ? 2 : 1;
            const int chMode = isStereo ? (Clip::PairChannel + left / 2) : (Clip::PickChannel + left);
            const int targetTrack = !firstUsed && state.kindAccepts(state.tracks[base.track].kind, layout)
                                        ? base.track : trackFor(layout, prevTrack);
            used.insert(targetTrack);
            prevTrack = targetTrack;
            if (!firstUsed) {
                firstUsed = true;
                Clip *first = state.find(id);
                first->track = targetTrack;
                first->channels = chMode;
                first->sourceChannels = sourceChannels;
                first->link = linkGroup;
            } else {
                Clip extra = base;
                extra.id = state.nextId++;
                extra.track = targetTrack;
                extra.channels = chMode;
                extra.sourceChannels = sourceChannels;
                extra.link = linkGroup;
                state.clips.append(extra);
            }
        }
    });
}

bool Timeline::breakoutToStereoPairs(int id, int channels)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || clip->video || channels < 3)
        return false;
    const int pairs = (channels + 1) / 2;
    return edit(tr("Breakout to Stereo Pairs"), [&](TimelineState &state) {
        const TimelineState before = state;
        if (!state.editable(state.find(id)->track))
            return; // a locked track's clip isn't rewritten
        const Clip base = *state.find(id);
        QSet<int> used;
        // Each pair after the first on the next audio track down that takes
        // its layout and is free over the clip; tracks are added as needed.
        auto trackFor = [&](int layout, int after) {
            const QVector<int> order = state.displayOrder();
            bool seen = after < 0;
            for (const int track : order) {
                if (track == after) {
                    seen = true;
                    continue;
                }
                if (!seen || used.contains(track) || state.tracks[track].video || !state.editable(track)
                    || !state.kindAccepts(state.tracks[track].kind, layout))
                    continue;
                bool free = true;
                for (const Clip &other : state.clips)
                    if (other.track == track && other.id != id && other.start < base.end() && other.end() > base.start)
                        free = false;
                if (free)
                    return track;
            }
            // No track left to add (64 is the limit): none, and the
            // breakout is abandoned below rather than put on a wrong track.
            if (!state.addTrack(false))
                return -1;
            return int(state.tracks.size()) - 1;
        };
        int previous = base.track;
        for (int pair = 0; pair < pairs; ++pair) {
            Clip part = base;
            part.sourceChannels = channels;
            const bool single = 2 * pair + 1 >= channels;
            part.channels = single ? Clip::PickChannel + 2 * pair : Clip::PairChannel + pair;
            part.name = base.name + (single ? QStringLiteral(" (%1)").arg(2 * pair + 1)
                                            : QStringLiteral(" (%1+%2)").arg(2 * pair + 1).arg(2 * pair + 2));
            if (pair == 0 && state.kindAccepts(state.tracks[base.track].kind, 2)) {
                *state.find(id) = part;
                used.insert(base.track);
                continue;
            }
            const int track = trackFor(single ? 1 : 2, previous);
            if (track < 0) {
                state = before;
                return;
            }
            used.insert(track);
            previous = track;
            part.track = track;
            if (pair == 0) {
                *state.find(id) = part;
                continue;
            }
            part.id = state.nextId++;
            state.clips.append(part);
        }
    });
}

QVariantList Timeline::audioEffectCatalog() const
{
    QVariantList list;
    for (const EffectDef &def : effects::catalog())
        if (!def.video && !def.intrinsic && !vst3::isMissing(def.type))
            list.append(QVariantMap{{"type", def.type}, {"name", def.name},
                                    {"category", def.category.mid(QStringLiteral("Audio Effects/").size())}});
    return list;
}

void Timeline::setTrackHeights(int kind, int height)
{
    // Every height set, then one announcement (one per track rebuilt the
    // track list and saved the view that many times).
    height = height <= 0 ? 0 : std::clamp(height, 22, 400);
    bool changed = false;
    for (int track = 0; track < m_state.tracks.size(); ++track)
        if ((kind == 2 || m_state.tracks.at(track).video == (kind == 0)) && m_state.tracks.at(track).height != height) {
            m_state.tracks[track].height = height;
            changed = true;
        }
    if (!changed)
        return;
    if (const int index = entryIndex(m_active); index >= 0)
        m_sequences[index].state.tracks = m_state.tracks;
    emit tracksChanged();
    emit viewEdited();
}

bool Timeline::setMasterVolume(double db)
{
    return edit(tr("Master Volume"), [&](TimelineState &state) { state.masterVolume = qBound(-96.0, db, 15.0); },
                "master");
}

bool Timeline::addTrack(bool video)
{
    return edit(video ? tr("Add Video Track") : tr("Add Audio Track"), [&](TimelineState &state) { state.addTrack(video); });
}

bool Timeline::removeTrack(int track)
{
    const bool done = edit(tr("Delete Track"), [&](TimelineState &state) { state.removeTrack(track); });
    if (!done)
        emit message(tr("Only an empty track can be deleted, and one of each kind stays."));
    return done;
}

bool Timeline::addTracks(int videoCount, int videoAfter, int audioCount, int audioAfter, int submixCount, const QString &audioKind,
                         int submixAfter, const QString &submixKind)
{
    const bool done = edit(tr("Add Tracks"), [&](TimelineState &state) {
        state.addTracks(true, qBound(0, videoCount, 64), videoAfter);
        state.addTracks(false, qBound(0, audioCount, 64), audioAfter, audioKind);
        const int count = std::min(qBound(0, submixCount, 16), 16 - int(state.submixes.size()));
        if (count <= 0)
            return;
        const int at = submixAfter < 0 ? int(state.submixes.size()) : std::min(submixAfter, int(state.submixes.size()));
        // Submixes after the new ones move up: outputs and sends follow them.
        const auto shift = [&](int &index) {
            if (index >= at)
                index += count;
        };
        for (Track &track : state.tracks) {
            shift(track.output);
            for (Send &send : track.sends)
                shift(send.target);
        }
        for (int i = 0; i < count; ++i) {
            Track submix;
            submix.video = false;
            submix.kind = submixKind == "mono" || submixKind == "5.1" || submixKind == "adaptive" ? submixKind : QString();
            state.submixes.insert(at + i, submix);
        }
    });
    if (done)
        fixTargets();
    return done;
}

bool Timeline::deleteTracks(const QVariantList &list)
{
    QList<int> doomed;
    for (const QVariant &v : list)
        doomed.append(v.toInt());
    return edit(tr("Delete Tracks"), [&](TimelineState &state) { state.deleteTracks(doomed); });
}

bool Timeline::deleteEmptyTracks()
{
    QList<int> empty;
    for (int t = 0; t < m_state.tracks.size(); ++t)
        if (m_state.clipsOnTrack(t).isEmpty())
            empty.append(t);
    const bool done = edit(tr("Delete Empty Tracks"), [&](TimelineState &state) { state.deleteTracks(empty); });
    if (!done)
        emit message(tr("There are no empty tracks to delete."));
    return done;
}

void Timeline::setTrackKeyframes(int track, const QString &mode)
{
    if (!m_state.validTrack(track))
        return;
    // "fx:type/key": one effect parameter on every clip of the track that
    // has it (Video Track Keyframes > Motion > Scale, as Premiere's).
    const QString value = mode == "track" || mode == "trackPan" || mode == "none" || mode == "timeRemap"
                                  || (mode.startsWith(QLatin1String("fx:")) && mode.indexOf('/') > 3)
                              ? mode.left(128)
                              : QString();
    if (m_state.tracks[track].keyframes == value)
        return;
    m_state.tracks[track].keyframes = value;
    if (const int index = entryIndex(m_active); index >= 0)
        m_sequences[index].state.tracks = m_state.tracks;
    // The bands on the track show something else now.
    for (int row = 0; row < m_state.clips.size(); ++row)
        if (m_state.clips[row].track == track)
            emit dataChanged(index(row), index(row), {BandRole});
    emit tracksChanged();
    emit viewEdited();
}

bool Timeline::setSyncLockAll(bool video, bool on)
{
    return edit(tr("Sync Lock"), [&](TimelineState &state) {
        for (Track &track : state.tracks)
            if (track.video == video)
                track.syncLock = on;
    });
}

bool Timeline::toggleTargetedFlag(bool video, const QString &flag)
{
    QList<int> tracks;
    for (const QVariant &v : targetedTracksVariant())
        if (const int t = v.toInt(); t >= 0 && t < m_state.tracks.size() && m_state.tracks[t].video == video)
            tracks.append(t);
    if (tracks.isEmpty())
        return false;
    auto has = [&](int t) {
        const Track &track = m_state.tracks[t];
        return flag == "hidden" ? track.hidden : flag == "muted" ? track.muted : flag == "solo" ? track.solo : false;
    };
    const bool on = !std::all_of(tracks.begin(), tracks.end(), has);
    return edit(tr("Track Setting"), [&](TimelineState &state) {
        for (int t : tracks)
            state.setTrackFlag(t, flag, on);
    });
}

bool Timeline::setFlagAll(bool video, const QString &flag, bool on)
{
    return edit(tr("Track Setting"), [&](TimelineState &state) {
        for (int t = 0; t < state.tracks.size(); ++t)
            if (state.tracks[t].video == video)
                state.setTrackFlag(t, flag, on);
    });
}

bool Timeline::joinThroughEdits(const QVariantList &ids)
{
    QList<int> list = idList(ids);
    if (list.isEmpty())
        for (const Clip &clip : std::as_const(m_state.clips))
            list.append(clip.id);
    const bool done = edit(tr("Join Through Edits"), [&](TimelineState &state) { state.joinThroughEdits(list); });
    if (!done)
        emit message(tr("There are no through edits to join."));
    return done;
}

int Timeline::throughEditCount(const QVariantList &ids) const
{
    QList<int> list = idList(ids);
    if (list.isEmpty())
        for (const Clip &clip : m_state.clips)
            list.append(clip.id);
    QSet<QPair<int, int>> found;
    for (const int id : m_state.withLinked(list)) {
        const Clip *clip = m_state.find(id);
        if (!clip)
            continue;
        if (const Clip *before = m_state.adjacentBefore(*clip); before && m_state.isThroughEdit(*before, *clip))
            found.insert({before->id, clip->id});
        if (const Clip *after = m_state.adjacentAfter(*clip); after && m_state.isThroughEdit(*clip, *after))
            found.insert({clip->id, after->id});
    }
    return int(found.size());
}

bool Timeline::setWorkArea(qint64 in, qint64 out)
{
    return edit(tr("Set Work Area"), [&](TimelineState &state) { state.setWorkArea(in, out); });
}

bool Timeline::addClipMarker(int id, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || frame < clip->start || frame >= clip->end())
        return false;
    const qint64 at = std::llround(clip->sourceAt(double(frame)));
    return edit(tr("Add Clip Marker"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        for (const Marker &m : std::as_const(c->markers))
            if (m.frame == at)
                return;
        Marker marker;
        marker.frame = at;
        c->markers.append(marker);
        std::sort(c->markers.begin(), c->markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    });
}

bool Timeline::removeClipMarker(int id, qint64 sourceFrame)
{
    return edit(tr("Clear Clip Marker"), [&](TimelineState &state) {
        if (Clip *c = state.find(id))
            c->markers.removeIf([&](const Marker &m) { return m.frame == sourceFrame; });
    });
}

qint64 Timeline::moveClipMarker(int id, qint64 sourceFrame, qint64 to)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || std::none_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == sourceFrame; }))
        return -1;
    const qint64 at = std::llround(clip->sourceAt(double(std::clamp(to, clip->start, clip->end() - 1))));
    if (at == sourceFrame)
        return at;
    // Another marker already there: stay put.
    if (std::any_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == at; }))
        return sourceFrame;
    const bool done = edit(tr("Move Clip Marker"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        for (Marker &m : c->markers)
            if (m.frame == sourceFrame)
                m.frame = at;
        std::sort(c->markers.begin(), c->markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    }, QStringLiteral("clipMarker:%1").arg(id));
    return done ? at : -1;
}

bool Timeline::editClipMarker(int id, qint64 sourceFrame, const QString &name, const QString &comment, int color)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || std::none_of(clip->markers.begin(), clip->markers.end(), [&](const Marker &m) { return m.frame == sourceFrame; }))
        return false;
    return edit(tr("Edit Clip Marker"), [&](TimelineState &state) {
        for (Marker &m : state.find(id)->markers)
            if (m.frame == sourceFrame) {
                m.name = name;
                m.comment = comment;
                m.color = std::clamp(color, 0, 7);
            }
    });
}

QVariantList Timeline::clipMarkerList(int id) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return list;
    for (const Marker &m : clip->markers)
        list.append(QVariantMap{{"frame", m.frame}, {"at", qint64(std::llround(clip->frameAt(double(m.frame))))}, {"name", m.name},
                                {"comment", m.comment}, {"color", m.color}});
    return list;
}

// A bus's volume or pan automation; the Mix track (kMasterBus) has volume only.
static Param *automationParam(TimelineState &state, int track, const QString &key)
{
    if (track == TimelineState::kMasterBus)
        return key == "volume" ? &state.masterAuto : nullptr;
    Track *t = state.bus(track);
    return t ? (key == "pan" ? &t->panAuto : &t->volumeAuto) : nullptr;
}

QVariantList Timeline::trackAutomationKeys(int track, const QString &key) const
{
    const Param *param = automationParam(const_cast<TimelineState &>(m_state), track, key);
    if (!param)
        return {};
    QVariantList list;
    for (const Keyframe &k : param->keys)
        list.append(QVariantMap{{"frame", k.time}, {"value", k.value}});
    return list;
}

bool Timeline::removeTrackAutomationKey(int track, const QString &key, double frame)
{
    return edit(tr("Delete Track Keyframe"), [&](TimelineState &state) {
        if (Param *param = automationParam(state, track, key))
            param->keys.removeIf([&](const Keyframe &k) { return std::abs(k.time - frame) < 0.5; });
    });
}

bool Timeline::moveTrackAutomationKey(int track, const QString &key, double fromFrame, double toFrame, double value)
{
    return edit(tr("Move Track Keyframe"), [&](TimelineState &state) {
        if (Param *param = automationParam(state, track, key))
            param->moveKey(fromFrame, qMax(0.0, toFrame), key == "pan" ? qBound(-100.0, value, 100.0) : qBound(-96.0, value, 15.0));
    }, QString("automationKey:%1:%2").arg(track).arg(key));
}

bool Timeline::toggleMarker(qint64 frame)
{
    return edit(tr("Marker"), [&](TimelineState &state) { state.toggleMarker(frame); });
}

bool Timeline::editMarker(qint64 frame, qint64 newFrame, qint64 duration, const QString &name, const QString &comment, int color)
{
    return edit(tr("Edit Marker"), [&](TimelineState &state) {
        Marker marker{newFrame, duration, name, comment, color};
        if (const int index = state.markerAt(frame); index >= 0) {
            marker.type = state.markers[index].type;
            marker.url = state.markers[index].url;
            marker.target = state.markers[index].target;
        }
        state.setMarker(frame, marker);
    }, QString("marker:%1").arg(frame));
}

bool Timeline::setMarkerType(qint64 frame, const QString &type, const QString &url, const QString &target)
{
    const int index = m_state.markerAt(frame);
    if (index < 0)
        return false;
    return edit(tr("Edit Marker"), [&](TimelineState &state) {
        Marker marker = state.markers[index];
        marker.type = type == "Comment" ? QString() : type;
        marker.url = marker.type == "Web Link" ? url : QString();
        marker.target = marker.type == "Web Link" ? target : QString();
        state.setMarker(frame, marker);
    }, QString("marker:%1").arg(frame));
}

bool Timeline::addTypedMarker(qint64 frame, const QString &type)
{
    if (m_state.markerAt(frame) < 0 && !addMarker(frame))
        return false;
    return setMarkerType(frame, type, {}, {});
}

bool Timeline::removeMarker(qint64 frame)
{
    return edit(tr("Clear Marker"), [&](TimelineState &state) { state.removeMarker(frame); });
}

bool Timeline::clearMarkers()
{
    return edit(tr("Clear All Markers"), [&](TimelineState &state) { state.markers.clear(); });
}

int Timeline::importLabels(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return 0;
    const double fps = m_state.fps();
    QVector<Marker> labels;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        // A "\\" line carries a spectral label's frequencies: not kept.
        if (line.isEmpty() || line.startsWith('\\'))
            continue;
        const QStringList parts = line.split('\t');
        bool okStart = false, okEnd = false;
        const double start = parts.value(0).toDouble(&okStart), end = parts.value(1).toDouble(&okEnd);
        if (!okStart || !okEnd || start < 0 || !std::isfinite(start) || !std::isfinite(end))
            continue;
        Marker m;
        m.frame = qint64(std::llround(start * fps));
        m.duration = std::max<qint64>(0, qint64(std::llround(end * fps)) - m.frame);
        m.name = parts.mid(2).join('\t');
        labels.append(m);
    }
    if (labels.isEmpty())
        return 0;
    const bool done = edit(tr("Import Labels"), [&](TimelineState &state) {
        for (const Marker &m : std::as_const(labels)) {
            auto at = std::lower_bound(state.markers.begin(), state.markers.end(), m.frame, [](const Marker &a, qint64 f) { return a.frame < f; });
            if (at != state.markers.end() && at->frame == m.frame) {
                at->duration = m.duration;
                at->name = m.name;
            } else {
                state.markers.insert(at, m);
            }
        }
    });
    return done ? int(labels.size()) : 0;
}

bool Timeline::addLabel(qint64 frame, qint64 duration, const QString &name)
{
    if (frame < 0 || m_state.markerAt(frame) >= 0)
        return false;
    return edit(tr("Add Label"), [&](TimelineState &state) {
        Marker m;
        m.frame = frame;
        m.duration = std::max<qint64>(0, duration);
        m.name = name;
        auto at = std::lower_bound(state.markers.begin(), state.markers.end(), frame, [](const Marker &a, qint64 f) { return a.frame < f; });
        state.markers.insert(at, m);
    });
}

bool Timeline::exportLabels(const QString &path) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    const double fps = m_state.fps();
    for (const Marker &m : m_state.markers) {
        const QString name = QString(m.name).replace('\t', ' ').replace('\n', ' ');
        file.write(QStringLiteral("%1\t%2\t%3\n").arg(double(m.frame) / fps, 0, 'f', 6).arg(double(m.frame + m.duration) / fps, 0, 'f', 6).arg(name).toUtf8());
    }
    return file.commit();
}

bool Timeline::addMarker(qint64 frame)
{
    if (frame < 0)
        frame = 0;
    if (m_state.markerAt(frame) >= 0)
        return false;
    return edit(tr("Add Marker"), [&](TimelineState &state) { state.toggleMarker(frame); });
}

int Timeline::markerIndexAt(qint64 frame) const
{
    return m_state.markerAt(frame);
}

bool Timeline::setInPoint(qint64 frame)
{
    return edit(tr("Mark In"), [&](TimelineState &state) {
        state.setInOut(frame, state.outPoint > frame ? state.outPoint : -1);
    });
}

bool Timeline::setOutPoint(qint64 frame)
{
    return edit(tr("Mark Out"), [&](TimelineState &state) {
        state.setInOut(state.inPoint >= 0 && state.inPoint < frame ? state.inPoint : -1, frame);
    });
}

bool Timeline::setInOutRange(qint64 in, qint64 out)
{
    if (in < 0 || out <= in)
        return false;
    return edit(tr("Move In/Out"), [&](TimelineState &state) { state.setInOut(in, out); });
}

bool Timeline::clearInOut()
{
    return edit(tr("Clear In and Out"), [&](TimelineState &state) { state.setInOut(-1, -1); });
}

bool Timeline::markClip(qint64 frame)
{
    const Clip *clip = m_videoTargeted ? m_state.clipAt(m_videoTarget, frame) : nullptr;
    if (!clip && m_audioTargeted)
        clip = m_state.clipAt(m_audioTarget, frame);
    if (!clip)
        return false;
    const qint64 in = clip->start, out = clip->end();
    return edit(tr("Mark Clip"), [&](TimelineState &state) { state.setInOut(in, out); });
}

// ---- Clipboard ------------------------------------------------------------------

bool Timeline::copySelection()
{
    m_effectClipboard.clear();
    QVector<Clip> clips;
    qint64 first = std::numeric_limits<qint64>::max();
    for (const Clip &clip : std::as_const(m_state.clips))
        if (m_selection.contains(clip.id)) {
            clips.append(clip);
            first = qMin(first, clip.start);
        }
    if (clips.isEmpty())
        return false;
    for (Clip &clip : clips)
        clip.start -= first;
    m_clipboard = clips;
    return true;
}

bool Timeline::cutSelection(bool ripple)
{
    return copySelection() && deleteSelection(ripple);
}

bool Timeline::paste(qint64 frame, bool insert, bool toTargets)
{
    if (m_clipboard.isEmpty())
        return false;
    QVector<Clip> source = m_clipboard;
    if (toTargets) {
        const QList<int> targets = targetedTracks();
        for (const bool video : {true, false}) {
            int lowestTarget = INT_MAX, lowestCopied = INT_MAX;
            for (const int track : targets)
                if (m_state.validTrack(track) && m_state.tracks[track].video == video)
                    lowestTarget = qMin(lowestTarget, m_state.trackNumber(track));
            for (const Clip &clip : source)
                if (clip.video == video)
                    lowestCopied = qMin(lowestCopied, qMax(1, m_state.trackNumber(clip.track)));
            if (lowestTarget == INT_MAX || lowestCopied == INT_MAX)
                continue;
            const int shift = lowestTarget - lowestCopied;
            for (Clip &clip : source)
                if (clip.video == video)
                    clip.track = m_state.trackOfKind(video, qMax(1, m_state.trackNumber(clip.track)) + shift);
        }
    }
    // A nest of this sequence (directly or through others) can't go into
    // it: it would contain itself.
    const qsizetype copied = source.size();
    source.removeIf([&](const Clip &clip) { return clip.kind == QLatin1String("sequence") && sequenceContains(clip.sequenceId, m_active); });
    if (source.size() != copied)
        emit message(tr("A sequence can't be nested inside itself."));
    if (source.isEmpty())
        return false;
    QList<int> ids;
    edit(insert ? tr("Paste Insert") : tr("Paste"), [&](TimelineState &state) { ids = state.paste(source, frame, insert); });
    setSelection(QSet<int>(ids.begin(), ids.end()));
    return !ids.isEmpty();
}

namespace {
Effect retimed(Effect effect, const Clip &from, const Clip &to, bool scale);
}

bool Timeline::pasteAttributes()
{
    if (m_clipboard.isEmpty() || m_selection.isEmpty())
        return false;
    // Motion, Opacity, Volume, Panner and every added effect from the first
    // copied clip of each kind.
    const Clip *videoSource = nullptr, *audioSource = nullptr;
    for (const Clip &clip : m_clipboard)
        (clip.video ? videoSource : audioSource) = (clip.video ? videoSource : audioSource) ? (clip.video ? videoSource : audioSource) : &clip;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    return edit(tr("Paste Attributes"), [&](TimelineState &state) {
        for (const int id : ids) {
            Clip *clip = state.find(id);
            const Clip *source = clip ? (clip->video ? videoSource : audioSource) : nullptr;
            if (!clip || !source || !state.editable(clip->track))
                continue;
            // The target keeps all its graphic layers (text, shapes,
            // images: what it is); the source's own layers stay with it.
            // Pasted keys keep their distance from the clip's start
            // (stored in the source's media time, they'd land anywhere).
            QVector<Effect> effectsList;
            for (const Effect &effect : std::as_const(clip->effects))
                if (effects::isLayer(effect.type))
                    effectsList.append(effect);
            for (const Effect &effect : source->effects)
                if (!effects::isLayer(effect.type))
                    effectsList.append(retimed(effect, *source, *clip, false));
            clip->effects = effectsList;
        }
    });
}

namespace {
// The first copied clip of each kind: where pasted attributes come from.
const Clip *clipboardSource(const QVector<Clip> &clipboard, bool video)
{
    for (const Clip &clip : clipboard)
        if (clip.video == video)
            return &clip;
    return nullptr;
}

// An effect moved from one clip to another: its keys keep their distance
// from the clip's start, or with `scale` their share of its length.
Effect retimed(Effect effect, const Clip &from, const Clip &to, bool scale)
{
    if (effect.type == "timeRemap")
        return effect;
    for (Param &param : effect.params)
        for (Keyframe &key : param.keys) {
            const double offset = from.frameAt(key.time) - from.start;
            const double at = scale ? offset * to.duration / qMax<qint64>(1, from.duration) : offset;
            key.time = to.sourceAt(to.start + at);
        }
    return effect;
}

// Effects put on other clips (Paste of a copied effect, or one dragged from
// Effect Controls): fixed ones (Motion, Volume...) replace the clip's own,
// added ones go after its effects. Only onto clips of the same kind.
void putEffects(TimelineState &state, const Clip &source, const QVector<Effect> &list, const QList<int> &ids)
{
    for (const int id : ids) {
        Clip *clip = state.find(id);
        if (!clip || clip->id == source.id || clip->video != source.video || !state.editable(clip->track))
            continue;
        const Clip target = *clip;
        for (const Effect &effect : list) {
            const EffectDef *def = effects::find(effect.type);
            const Effect moved = retimed(effect, source, target, false);
            Effect *mine = def && def->intrinsic ? clip->effect(effect.type) : nullptr;
            if (mine)
                *mine = moved;
            else
                clip->effects.append(moved);
        }
    }
}

const QStringList videoAttributes = {"motion", "opacity", "timeRemap"};
const QStringList audioAttributes = {"volume", "channelGain", "panner"};
}

bool Timeline::copyEffects(int clipId, const QVariantList &indices)
{
    const Clip *clip = m_state.peek(clipId);
    if (!clip)
        return false;
    QVector<Effect> list;
    for (const QVariant &v : indices) {
        const int i = v.toInt();
        if (i >= 0 && i < clip->effects.size() && clip->effects[i].type != "text")
            list.append(clip->effects[i]);
    }
    if (list.isEmpty())
        return false;
    m_effectClipboard = list;
    m_effectSource = *clip;
    return true;
}

bool Timeline::pasteEffects(const QVariantList &ids)
{
    const QList<int> list = idList(ids);
    if (m_effectClipboard.isEmpty() || list.isEmpty())
        return false;
    const QVector<Effect> effectsList = m_effectClipboard;
    const Clip source = m_effectSource;
    return edit(effectsList.size() == 1 ? tr("Paste Effect") : tr("Paste Effects"),
                [&](TimelineState &state) { putEffects(state, source, effectsList, list); });
}

bool Timeline::applyEffectsFrom(int sourceId, const QVariantList &indices, const QVariantList &ids)
{
    const Clip *clip = m_state.peek(sourceId);
    if (!clip)
        return false;
    const Clip source = *clip;
    QVector<Effect> effectsList;
    for (const QVariant &v : indices) {
        const int i = v.toInt();
        if (i >= 0 && i < source.effects.size() && source.effects[i].type != "text")
            effectsList.append(source.effects[i]);
    }
    const QList<int> list = idList(ids);
    if (effectsList.isEmpty() || list.isEmpty())
        return false;
    return edit(tr("Apply Effect"), [&](TimelineState &state) { putEffects(state, source, effectsList, list); });
}

QVariantList Timeline::clipboardAttributes() const
{
    QVariantList list;
    for (const bool video : {true, false}) {
        const Clip *source = clipboardSource(m_clipboard, video);
        if (!source)
            continue;
        const QString prefix = video ? QStringLiteral("v:") : QStringLiteral("a:");
        for (const QString &type : video ? videoAttributes : audioAttributes)
            if (const EffectDef *def = effects::find(type))
                list.append(QVariantMap{{"key", prefix + type}, {"name", def->name}, {"video", video}});
        for (int i = 0; i < source->effects.size(); ++i) {
            const Effect &effect = source->effects[i];
            const EffectDef *def = effects::find(effect.type);
            if (!def || def->intrinsic || effect.type == "text")
                continue;
            list.append(QVariantMap{{"key", prefix + "fx:" + QString::number(i)}, {"name", def->name}, {"video", video}});
        }
    }
    return list;
}

bool Timeline::pasteAttributesWith(const QStringList &keys, bool scaleTimes)
{
    if (m_clipboard.isEmpty() || m_selection.isEmpty() || keys.isEmpty())
        return false;
    const QList<int> ids(m_selection.begin(), m_selection.end());
    const QVector<Clip> clipboard = m_clipboard;
    return edit(tr("Paste Attributes"), [&](TimelineState &state) {
        for (const int id : ids) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const Clip *source = clipboardSource(clipboard, clip->video);
            if (!source)
                continue;
            const QString prefix = clip->video ? QStringLiteral("v:") : QStringLiteral("a:");
            const Clip target = *clip;
            auto retime = [&](const Effect &effect) { return retimed(effect, *source, target, scaleTimes); };
            for (const QString &type : clip->video ? videoAttributes : audioAttributes) {
                if (!keys.contains(prefix + type))
                    continue;
                const Effect *from = source->effect(type);
                const Effect pasted = retime(from ? *from : effects::make(type));
                if (Effect *mine = clip->effect(type))
                    *mine = pasted;
                else
                    clip->effects.append(pasted);
            }
            for (int i = 0; i < source->effects.size(); ++i)
                if (keys.contains(prefix + "fx:" + QString::number(i)))
                    clip->effects.append(retime(source->effects[i]));
        }
    });
}

QVariantList Timeline::attributesOf(const QVariantList &ids) const
{
    // The effects Remove Attributes can take off: every added effect, and
    // the fixed ones (Motion, Opacity, Volume, Panner...) once they differ
    // from their defaults; Speed when a clip plays at another rate.
    QStringList seen;
    QVariantList list;
    auto add = [&](const QString &type, const QString &name, bool video) {
        if (seen.contains(type))
            return;
        seen.append(type);
        list.append(QVariantMap{{"type", type}, {"name", name}, {"video", video}});
    };
    for (const int id : idList(ids)) {
        const Clip *clip = m_state.find(id);
        if (!clip)
            continue;
        if (std::abs(clip->speed - 1) > 1e-6 || clip->reverse)
            add("speed", tr("Speed"), clip->video);
        for (const Effect &effect : clip->effects) {
            const EffectDef *def = effects::find(effect.type);
            if (!def || effect.type == "text")
                continue;
            if (def->intrinsic && effect.params.isEmpty() && effect.strings.isEmpty() && effect.enabled)
                continue;
            add(effect.type, def->name, clip->video);
        }
    }
    return list;
}

bool Timeline::removeAttributes(const QVariantList &ids, const QStringList &types)
{
    const QList<int> list = idList(ids);
    return edit(tr("Remove Attributes"), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            if (types.contains("speed") && (std::abs(clip->speed - 1) > 1e-6 || clip->reverse)) {
                // With its linked partner, as Speed does (the audio of a pair
                // kept its speed and drifted out of sync).
                state.setSpeed(state.withLinked({id}), 1, false, false);
                clip = state.find(id); // setSpeed may have moved clips
                if (!clip)
                    continue;
            }
            QVector<Effect> kept;
            for (Effect effect : clip->effects) {
                const EffectDef *def = effects::find(effect.type);
                if (!types.contains(effect.type) || !def) {
                    kept.append(effect);
                } else if (def->intrinsic) {
                    // Fixed effects stay, back at their defaults.
                    effect.params.clear();
                    effect.strings.clear();
                    effect.enabled = true;
                    kept.append(effect);
                }
            }
            clip->effects = kept;
        }
    });
}

void Timeline::selectLabelGroup()
{
    // Every clip wearing a label one of the selected clips wears (a clip
    // without its own label wears its kind's default, told apart by -1).
    QSet<int> labels;
    for (const int id : m_selection)
        if (const Clip *clip = m_state.peek(id))
            labels.insert(clip->label);
    if (labels.isEmpty())
        return;
    QSet<int> ids;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (labels.contains(clip.label) && (clip.label >= 0 || [&] {
                for (const int id : m_selection)
                    if (const Clip *picked = m_state.peek(id); picked && picked->label < 0 && picked->kind == clip.kind
                                                                && picked->video == clip.video)
                        return true;
                return false;
            }()))
            ids.insert(clip.id);
    setSelection(ids);
}

QStringList Timeline::usedMedia() const
{
    QSet<QString> used;
    for (const SequenceEntry &entry : m_sequences)
        for (const Clip &clip : stateOf(entry).clips)
            if (!clip.path.isEmpty())
                used.insert(clip.path);
    return QStringList(used.begin(), used.end());
}

// ---- Effects ----------------------------------------------------------------------

bool Timeline::addEffect(const QVariantList &ids, const QString &type)
{
    const QList<int> list = idList(ids);
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    const bool done = edit(tr("Apply %1").arg(def->name), [&](TimelineState &state) {
        for (const int id : list)
            state.addEffect(id, type);
    });
    if (!done)
        emit message(def->video ? tr("Select a video clip to apply %1.").arg(def->name)
                                : tr("Select an audio clip to apply %1.").arg(def->name));
    return done;
}

QString Timeline::masterEffectsKey(const QString &path) const
{
    const auto it = m_state.masterEffects.constFind(path);
    if (it == m_state.masterEffects.constEnd() || it->isEmpty() || !masterEffectsEnabled(path))
        return {};
    QJsonArray list;
    for (const Effect &e : *it)
        list.append(effectToJson(e));
    const QByteArray bytes = QJsonDocument(list).toJson(QJsonDocument::Compact);
    return QString::number(quint64(qHash(bytes, 0)), 16);
}

QVariantList Timeline::masterEffects(const QString &path) const
{
    QVariantList list;
    const QVector<Effect> effectsHere = m_state.masterEffects.value(path);
    for (int i = 0; i < effectsHere.size(); ++i) {
        const Effect &effect = effectsHere[i];
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params)
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", effect.param(p.key, 0)},
                                      {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max}, {"step", p.step},
                                      {"decimals", p.decimals}, {"suffix", p.suffix}, {"choices", p.choices}});
        list.append(QVariantMap{{"index", i}, {"type", effect.type}, {"name", def->name}, {"enabled", effect.enabled},
                                {"video", def->video}, {"params", params}});
    }
    return list;
}

void Timeline::applyMasterEffects(const QHash<QString, QVector<Effect>> &map)
{
    const QHash<QString, QVector<Effect>> before = m_state.masterEffects;
    m_state.masterEffects = map;
    for (SequenceEntry &entry : m_sequences)
        entry.state.masterEffects = map;
    // The fx badge shows whether a clip's media has master effects: the
    // clips of the media that gained or lost them draw it again.
    for (int row = 0; row < m_state.clips.size(); ++row) {
        const QString &path = m_state.clips.at(row).path;
        if (m_state.clips.at(row).kind == QLatin1String("media") && before.contains(path) != map.contains(path))
            emit dataChanged(index(row), index(row), {FxStateRole});
    }
    emit changed();
    ++m_allSequencesRevision;
    emit stateChanged();
}

bool Timeline::editMasterEffects(const QString &label, const std::function<bool(QVector<Effect> &)> &change, const QString &path,
                                 const QString &mergeKey)
{
    if (m_readOnly) {
        emit message(tr("The project is read-only: turn off Project > Project Read-Only to edit."));
        return false;
    }
    auto next = m_state.masterEffects;
    QVector<Effect> list = next.value(path);
    if (!change(list))
        return false;
    if (list.isEmpty())
        next.remove(path);
    else
        next.insert(path, list);
    if (next == m_state.masterEffects)
        return false;
    m_undo->push(new MasterCommand(this, m_state.masterEffects, next, label, mergeKey, m_gesture));
    return true;
}

bool Timeline::addMasterEffect(const QString &path, const QString &type)
{
    const EffectDef *def = effects::find(type);
    if (!def || def->intrinsic || def->layer || path.isEmpty())
        return false;
    return editMasterEffects(tr("Apply %1 to Master Clip").arg(def->name), [&](QVector<Effect> &list) {
        list.append(effects::make(type));
        return true;
    }, path);
}

bool Timeline::removeMasterEffect(const QString &path, int index)
{
    return editMasterEffects(tr("Remove Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        list.removeAt(index);
        return true;
    }, path);
}

bool Timeline::setMasterParam(const QString &path, int index, const QString &key, double value)
{
    return editMasterEffects(tr("Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        Effect &e = list[index];
        const EffectDef *def = effects::find(e.type);
        double v = value;
        for (const ParamDef &p : def ? def->params : QVector<ParamDef>{})
            if (p.key == key)
                v = qBound(p.min, value, p.max);
        e.params[key].value = v;
        e.params[key].keys.clear();
        return true;
    }, path, QString("master:%1:%2:%3").arg(path).arg(index).arg(key));
}

bool Timeline::setMasterEffectEnabled(const QString &path, int index, bool enabled)
{
    return editMasterEffects(enabled ? tr("Enable Master Clip Effect") : tr("Disable Master Clip Effect"), [&](QVector<Effect> &list) {
        if (index < 0 || index >= list.size())
            return false;
        list[index].enabled = enabled;
        return true;
    }, path);
}

bool Timeline::setMasterEffectsEnabled(const QStringList &paths, bool enabled)
{
    if (m_readOnly)
        return false;
    auto next = m_state.masterEffects;
    for (const QString &path : paths) {
        auto it = next.find(path);
        if (it != next.end())
            for (Effect &e : *it)
                e.enabled = enabled;
    }
    if (next == m_state.masterEffects)
        return false;
    m_undo->push(new MasterCommand(this, m_state.masterEffects, next,
                                  enabled ? tr("Enable Masterclip Effects") : tr("Disable Masterclip Effects"), QString()));
    return true;
}

bool Timeline::masterEffectsEnabled(const QString &path) const
{
    const QVector<Effect> list = m_state.masterEffects.value(path);
    return std::any_of(list.begin(), list.end(), [](const Effect &e) { return e.enabled; });
}

bool Timeline::removeEffect(int id, int index)
{
    return edit(tr("Remove Effect"), [&](TimelineState &state) { state.removeEffect(id, index); });
}

bool Timeline::moveEffect(int id, int index, int to)
{
    return edit(tr("Reorder Effects"), [&](TimelineState &state) { state.moveEffect(id, index, to); });
}

bool Timeline::setEffectEnabled(int id, int index, bool enabled)
{
    return edit(enabled ? tr("Enable Effect") : tr("Disable Effect"),
                [&](TimelineState &state) { state.setEffectEnabled(id, index, enabled); });
}

namespace {
bool bypassable(const Effect &e)
{
    const EffectDef *def = effects::find(e.type);
    return def && !def->video && !def->intrinsic && e.type != QLatin1String("volume") && e.type != QLatin1String("panner")
           && e.type != QLatin1String("channelGain");
}
}

bool Timeline::setAudioEffectsEnabled(const QVariantList &ids, bool enabled)
{
    bool any = false;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.peek(id); clip && !clip->video)
            for (const Effect &e : clip->effects)
                any |= bypassable(e) && e.enabled != enabled;
    if (!any)
        return false;
    return edit(enabled ? tr("Enable Audio Effects") : tr("Bypass Audio Effects"), [&](TimelineState &state) {
        for (const int id : idList(ids))
            if (const Clip *clip = state.find(id); clip && !clip->video && state.editable(clip->track))
                for (int i = 0; i < clip->effects.size(); ++i)
                    if (bypassable(clip->effects[i]))
                        state.setEffectEnabled(id, i, enabled);
    });
}

bool Timeline::audioEffectsEnabled(const QVariantList &ids) const
{
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.find(id); clip && !clip->video)
            for (const Effect &e : clip->effects)
                if (bypassable(e) && e.enabled)
                    return true;
    return false;
}

bool Timeline::setParam(int id, int index, const QString &key, double value, qint64 frame)
{
    const Clip *clip = std::as_const(m_state).find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const double time = keyTime(*clip, frame);
    const EffectDef *def = effects::find(clip->effects[index].type);
    return edit(def ? def->name : tr("Effect"), [&](TimelineState &state) { state.setParam(id, index, key, value, time); },
                QString("%1:%2:%3:%4").arg(id).arg(index).arg(key).arg(qint64(time)));
}

bool Timeline::setParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText)
{
    const Clip *clip = std::as_const(m_state).find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || values.isEmpty())
        return false;
    const double time = keyTime(*clip, frame);
    const EffectDef *def = effects::find(clip->effects[index].type);
    // The effect's string keys once, not a scan of them per value (a
    // preset sets dozens of values at once).
    QSet<QString> stringKeys;
    if (def)
        for (const StringDef &d : def->strings)
            stringKeys.insert(d.key);
    return edit(!undoText.isEmpty() ? undoText : def ? def->name : tr("Effect"), [&](TimelineState &state) {
        for (auto it = values.begin(); it != values.end(); ++it) {
            // A preset's text values (a drawn curve) are the effect's strings.
            if (it.value().typeId() == QMetaType::QString && stringKeys.contains(it.key()))
                state.setString(id, index, it.key(), it.value().toString());
            else if (it.value().canConvert<double>())
                state.setParam(id, index, it.key(), it.value().toDouble(), time);
        }
    });
}

int Timeline::addPuppetPin(int id, int index, double x, double y, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !puppet::handles(clip->effects[index].type))
        return 0;
    const Effect &fx = clip->effects[index];
    int slot = 0;
    for (int k = 1; k <= puppet::kMaxPins && !slot; ++k)
        if (fx.param(puppet::pinKey(k, "On"), 0) < 0.5)
            slot = k;
    if (!slot) {
        emit message(tr("Puppet holds %1 pins at the most.").arg(puppet::kMaxPins));
        return 0;
    }
    const double time = keyTime(*clip, frame);
    const bool added = edit(tr("Add Puppet Pin"), [&](TimelineState &state) {
        Effect &e = state.find(id)->effects[index];
        // A slot used before may still hold that pin's keys.
        for (const char *suffix : {"X", "Y"})
            e.params[puppet::pinKey(slot, suffix)].keys.clear();
        state.setParam(id, index, puppet::pinKey(slot, "On"), 1, time);
        state.setParam(id, index, puppet::pinKey(slot, "RestX"), x, time);
        state.setParam(id, index, puppet::pinKey(slot, "RestY"), y, time);
        state.setParam(id, index, puppet::pinKey(slot, "X"), x, time);
        state.setParam(id, index, puppet::pinKey(slot, "Y"), y, time);
        state.setAnimated(id, index, puppet::pinKey(slot, "X"), true, time);
        state.setAnimated(id, index, puppet::pinKey(slot, "Y"), true, time);
    });
    return added ? slot : 0;
}

bool Timeline::removePuppetPin(int id, int index, int slot)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !puppet::handles(clip->effects[index].type) || slot < 1
        || slot > puppet::kMaxPins)
        return false;
    return edit(tr("Delete Puppet Pin"), [&](TimelineState &state) {
        Effect &e = state.find(id)->effects[index];
        for (const char *suffix : {"X", "Y", "RestX", "RestY", "On"})
            e.params[puppet::pinKey(slot, suffix)] = Param();
    });
}

QList<qreal> Timeline::puppetMesh(int id, int index, qint64 frame, double frameWidth, double frameHeight) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !puppet::handles(clip->effects[index].type))
        return {};
    QList<qreal> out;
    const QVector<QLineF> lines = puppet::wireframe(id, index, clip->effects[index], keyTime(*clip, frame), QSizeF(frameWidth, frameHeight));
    out.reserve(lines.size() * 4);
    for (const QLineF &line : lines)
        out << line.x1() << line.y1() << line.x2() << line.y2();
    return out;
}

bool Timeline::offsetParams(int id, int index, const QVariantMap &values, qint64 frame, const QString &undoText)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || values.isEmpty())
        return false;
    const double time = keyTime(*clip, frame);
    const EffectDef *def = effects::find(clip->effects[index].type);
    // The parameters' ranges by key, once (a scan per value before).
    QHash<QString, std::pair<double, double>> ranges;
    if (def)
        for (const ParamDef &d : def->params)
            ranges.insert(d.key, {d.min, d.max});
    return edit(!undoText.isEmpty() ? undoText : def ? def->name : tr("Effect"), [&](TimelineState &state) {
        Effect &fx = state.find(id)->effects[index];
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (!it.value().canConvert<double>())
                continue;
            const double target = it.value().toDouble();
            auto p = fx.params.find(it.key());
            if (p == fx.params.end() || !p->animated()) {
                state.setParam(id, index, it.key(), target, time);
                continue;
            }
            const auto [low, high] = ranges.value(it.key(), {-1e18, 1e18});
            const double delta = target - p->at(time);
            for (Keyframe &k : p->keys)
                k.value = std::clamp(k.value + delta, low, high);
            p->value = std::clamp(p->value + delta, low, high);
        }
    });
}

namespace {
// The properties the Properties panel shows of each kind of effect (all of a
// graphic layer's; of Opacity only the opacity and blend, not the mask).
bool propertyShown(const QString &type, const QString &key)
{
    if (type == QLatin1StringView("opacity"))
        return key == QLatin1StringView("opacity") || key == QLatin1StringView("blend");
    if (type == QLatin1StringView("volume"))
        return key == QLatin1StringView("level") || key == QLatin1StringView("mute");
    // Color Mode's quick controls; the rest is the Color panel's.
    if (type == QLatin1StringView("colorMode")) {
        static const QSet<QString> kColorModeKeys{
            QStringLiteral("lumOn"),       QStringLiteral("contrast"),    QStringLiteral("pivot"),
            QStringLiteral("exposure"),    QStringLiteral("black"),       QStringLiteral("chromaOn"),
            QStringLiteral("temperature"), QStringLiteral("tint"),        QStringLiteral("saturation"),
            QStringLiteral("detailOn"),    QStringLiteral("texture"),     QStringLiteral("sharpness"),
        };
        return kColorModeKeys.contains(key);
    }
    // An effect's masks are the Mask rows' (Effect Controls), not its card's.
    return !key.startsWith(QLatin1StringView("mask"));
}

int firstEffect(const Clip &clip, const QString &type)
{
    for (int i = 0; i < clip.effects.size(); ++i)
        if (clip.effects[i].type == type)
            return i;
    return -1;
}

// The effect whose mask a mask call means: `effect` when it has one, else
// the Opacity.
int maskEffect(const Clip &clip, int effect)
{
    if (effect >= 0 && effect < clip.effects.size()) {
        const EffectDef *def = effects::find(clip.effects[effect].type);
        if (def && std::any_of(def->params.begin(), def->params.end(), [](const ParamDef &p) { return p.key == "maskShape"; }))
            return effect;
    }
    return firstEffect(clip, "opacity");
}

bool takesMasks(const Effect &effect);

// Incremental deterministic hasher for Timeline::propertiesKey(): buffers
// fields on the stack before feeding QCryptographicHash, avoiding
// QVariant/QJson/QByteArray allocations.
class PropertiesHasher {
public:
    PropertiesHasher() : m_hash(QCryptographicHash::Sha1) {}

    void addTag(char tag) { appendBytes(&tag, 1); }

    void addBool(bool value)
    {
        const char byte = value ? 1 : 0;
        appendBytes(&byte, 1);
    }

    void addInt(int value)
    {
        const qint32 le = qToLittleEndian<qint32>(value);
        appendBytes(reinterpret_cast<const char *>(&le), sizeof(le));
    }

    void addDouble(double value)
    {
        // Normalize -0.0 to +0.0 and collapse NaN payloads so equivalent
        // IEEE-754 values always hash identically.
        if (value == 0.0)
            value = 0.0;
        else if (std::isnan(value))
            value = std::numeric_limits<double>::quiet_NaN();
        quint64 bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        bits = qToLittleEndian<quint64>(bits);
        appendBytes(reinterpret_cast<const char *>(&bits), sizeof(bits));
    }

    void addString(QStringView text)
    {
        addInt(int(text.size()));
        if (!text.isEmpty())
            appendBytes(reinterpret_cast<const char *>(text.utf16()), text.size() * qsizetype(sizeof(char16_t)));
    }

    void addStringList(const QStringList &list)
    {
        addInt(int(list.size()));
        for (const QString &item : list)
            addString(item);
    }

    QString finish()
    {
        flush();
        return QString::fromLatin1(m_hash.result().toHex());
    }

private:
    void flush()
    {
        if (m_len > 0) {
            m_hash.addData(QByteArrayView(m_buf, m_len));
            m_len = 0;
        }
    }

    void appendBytes(const char *data, qsizetype count)
    {
        if (count <= 0)
            return;
        if (count <= kBufSize - m_len) {
            std::memcpy(m_buf + m_len, data, size_t(count));
            m_len += count;
            return;
        }
        flush();
        if (count < kBufSize) {
            std::memcpy(m_buf, data, size_t(count));
            m_len = count;
        } else {
            m_hash.addData(QByteArrayView(data, count));
        }
    }

    static constexpr qsizetype kBufSize = 2048;
    QCryptographicHash m_hash;
    char m_buf[kBufSize];
    qsizetype m_len = 0;
};

struct SharedPropertyGroup {
    const QString &type;
    const QString &name;
    bool video = true;
    int clips = 0;
    bool applied = false;
    bool enabled = true;
};

struct MaskCardFields {
    int effect = 0;
    int slot = 0;
    QString name;
    QString effectName;
    bool unassigned = false;
    int shape = 0;
    double feather = 0;
    double opacity = 0;
    double expansion = 0;
    int blend = 0;
    bool invert = false;
    bool tracked = false;
};

struct MaskSlotKeys {
    QString shape, name, feather, opacity, expansion, blend, invert, x;
};

const MaskSlotKeys &maskSlotKeys(int slot)
{
    static const std::array<MaskSlotKeys, effects::kMaxMasks> table = [] {
        std::array<MaskSlotKeys, effects::kMaxMasks> entries;
        for (int s = 1; s <= effects::kMaxMasks; ++s) {
            MaskSlotKeys &k = entries[s - 1];
            k.shape = effects::maskKey(s, QLatin1StringView("Shape"));
            k.name = effects::maskKey(s, QLatin1StringView("Name"));
            k.feather = effects::maskKey(s, QLatin1StringView("Feather"));
            k.opacity = effects::maskKey(s, QLatin1StringView("Opacity"));
            k.expansion = effects::maskKey(s, QLatin1StringView("Expansion"));
            k.blend = effects::maskKey(s, QLatin1StringView("Blend"));
            k.invert = effects::maskKey(s, QLatin1StringView("Invert"));
            k.x = effects::maskKey(s, QLatin1StringView("X"));
        }
        return entries;
    }();
    return table[slot - 1];
}

template <typename KeyTimeFn, typename BeginGroupFn, typename ParamFn, typename EndGroupFn>
void visitSharedProperties(const QVector<const Clip *> &clips, qint64 frame, KeyTimeFn &&keyTimeOf,
                           BeginGroupFn &&onGroupBegin, ParamFn &&onParam, EndGroupFn &&onGroupEnd)
{
    if (clips.isEmpty())
        return;
    // Every kind any of them has (linked video and audio show both), in
    // order of first appearance; each covers the clips that have it.
    QStringList types;
    QSet<QString> seenTypes;
    bool anyVideo = false;
    for (const Clip *clip : clips) {
        if (clip->video)
            anyVideo = true;
        for (const Effect &effect : clip->effects)
            // Every applied effect gets its card (Premiere 25.2); Lumetri's
            // hundreds of controls stay in the Color panel. Two of one kind
            // show the first, as the shared edit targets it. (Unknown types
            // drop out below; the catalog search is linear, so it waits.)
            // Unassigned masks get mask cards of their own instead.
            if (effect.type != QLatin1StringView("lumetri") && effect.type != QLatin1StringView("masks")
                && !seenTypes.contains(effect.type)) {
                seenTypes.insert(effect.type);
                types.append(effect.type);
            }
    }
    // Crop always shows for video (Premiere 25's Properties): the first
    // change adds the Crop effect, so until then it reads as its defaults.
    if (anyVideo && !seenTypes.contains(QStringLiteral("crop"))) {
        const int after = std::max(int(types.indexOf(QLatin1StringView("opacity"))),
                                   int(types.indexOf(QLatin1StringView("motion"))));
        types.insert(after + 1, QStringLiteral("crop"));
    }
    QVector<const Clip *> having;
    QVector<int> indexOf;
    QVector<double> timeOf;
    having.reserve(clips.size());
    indexOf.reserve(clips.size());
    timeOf.reserve(clips.size());
    for (const QString &type : types) {
        const EffectDef *def = effects::find(type);
        if (!def)
            continue;
        const bool anyShown = std::any_of(def->params.begin(), def->params.end(),
                                          [&](const ParamDef &p) { return propertyShown(type, p.key); });
        if (!anyShown)
            continue;
        // Each clip's effect index and time, found once per card rather
        // than once per parameter (500 selected titles: 11.7 ms to x).
        having.clear();
        indexOf.clear();
        timeOf.clear();
        const bool isCrop = type == QLatin1StringView("crop");
        bool enabled = false;
        for (const Clip *clip : clips) {
            const int index = firstEffect(*clip, type);
            if (index >= 0 || (isCrop && clip->video)) {
                having.append(clip);
                indexOf.append(index);
                timeOf.append(keyTimeOf(*clip, qBound(clip->start, frame, clip->end() - 1)));
                if (index < 0 || clip->effects[index].enabled)
                    enabled = true;
            }
        }
        const SharedPropertyGroup group{
            type,
            def->name,
            def->video,
            int(having.size()),
            !def->intrinsic && !def->layer && type != QLatin1StringView("colorMode") && !isCrop,
            enabled,
        };
        onGroupBegin(group);
        for (const ParamDef &p : def->params) {
            if (!propertyShown(type, p.key))
                continue;
            double first = 0;
            bool mixed = false, animated = false;
            for (int k = 0; k < having.size(); ++k) {
                const Clip &clip = *having[k];
                const int index = indexOf[k];
                double value = p.defaultValue;
                if (index >= 0) {
                    const auto &map = clip.effects[index].params;
                    if (const auto it = map.constFind(p.key); it != map.cend()) {
                        value = it->at(timeOf[k]);
                        animated = animated || !it->keys.isEmpty();
                    }
                }
                if (k == 0)
                    first = value;
                else if (std::abs(value - first) > 1e-6)
                    mixed = true;
            }
            onParam(p, first, mixed, animated);
        }
        onGroupEnd(group);
    }
}

template <typename KeyTimeFn, typename MaskCardFn>
void visitMaskCards(const Clip *clip, qint64 frame, KeyTimeFn &&keyTimeOf, MaskCardFn &&onCard)
{
    if (!clip || !clip->video)
        return;
    const double time = keyTimeOf(*clip, qBound(clip->start, frame, clip->end() - 1));
    for (int i = 0; i < clip->effects.size(); ++i) {
        const Effect &fx = clip->effects[i];
        if (fx.type == QLatin1StringView("colorMask") || !takesMasks(fx))
            continue;
        const EffectDef *def = effects::find(fx.type);
        const bool unassigned = fx.type == QLatin1StringView("masks");
        const QString effectName = unassigned ? Timeline::tr("Unassigned") : def ? def->name : fx.type;
        for (int slot = 1; slot <= effects::kMaxMasks; ++slot) {
            const MaskSlotKeys &k = maskSlotKeys(slot);
            // Masks past the first are stored only once made: most slots
            // stop at one lookup.
            if (slot > 1 && !fx.params.contains(k.shape))
                continue;
            const double shapeVal = fx.param(k.shape, time);
            if (shapeVal < 1)
                continue;
            QString own;
            if (const auto nameIt = fx.strings.constFind(k.name); nameIt != fx.strings.cend())
                own = nameIt->toString();
            const auto xIt = fx.params.constFind(k.x);
            const MaskCardFields card{
                i,
                slot,
                own.isEmpty() ? Timeline::tr("Mask (%1)").arg(slot) : own,
                effectName,
                unassigned,
                int(shapeVal),
                fx.param(k.feather, time),
                fx.param(k.opacity, time),
                fx.param(k.expansion, time),
                int(fx.param(k.blend, time)),
                fx.param(k.invert, time) >= 0.5,
                xIt != fx.params.cend() && xIt->animated(),
            };
            onCard(card);
        }
    }
}
}

QVariantList Timeline::sharedProperties(const QVariantList &ids, qint64 frame) const
{
    QVector<const Clip *> clips;
    clips.reserve(ids.size());
    const auto lookup = m_state.finder(ids.size());
    for (const QVariant &id : ids)
        if (const Clip *clip = lookup(id.toInt()))
            clips.append(clip);
    QVariantList out;
    QVariantList params;
    visitSharedProperties(
        clips, frame,
        [this](const Clip &clip, qint64 at) { return keyTime(clip, at); },
        [&](const SharedPropertyGroup &) { params = QVariantList(); },
        [&](const ParamDef &p, double value, bool mixed, bool animated) {
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"value", value}, {"mixed", mixed}, {"animated", animated},
                                      {"min", p.min}, {"max", p.max}, {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                                      {"choices", p.choices}, {"defaultValue", p.defaultValue}});
        },
        [&](const SharedPropertyGroup &g) {
            out.append(QVariantMap{{"type", g.type}, {"name", g.name}, {"video", g.video}, {"clips", g.clips}, {"params", params},
                                   {"applied", g.applied}, {"enabled", g.enabled}});
        });
    return out;
}

QVariantList Timeline::maskCards(int id, qint64 frame) const
{
    QVariantList out;
    visitMaskCards(
        m_state.find(id), frame,
        [this](const Clip &clip, qint64 at) { return keyTime(clip, at); },
        [&](const MaskCardFields &card) {
            out.append(QVariantMap{{"effect", card.effect}, {"slot", card.slot}, {"name", card.name},
                                   {"effectName", card.effectName}, {"unassigned", card.unassigned},
                                   {"shape", card.shape}, {"feather", card.feather}, {"opacity", card.opacity},
                                   {"expansion", card.expansion}, {"blend", card.blend},
                                   {"invert", card.invert}, {"tracked", card.tracked}});
        });
    return out;
}

// Whether any of these clips has a keyframed param: only then does what the
// panels show depend on the playhead.
bool Timeline::anyAnimated(const QVariantList &ids) const
{
    const auto lookup = m_state.finder(ids.size());
    for (const QVariant &id : ids)
        if (const Clip *c = lookup(id.toInt()))
            for (const Effect &e : c->effects)
                for (const Param &p : e.params)
                    if (p.animated())
                        return true;
    return false;
}

QString Timeline::propertiesKey(const QVariantList &ids, qint64 frame) const
{
    if (ids.isEmpty())
        return {};
    // Read on every frame while playing: the same clips, unchanged and not
    // animated, give the same key without building and hashing their maps.
    constexpr qint64 still = std::numeric_limits<qint64>::min();
    PropertiesMemo &memo = m_propertiesMemo;
    const bool current = memo.revision == m_revision && memo.pluginRevision == m_pluginRevision && memo.ids == ids;
    if (current && (memo.frame == still || memo.frame == frame))
        return memo.key;

    QVector<const Clip *> clips;
    clips.reserve(ids.size());
    const Clip *firstClip = nullptr;
    const Clip *videoClip = nullptr;
    int videoCount = 0;
    const auto lookup = m_state.finder(ids.size());
    for (int k = 0; k < ids.size(); ++k) {
        if (const Clip *c = lookup(ids[k].toInt())) {
            clips.append(c);
            if (k == 0)
                firstClip = c;
            if (c->video && ++videoCount == 1)
                videoClip = c;
        }
    }
    const auto clipsAnimated = [&clips] {
        for (const Clip *c : clips)
            for (const Effect &e : c->effects)
                for (const Param &p : e.params)
                    if (p.animated())
                        return true;
        return false;
    };
    const qint64 frameKey = current || clipsAnimated() ? frame : still;
    const auto keyTimeOf = [this](const Clip &clip, qint64 at) { return keyTime(clip, at); };

    PropertiesHasher hasher;
    hasher.addTag('A');
    visitSharedProperties(
        clips, frame, keyTimeOf,
        [&](const SharedPropertyGroup &g) {
            hasher.addTag('G');
            hasher.addString(g.type);
            hasher.addString(g.name);
            hasher.addBool(g.video);
            hasher.addInt(g.clips);
            hasher.addBool(g.applied);
            hasher.addBool(g.enabled);
        },
        [&](const ParamDef &p, double value, bool mixed, bool animated) {
            hasher.addTag('P');
            hasher.addString(p.key);
            hasher.addString(p.label);
            hasher.addDouble(value);
            hasher.addBool(mixed);
            hasher.addBool(animated);
            hasher.addDouble(p.min);
            hasher.addDouble(p.max);
            hasher.addDouble(p.step);
            hasher.addInt(p.decimals);
            hasher.addString(p.suffix);
            hasher.addStringList(p.choices);
            hasher.addDouble(p.defaultValue);
        },
        [&](const SharedPropertyGroup &) {
            hasher.addTag('E');
        });

    // The panel reads the first clip whole (clipData) and every clip's
    // speed (speedInfo); the rest of the others' maps cost 0.5 ms each.
    hasher.addTag('B');
    for (int k = firstClip ? 1 : 0; k < clips.size(); ++k) {
        const Clip *c = clips[k];
        hasher.addDouble(c->speed);
        hasher.addBool(c->reverse);
    }

    // The first clip as Effect Controls reads it: its own values and every
    // effect's, each effect's texts kept between edits (clipPartTexts), so
    // an edit to one of 17 effects doesn't build and write the whole clip
    // again. More than the cards show (the intrinsic effects' values too,
    // which the shared groups above carry anyway), never less.
    hasher.addTag('C');
    const QStringList &parts = cachedClipPartTexts(ids.first().toInt(), frame);
    hasher.addInt(int(parts.size()));
    for (const QString &text : parts)
        hasher.addString(text);

    // Each effect's strings too (a graphic's Align, Font, Bold/Italic,
    // colours, layer name): a string edit left the key as it was, and the
    // panel didn't refetch.
    hasher.addTag('D');
    if (firstClip) {
        hasher.addInt(int(firstClip->effects.size()));
        for (const Effect &e : firstClip->effects) {
            hasher.addInt(int(e.strings.size()));
            for (auto it = e.strings.cbegin(); it != e.strings.cend(); ++it) {
                hasher.addString(it.key());
                hasher.addString(it.value().toString());
            }
        }
    }

    // One video clip (its linked audio aside): its mask cards.
    hasher.addTag('M');
    if (videoCount == 1) {
        visitMaskCards(videoClip, frame, keyTimeOf, [&](const MaskCardFields &card) {
            hasher.addTag('m');
            hasher.addInt(card.effect);
            hasher.addInt(card.slot);
            hasher.addString(card.name);
            hasher.addString(card.effectName);
            hasher.addBool(card.unassigned);
            hasher.addInt(card.shape);
            hasher.addDouble(card.feather);
            hasher.addDouble(card.opacity);
            hasher.addDouble(card.expansion);
            hasher.addInt(card.blend);
            hasher.addBool(card.invert);
            hasher.addBool(card.tracked);
        });
    }

    memo.key = hasher.finish();
    memo.revision = m_revision;
    memo.pluginRevision = m_pluginRevision;
    memo.frame = frameKey;
    memo.ids = ids;
    return memo.key;
}

bool Timeline::setSharedProperty(const QVariantList &ids, const QString &type, const QString &key, double value, qint64 frame)
{
    QList<int> targets;
    for (const QVariant &id : ids)
        if (const Clip *clip = m_state.peek(id.toInt()); clip && (firstEffect(*clip, type) >= 0 || (type == "crop" && clip->video)))
            targets.append(clip->id);
    if (targets.isEmpty())
        return false;
    const EffectDef *def = effects::find(type);
    QString label = key;
    if (def)
        for (const ParamDef &p : def->params)
            if (p.key == key)
                label = p.label;
    return edit(targets.size() > 1 ? tr("Change %1 of %n Clips", "", int(targets.size())).arg(label) : tr("Change %1").arg(label),
                [&](TimelineState &state) {
                    for (const int id : targets) {
                        if (firstEffect(*state.find(id), type) < 0)
                            state.addEffect(id, type);
                        const Clip *clip = state.find(id);
                        const int index = firstEffect(*clip, type);
                        if (index >= 0)
                            state.setParam(id, index, key, value, keyTime(*clip, qBound(clip->start, frame, clip->end() - 1)));
                    }
                });
}

bool Timeline::setSharedAnimated(const QVariantList &ids, const QString &type, const QString &key, bool animated, qint64 frame)
{
    QList<int> targets;
    for (const QVariant &id : ids)
        if (const Clip *clip = m_state.peek(id.toInt()); clip && (firstEffect(*clip, type) >= 0 || (animated && type == "crop" && clip->video)))
            targets.append(clip->id);
    if (targets.isEmpty())
        return false;
    return edit(animated ? tr("Toggle Animation On") : tr("Toggle Animation Off"), [&](TimelineState &state) {
        for (const int id : targets) {
            if (firstEffect(*state.find(id), type) < 0)
                state.addEffect(id, type);
            const Clip *clip = state.find(id);
            const int index = firstEffect(*clip, type);
            if (index >= 0)
                state.setAnimated(id, index, key, animated, keyTime(*clip, qBound(clip->start, frame, clip->end() - 1)));
        }
    });
}

bool Timeline::setSharedEffectEnabled(const QVariantList &ids, const QString &type, bool enabled)
{
    const QList<int> list = idList(ids);
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    return edit(enabled ? tr("Turn On %1").arg(def->name) : tr("Turn Off %1").arg(def->name), [&](TimelineState &state) {
        for (const int id : list)
            if (Clip *clip = state.find(id); clip && state.editable(clip->track))
                if (const int i = firstEffect(*clip, type); i >= 0)
                    clip->effects[i].enabled = enabled;
    });
}

bool Timeline::whiteBalanceColorMode(const QVariantList &ids, const QColor &picked, qint64 frame)
{
    QList<int> targets;
    double temperature = 0, tint = 0;
    for (const QVariant &id : ids)
        if (const Clip *clip = m_state.peek(id.toInt()); clip && firstEffect(*clip, "colorMode") >= 0) {
            if (targets.isEmpty()) {
                // The first clip's pair is what the picked color went through.
                const Effect &e = clip->effects[firstEffect(*clip, "colorMode")];
                const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
                temperature = e.param("temperature", time);
                tint = e.param("tint", time);
            }
            targets.append(clip->id);
        }
    if (targets.isEmpty())
        return false;
    lumetri::colorModeWhiteBalance(picked.redF(), picked.greenF(), picked.blueF(), temperature, tint);
    return edit(tr("White Balance"), [&](TimelineState &state) {
        for (const int id : targets) {
            const Clip *clip = state.find(id);
            const int index = firstEffect(*clip, "colorMode");
            const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
            state.setParam(id, index, "temperature", std::round(temperature * 100) / 100, time);
            state.setParam(id, index, "tint", std::round(tint * 100) / 100, time);
        }
    });
}

bool Timeline::resetSharedProperties(const QVariantList &ids, const QString &type)
{
    // A Properties section's reset: its values back to the defaults on
    // every selected clip, keyframes cleared, as one undo step.
    const EffectDef *def = effects::find(type);
    if (!def)
        return false;
    const QList<int> list = idList(ids);
    return edit(tr("Reset %1").arg(type == "motion" ? tr("Transform") : def->name), [&](TimelineState &state) {
        for (const int id : list) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const int index = firstEffect(*clip, type);
            if (index < 0)
                continue;
            Effect &effect = clip->effects[index];
            for (const ParamDef &p : def->params)
                if (propertyShown(type, p.key))
                    effect.params[p.key] = Param{p.defaultValue, {}};
        }
    });
}

namespace {
// The mask's box in layer pixels and its turn, at `time`.
struct MaskFrame {
    QRectF box;
    double rotation = 0;
    int shape = 0;
    QVector<QPointF> points;
    QVector<QPointF> handles; // pen handles, two per point, or none
    double roundness = 0;
};
MaskFrame maskFrameOf(const Effect &op, double time, QSizeF layer, int slot = 1)
{
    const auto K = [slot](const char *suffix) { return effects::maskKey(slot, QLatin1StringView(suffix)); };
    MaskFrame m;
    m.shape = int(op.param(K("Shape"), time));
    const double w = op.param(K("Width"), time) / 100 * layer.width(), h = op.param(K("Height"), time) / 100 * layer.height();
    m.box = QRectF(op.param(K("X"), time) / 100 * layer.width() - w / 2, op.param(K("Y"), time) / 100 * layer.height() - h / 2, w, h);
    m.rotation = op.param(K("Rotation"), time);
    m.roundness = std::max(0.0, op.param(K("Roundness"), time));
    effects::maskShapeAt(op, slot, time, &m.points, &m.handles);
    if (m.points.size() < 3) {
        m.points = maskshape::defaultPoints();
        m.handles.clear();
    }
    if (m.handles.size() != 2 * m.points.size())
        m.handles.clear();
    return m;
}
}

QVariantMap Timeline::layerGeometry(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || frame < clip->start || frame >= clip->end())
        return {};
    // The Sequence Style's layer is the whole frame.
    if (id == TimelineState::kStyleClip)
        return QVariantMap{{"cx", m_state.width / 2.0}, {"cy", m_state.height / 2.0}, {"w", m_state.width}, {"h", m_state.height},
                           {"rotation", 0.0}, {"ax", 0.0}, {"ay", 0.0}};
    SequenceSet set = scene();
    TimelineState &state = set.sequences[set.root];
    state.keepOnly(id);
    // The Sequence Style would draw over the lone clip.
    state.style.effects.clear();
    if (Clip *copy = state.find(id))
        if (Effect *op = copy->effect("opacity"))
            for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
                op->params[effects::maskKey(slot, QLatin1String("Shape"))] = Param{0, {}};
    RenderOptions options{false};
    // The place alone: decoding the frame (a new decoder each time) was
    // most of a playhead step with a masked clip selected.
    options.layoutOnly = true;
    Compositor compositor(options);
    const FrameLayers layers = compositor.layers(set, frame, 1.0);
    for (int i = layers.layers.size() - 1; i >= 0; --i) {
        const Layer &l = layers.layers[i];
        if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
            return QVariantMap{{"cx", l.center.x()}, {"cy", l.center.y()}, {"w", l.size.width()}, {"h", l.size.height()},
                               {"rotation", l.rotation}, {"ax", l.anchor.x()}, {"ay", l.anchor.y()}};
    }
    return {};
}

namespace {
// The points an ellipse or rectangle becomes when one of its vertices is
// edited: the rectangle's corners as a polygon, the ellipse as eight points
// of a smooth path (four would bow it in between); `shape` gets the kind.
// The vertices shown for it (Premiere's four) are `shown`'s indices.
QVector<QPointF> editablePoints(const MaskFrame &m, int *shape, QVector<int> *shown = nullptr, QVector<QPointF> *handles = nullptr)
{
    if (handles)
        handles->clear();
    if (m.shape == maskshape::Rectangle) {
        *shape = maskshape::Polygon;
        if (shown)
            *shown = {0, 1, 2, 3};
        return maskshape::defaultPoints();
    }
    if (m.shape == maskshape::Ellipse) {
        *shape = maskshape::Bezier;
        if (shown)
            *shown = {0, 2, 4, 6};
        QVector<QPointF> pts;
        for (int i = 0; i < 8; ++i) {
            const double a = -M_PI / 2 + i * M_PI / 4;
            pts.append(QPointF(0.5 * std::cos(a), 0.5 * std::sin(a)));
        }
        return pts;
    }
    *shape = m.shape;
    if (shown) {
        shown->clear();
        for (int i = 0; i < m.points.size(); ++i)
            shown->append(i);
    }
    if (handles && m.points.size() >= 3)
        *handles = m.handles;
    return m.points.size() >= 3 ? m.points : maskshape::defaultPoints();
}

// Handles for every point, made explicit for an edit that needs them: a
// smooth path's own curve (so nothing else moves), a polygon's or
// rectangle's straight corners. The shape becomes a pen path.
void materializeHandles(int *kind, const QVector<QPointF> &pts, QVector<QPointF> *handles)
{
    if (handles->size() != 2 * pts.size())
        *handles = *kind == maskshape::Bezier ? maskshape::smoothHandles(pts) : QVector<QPointF>(2 * pts.size(), QPointF());
    *kind = maskshape::Bezier;
}
}

QVariantMap Timeline::maskOutline(int id, qint64 frame, double w, double h, int effect, int mask) const
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return {};
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0)
        return QVariantMap{{"shape", 0}};
    QVariantList outline, points;
    const QPainterPath path = maskshape::path(m.shape, m.box, m.rotation, 0, m.points, m.handles, m.roundness);
    for (const QPolygonF &polygon : path.toFillPolygons())
        for (const QPointF &p : polygon)
            outline.append(QVariantMap{{"x", p.x() / layer.width()}, {"y", p.y() / layer.height()}});
    {
        // Every shape's vertices, an ellipse's and rectangle's too.
        int kind = 0;
        QVector<int> shown;
        QVector<QPointF> h;
        const QVector<QPointF> rel = editablePoints(m, &kind, &shown, &h);
        // A path's curve handles, as tips in the layer's fractions: its
        // own, or the ones its smooth curve has (a drag makes them its own).
        if (h.isEmpty() && kind == maskshape::Bezier)
            h = maskshape::smoothHandles(rel);
        const QTransform turn = QTransform().translate(m.box.center().x(), m.box.center().y()).rotate(m.rotation);
        const auto toLayer = [&](QPointF r) {
            const QPointF p = turn.map(QPointF(r.x() * m.box.width(), r.y() * m.box.height()));
            return QVariantMap{{"x", p.x() / layer.width()}, {"y", p.y() / layer.height()}};
        };
        for (const int i : shown) {
            QVariantMap point = toLayer(rel[i]);
            if (h.size() == 2 * rel.size()) {
                point.insert("in", toLayer(rel[i] + h[2 * i]));
                point.insert("out", toLayer(rel[i] + h[2 * i + 1]));
                point.insert("corner", h[2 * i].isNull() && h[2 * i + 1].isNull());
            }
            points.append(point);
        }
    }
    return QVariantMap{{"shape", m.shape}, {"outline", outline}, {"points", points}, {"curved", !m.handles.isEmpty() || m.shape == maskshape::Bezier},
                       {"center", QVariantMap{{"x", m.box.center().x() / layer.width()}, {"y", m.box.center().y() / layer.height()}}}};
}

bool Timeline::setMaskShape(int id, qint64 frame, int shape, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || shape < 0 || shape > maskshape::Bezier)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const bool needsPoints = shape >= maskshape::Polygon && maskshape::parsePoints(clip->effects[index].strings.value(K("Points")).toString()).size() < 3;
    return edit(shape == 0 ? tr("Remove Mask") : tr("Create Mask"), [&](TimelineState &state) {
        state.setParam(id, index, K("Shape"), shape, time);
        if (needsPoints)
            effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(maskshape::defaultPoints()));
    });
}

bool Timeline::setMaskPoints(int id, qint64 frame, const QVariantList &list, int shape, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || list.size() < 3)
        return false;
    QVector<QPointF> points, handlesAt;
    bool curved = false;
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        points.append(QPointF(m.value("x").toDouble(), m.value("y").toDouble()));
        // The pen's handles, offsets in the layer's fractions: `hx, hy` the
        // out handle a drag pulled, `ix, iy` the in one (the out mirrored
        // when not given).
        const QPointF out(m.value("hx").toDouble(), m.value("hy").toDouble());
        const QPointF in = m.contains("ix") ? QPointF(m.value("ix").toDouble(), m.value("iy").toDouble()) : -out;
        curved = curved || m.contains("hx");
        handlesAt << in << out;
    }
    QRectF bounds = QPolygonF(points).boundingRect();
    bounds = bounds.adjusted(0, 0, std::max(0.0, 0.001 - bounds.width()), std::max(0.0, 0.001 - bounds.height()));
    QVector<QPointF> rel, relHandles;
    for (const QPointF &p : points)
        rel.append(QPointF((p.x() - bounds.center().x()) / bounds.width(), (p.y() - bounds.center().y()) / bounds.height()));
    if (curved)
        for (const QPointF &h : handlesAt)
            relHandles.append(QPointF(h.x() / bounds.width(), h.y() / bounds.height()));
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    return edit(tr("Mask Path"), [&](TimelineState &state) {
        state.setParam(id, index, K("Shape"), shape >= maskshape::Polygon ? shape : maskshape::Bezier, time);
        state.setParam(id, index, K("X"), bounds.center().x() * 100, time);
        state.setParam(id, index, K("Y"), bounds.center().y() * 100, time);
        state.setParam(id, index, K("Width"), bounds.width() * 100, time);
        state.setParam(id, index, K("Height"), bounds.height() * 100, time);
        state.setParam(id, index, K("Rotation"), 0, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(rel, relHandles));
    });
}

bool Timeline::moveMaskPoint(int id, qint64 frame, int point, double u, double v, double w, double h, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0 || m.box.width() <= 0 || m.box.height() <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> handles;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown, &handles);
    if (point < 0 || point >= shown.size())
        return false;
    // Back through the turn into the box's own fractions; the point's
    // handles are offsets, so they come along.
    const QPointF at = QTransform().rotate(-m.rotation).map(QPointF(u * layer.width(), v * layer.height()) - m.box.center());
    pts[shown[point]] = QPointF(at.x() / m.box.width(), at.y() / m.box.height());
    return edit(tr("Mask Path"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts, handles));
    }, QStringLiteral("maskPoint:%1:%2:%3").arg(id).arg(index).arg(mask));
}

QVariantList Timeline::maskPathKeys(int id, int effect, int mask) const
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return {};
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    QVariantList frames;
    for (const double t : effects::shapeKeyTimes(clip->effects[index].strings.value(effects::maskKey(mask, QLatin1String("Shapes"))).toString()))
        frames.append(clip->frameAt(t));
    return frames;
}

namespace {
// The mask's path at `time` as points (and handles), an ellipse or
// rectangle turned into the path it draws; `kind` the shape it becomes.
QString pathPointsAt(const Effect &fx, int mask, double time, int *kind)
{
    const MaskFrame m = maskFrameOf(fx, time, QSizeF(1000, 1000), mask);
    QVector<QPointF> handles;
    const QVector<QPointF> pts = editablePoints(m, kind, nullptr, &handles);
    if (m.shape == maskshape::Ellipse) {
        // The circle as a smooth pen path, so it keys and draws the same.
        *kind = maskshape::Bezier;
        return maskshape::formatPoints(pts, maskshape::smoothHandles(pts));
    }
    return handles.size() == 2 * pts.size() ? maskshape::formatPoints(pts, handles) : maskshape::formatPoints(pts);
}
}

bool Timeline::setMaskPathAnimated(int id, qint64 frame, bool on, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const Effect &fx = clip->effects[index];
    const QString shapeKey = effects::maskKey(mask, QLatin1String("Shape"));
    const QString shapesKey = effects::maskKey(mask, QLatin1String("Shapes"));
    const double time = keyTime(*clip, frame);
    const bool animated = !fx.strings.value(shapesKey).toString().isEmpty();
    if (animated == on || fx.param(shapeKey, time) < 1)
        return false;
    return edit(on ? tr("Animate Mask Path") : tr("Stop Animating Mask Path"), [&](TimelineState &state) {
        Effect &e = state.find(id)->effects[index];
        if (on) {
            int kind = int(e.param(shapeKey, time));
            const QString points = pathPointsAt(e, mask, time, &kind);
            if (kind != int(e.param(shapeKey, time)))
                state.setParam(id, index, shapeKey, kind, time);
            Effect &after = state.find(id)->effects[index];
            after.strings[effects::maskKey(mask, QLatin1String("Points"))] = points;
            after.strings[shapesKey] = effects::formatShapeKeys({{time, points}});
        } else {
            // Off keeps the path as it is at the playhead.
            QVector<QPointF> pts, handles;
            effects::maskShapeAt(e, mask, time, &pts, &handles);
            e.strings[effects::maskKey(mask, QLatin1String("Points"))] =
                handles.size() == 2 * pts.size() ? maskshape::formatPoints(pts, handles) : maskshape::formatPoints(pts);
            e.strings.remove(shapesKey);
        }
    });
}

bool Timeline::toggleMaskPathKey(int id, qint64 frame, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const QString shapesKey = effects::maskKey(mask, QLatin1String("Shapes"));
    const QString text = clip->effects[index].strings.value(shapesKey).toString();
    if (text.isEmpty())
        return setMaskPathAnimated(id, frame, true, effect, mask);
    const double time = keyTime(*clip, frame);
    QVector<QPair<double, QString>> keys = effects::parseShapeKeys(text);
    const qsizetype before = keys.size();
    keys.removeIf([&](const auto &k) { return std::abs(clip->frameAt(k.first) - double(frame)) < 0.5; });
    if (keys.size() != before) {
        return edit(tr("Delete Mask Path Keyframe"), [&](TimelineState &state) {
            Effect &e = state.find(id)->effects[index];
            if (keys.isEmpty()) {
                // The last key gone: the path stays as it was shown.
                QVector<QPointF> pts, handles;
                effects::maskShapeAt(e, mask, time, &pts, &handles);
                e.strings[effects::maskKey(mask, QLatin1String("Points"))] =
                    handles.size() == 2 * pts.size() ? maskshape::formatPoints(pts, handles) : maskshape::formatPoints(pts);
                e.strings.remove(shapesKey);
            } else {
                e.strings[shapesKey] = effects::formatShapeKeys(keys);
            }
        });
    }
    return edit(tr("Add Mask Path Keyframe"), [&](TimelineState &state) {
        Effect &e = state.find(id)->effects[index];
        QVector<QPointF> pts, handles;
        effects::maskShapeAt(e, mask, time, &pts, &handles);
        effects::setMaskShape(e, mask, time, handles.size() == 2 * pts.size() ? maskshape::formatPoints(pts, handles) : maskshape::formatPoints(pts));
    });
}

bool Timeline::moveMaskPathKey(int id, double fromFrame, double toFrame, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const QString shapesKey = effects::maskKey(mask, QLatin1String("Shapes"));
    QVector<QPair<double, QString>> keys = effects::parseShapeKeys(clip->effects[index].strings.value(shapesKey).toString());
    const double target = std::clamp(std::round(toFrame), double(clip->start), double(clip->end() - 1));
    int moving = -1;
    for (int i = 0; i < keys.size(); ++i) {
        const double at = clip->frameAt(keys[i].first);
        if (std::abs(at - fromFrame) < 0.5)
            moving = i;
        else if (std::abs(at - target) < 0.5)
            return false; // another key is there
    }
    if (moving < 0 || std::abs(clip->frameAt(keys[moving].first) - target) < 0.5)
        return false;
    keys[moving].first = keyTime(*clip, qint64(target));
    std::sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    return edit(tr("Move Mask Path Keyframe"), [&](TimelineState &state) {
        state.find(id)->effects[index].strings[shapesKey] = effects::formatShapeKeys(keys);
    });
}

bool Timeline::insertMaskPoint(int id, qint64 frame, double u, double v, double w, double h, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0 || m.box.width() <= 0 || m.box.height() <= 0)
        return false;
    int kind = 0;
    QVector<QPointF> handles;
    QVector<QPointF> pts = editablePoints(m, &kind, nullptr, &handles);
    const QPointF at = QTransform().rotate(-m.rotation).map(QPointF(u * layer.width(), v * layer.height()) - m.box.center());
    const QPointF rel(at.x() / m.box.width(), at.y() / m.box.height());
    // On a curve the new point splits it where it's clicked, the curve
    // keeping its shape (a smooth path's handles made its own first).
    if (kind == maskshape::Bezier || !handles.isEmpty()) {
        materializeHandles(&kind, pts, &handles);
        int segment = 0;
        double t = 0.5;
        maskshape::nearestOnPath(pts, handles, rel, m.box.size(), &segment, &t);
        const maskshape::Split split = maskshape::splitSegment(pts, handles, segment, t);
        const int next = (segment + 1) % int(pts.size());
        handles[2 * segment + 1] = split.prevOut;
        handles[2 * next] = split.nextIn;
        pts.insert(segment + 1, split.point);
        handles.insert(2 * (segment + 1), split.out);
        handles.insert(2 * (segment + 1), split.in);
        return edit(tr("Add Mask Vertex"), [&](TimelineState &state) {
            if (kind != m.shape)
                state.setParam(id, index, K("Shape"), kind, time);
            effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts, handles));
        });
    }
    // Onto the nearest side, measured in the layer's pixels.
    int best = 0;
    double bestDistance = 1e300;
    for (int i = 0; i < pts.size(); ++i) {
        const QPointF a(pts[i].x() * m.box.width(), pts[i].y() * m.box.height());
        const QPointF b(pts[(i + 1) % pts.size()].x() * m.box.width(), pts[(i + 1) % pts.size()].y() * m.box.height());
        const QPointF p(at);
        const QPointF ab = b - a;
        const double len = QPointF::dotProduct(ab, ab);
        const double t = len > 0 ? std::clamp(QPointF::dotProduct(p - a, ab) / len, 0.0, 1.0) : 0;
        const QPointF d = p - (a + ab * t);
        const double distance = QPointF::dotProduct(d, d);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = i;
        }
    }
    pts.insert(best + 1, rel);
    return edit(tr("Add Mask Vertex"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts));
    });
}

bool Timeline::removeMaskPoint(int id, qint64 frame, int point, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, QSizeF(1000, 1000), mask);
    if (m.shape <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> handles;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown, &handles);
    if (point < 0 || point >= shown.size() || pts.size() <= 3)
        return false;
    pts.removeAt(shown[point]);
    if (handles.size() >= 2 * (shown[point] + 1))
        handles.remove(2 * shown[point], 2);
    return edit(tr("Delete Mask Vertex"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts, handles));
    });
}

bool Timeline::setMaskHandle(int id, qint64 frame, int point, int side, double u, double v, double w, double h, int effect, int mask, int mode)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || (side != 0 && side != 1))
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const QSizeF layer(std::max(1.0, w), std::max(1.0, h));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, layer, mask);
    if (m.shape <= 0 || m.box.width() <= 0 || m.box.height() <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> handles;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown, &handles);
    if (point < 0 || point >= shown.size())
        return false;
    materializeHandles(&kind, pts, &handles);
    const int i = shown[point];
    const QPointF at = QTransform().rotate(-m.rotation).map(QPointF(u * layer.width(), v * layer.height()) - m.box.center());
    const QPointF handle = QPointF(at.x() / m.box.width(), at.y() / m.box.height()) - pts[i];
    QPointF &own = handles[2 * i + side];
    QPointF &other = handles[2 * i + (1 - side)];
    if (mode == 0) {
        // A point broken with Alt stays broken, as in Premiere: its handles
        // aren't in line (on screen), so each one moves alone from then on.
        const QSizeF box = m.box.size();
        const QPointF a(own.x() * box.width(), own.y() * box.height());
        const QPointF b(other.x() * box.width(), other.y() * box.height());
        const double la = std::hypot(a.x(), a.y()), lb = std::hypot(b.x(), b.y());
        if (la > 1e-6 && lb > 1e-6 && (a.x() * b.x() + a.y() * b.y()) / (la * lb) > -0.999)
            mode = 1;
    }
    own = handle;
    if (mode == 2) {
        // Pulled out of the point: both sides alike, as the Pen's drag.
        other = -handle;
    } else if (mode == 0) {
        // A smooth point stays smooth: the other handle turns to stay in
        // line (on screen, so a stretched box doesn't bend it) and keeps
        // its own length. Alt (mode 1) moves this one alone.
        const QSizeF box = m.box.size();
        const QPointF ownPx(own.x() * box.width(), own.y() * box.height());
        const QPointF otherPx(other.x() * box.width(), other.y() * box.height());
        const double ownLength = std::hypot(ownPx.x(), ownPx.y());
        double otherLength = std::hypot(otherPx.x(), otherPx.y());
        if (otherLength < 1e-6)
            otherLength = ownLength;
        if (ownLength > 1e-6) {
            const QPointF turned = -ownPx * (otherLength / ownLength);
            other = QPointF(turned.x() / box.width(), turned.y() / box.height());
        }
    }
    return edit(tr("Mask Path"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts, handles));
    }, QStringLiteral("maskHandle:%1:%2:%3").arg(id).arg(index).arg(mask));
}

bool Timeline::convertMaskPoint(int id, qint64 frame, int point, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const MaskFrame m = maskFrameOf(clip->effects[index], time, QSizeF(1000, 1000), mask);
    if (m.shape <= 0)
        return false;
    int kind = 0;
    QVector<int> shown;
    QVector<QPointF> handles;
    QVector<QPointF> pts = editablePoints(m, &kind, &shown, &handles);
    if (point < 0 || point >= shown.size())
        return false;
    materializeHandles(&kind, pts, &handles);
    const int n = int(pts.size()), i = shown[point];
    if (!handles[2 * i].isNull() || !handles[2 * i + 1].isNull()) {
        // Smooth to corner: both handles drawn in.
        handles[2 * i] = handles[2 * i + 1] = QPointF();
    } else {
        // Corner to smooth: handles along the line through its neighbours,
        // a sixth of the way to each, as a smooth path's would be.
        const QPointF tangent = (pts[(i + 1) % n] - pts[(i - 1 + n) % n]) / 6.0;
        handles[2 * i] = -tangent;
        handles[2 * i + 1] = tangent;
    }
    return edit(tr("Convert Mask Vertex"), [&](TimelineState &state) {
        if (kind != m.shape)
            state.setParam(id, index, K("Shape"), kind, time);
        effects::setMaskShape(state.find(id)->effects[index], mask, time, maskshape::formatPoints(pts, handles));
    });
}

namespace {
// A mask's keys, without "mask" and its number.
const QStringList &maskSuffixes()
{
    static const QStringList list{"Shape", "X", "Y", "Width", "Height", "Rotation", "Feather", "Opacity", "Expansion", "Invert", "Roundness", "Blend"};
    return list;
}
bool maskUsed(const Effect &effect, int slot)
{
    return effect.param(effects::maskKey(slot, QLatin1String("Shape")), 0) >= 1;
}
int freeMask(const Effect &effect)
{
    for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
        if (!maskUsed(effect, slot))
            return slot;
    return 0;
}
// Clears mask `slot` of `effect`: its values and keys go back to the defaults.
void clearMask(Effect &effect, int slot)
{
    for (const QString &suffix : maskSuffixes())
        effect.params.remove(effects::maskKey(slot, QLatin1StringView(suffix.toLatin1())));
    if (slot == 1)
        effect.params["maskShape"] = Param{0, {}};
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Points")));
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Shapes")));
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Name")));
    effect.strings.remove(effects::maskKey(slot, QLatin1String("Track")));
}
}

int Timeline::addMask(int id, qint64 frame, int shape, int effect)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || shape < 1 || shape > maskshape::Bezier)
        return 0;
    const int slot = freeMask(clip->effects[index]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return 0;
    }
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const bool done = edit(tr("Create Mask"), [&](TimelineState &state) {
        Effect &fx = state.find(id)->effects[index];
        clearMask(fx, slot);
        state.setParam(id, index, effects::maskKey(slot, QLatin1String("Shape")), shape, time);
        if (shape >= maskshape::Polygon)
            state.find(id)->effects[index].strings[effects::maskKey(slot, QLatin1String("Points"))] =
                maskshape::formatPoints(maskshape::defaultPoints());
    });
    return done ? slot : 0;
}

namespace {
bool takesMasks(const Effect &effect);
}

int Timeline::unassignedMasks(int id) const
{
    const Clip *clip = m_state.find(id);
    return clip ? firstEffect(*clip, "masks") : -1;
}

bool Timeline::effectTakesMasks(int id, int effect) const
{
    const Clip *clip = m_state.find(id);
    return clip && effect >= 0 && effect < clip->effects.size() && takesMasks(clip->effects[effect]);
}

QVariantMap Timeline::drawMask(int id, int effect, qint64 frame, int shape, const QVariantMap &box)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || !clip->video || shape < 0 || shape > maskshape::Bezier)
        return {};
    int index = effect == -2 ? firstEffect(*clip, "masks") : effect;
    const bool holder = effect == -2 && index < 0;
    if (!holder && (index < 0 || index >= clip->effects.size() || !takesMasks(clip->effects[index])))
        return {};
    const int slot = holder ? 1 : freeMask(clip->effects[index]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return {};
    }
    if (holder)
        index = int(clip->effects.size());
    if (shape == 0 && !holder)
        return {{"effect", index}, {"slot", slot}};
    const double time = keyTime(*clip, qBound(clip->start, frame, clip->end() - 1));
    const bool done = edit(shape == 0 ? tr("Add Masks") : tr("Draw Mask"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (holder)
            c->effects.append(effects::make("masks"));
        if (shape == 0)
            return;
        clearMask(c->effects[index], slot);
        auto set = [&](const char *suffix, double v) {
            state.setParam(id, index, effects::maskKey(slot, QLatin1StringView(suffix)), v, time);
        };
        set("Shape", shape);
        for (const char *k : {"X", "Y", "Width", "Height"}) {
            const QString name = QString::fromLatin1(k).toLower();
            if (box.contains(name))
                set(k, box.value(name).toDouble());
        }
    });
    return done ? QVariantMap{{"effect", index}, {"slot", slot}} : QVariantMap{};
}

QVariantList Timeline::masksOf(int id, int effect) const
{
    QVariantList list;
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return list;
    for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
        if (maskUsed(clip->effects[index], slot))
            list.append(slot);
    return list;
}

int Timeline::maskTrackMethod(int id, int effect, int mask) const
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0)
        return -1;
    bool ok = false;
    const int method = clip->effects[index].strings.value(effects::maskKey(mask, QLatin1String("Track"))).toString().toInt(&ok);
    return ok && masktrack::validMethod(method) ? method : -1;
}

bool Timeline::setMaskTrackMethod(int id, int effect, int mask, int method)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || !masktrack::validMethod(method))
        return false;
    const QString key = effects::maskKey(mask, QLatin1String("Track"));
    return edit(tr("Track Method"), [&](TimelineState &state) { state.find(id)->effects[index].strings[key] = QString::number(method); });
}

QString Timeline::maskName(int id, int effect, int mask) const
{
    const Clip *clip = m_state.find(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    const QString own = index < 0 ? QString() : clip->effects[index].strings.value(effects::maskKey(mask, QLatin1String("Name"))).toString();
    return own.isEmpty() ? tr("Mask (%1)").arg(mask) : own;
}

bool Timeline::renameMask(int id, int effect, int mask, const QString &name)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks)
        return false;
    const QString trimmed = name.trimmed();
    return edit(tr("Rename Mask"), [&](TimelineState &state) {
        QVariantMap &strings = state.find(id)->effects[index].strings;
        if (trimmed.isEmpty() || trimmed == tr("Mask (%1)").arg(mask))
            strings.remove(effects::maskKey(mask, QLatin1String("Name")));
        else
            strings[effects::maskKey(mask, QLatin1String("Name"))] = trimmed;
    });
}

bool Timeline::deleteMask(int id, int effect, int mask)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[index], mask))
        return false;
    return edit(tr("Delete Mask"), [&](TimelineState &state) { clearMask(state.find(id)->effects[index], mask); });
}

bool Timeline::copyMask(int id, int effect, int mask)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[index], mask))
        return false;
    const Effect &fx = clip->effects[index];
    m_maskClipParams.clear();
    m_maskClipStrings.clear();
    m_maskClipType = fx.type;
    m_maskClipSource = *clip;
    for (const QString &suffix : maskSuffixes()) {
        const QString key = effects::maskKey(mask, QLatin1StringView(suffix.toLatin1()));
        m_maskClipParams[suffix] = fx.params.contains(key) ? fx.params.value(key) : Param{fx.param(key, 0), {}};
    }
    for (const char *suffix : {"Points", "Shapes", "Name", "Track"})
        if (const QString key = effects::maskKey(mask, QLatin1StringView(suffix)); fx.strings.contains(key))
            m_maskClipStrings[suffix] = fx.strings.value(key);
    return true;
}

namespace {
// A copied mask's keys moved onto another clip: each keeps its distance from
// the clip's start (they're stored in the source clip's media time).
Param retimedParam(Param param, const Clip &from, const Clip &to)
{
    for (Keyframe &key : param.keys)
        key.time = to.sourceAt(to.start + (from.frameAt(key.time) - from.start));
    return param;
}
}

int Timeline::pasteMask(int id, int effect)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? maskEffect(*clip, effect) : -1;
    if (index < 0 || m_maskClipParams.isEmpty())
        return 0;
    const int slot = freeMask(clip->effects[index]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return 0;
    }
    const auto params = m_maskClipParams;
    const auto strings = m_maskClipStrings;
    const Clip source = m_maskClipSource;
    const bool done = edit(tr("Paste Mask"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        Effect &fx = target->effects[index];
        clearMask(fx, slot);
        for (auto it = params.begin(); it != params.end(); ++it)
            fx.params[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = retimedParam(it.value(), source, *target);
        for (auto it = strings.begin(); it != strings.end(); ++it)
            fx.strings[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = it.value();
    });
    return done ? slot : 0;
}

int Timeline::pasteMaskOnClips(const QVariantList &ids)
{
    if (m_maskClipParams.isEmpty())
        return 0;
    const auto params = m_maskClipParams;
    const auto strings = m_maskClipStrings;
    const QString type = m_maskClipType;
    const Clip source = m_maskClipSource;
    int pasted = 0, full = 0;
    edit(tr("Paste Mask"), [&](TimelineState &state) {
        QSet<int> seen;
        for (const QVariant &v : ids) {
            Clip *c = state.find(v.toInt());
            if (!c || !c->video || seen.contains(c->id))
                continue;
            seen.insert(c->id);
            int index = type.isEmpty() || type == QLatin1String("masks") ? -1 : firstEffect(*c, type);
            if (index < 0)
                index = firstEffect(*c, "masks");
            if (index < 0) {
                c->effects.append(effects::make("masks"));
                index = int(c->effects.size()) - 1;
            }
            Effect &fx = c->effects[index];
            const int slot = freeMask(fx);
            if (slot == 0) {
                ++full;
                continue;
            }
            clearMask(fx, slot);
            for (auto it = params.begin(); it != params.end(); ++it)
                fx.params[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = retimedParam(it.value(), source, *c);
            for (auto it = strings.begin(); it != strings.end(); ++it)
                fx.strings[effects::maskKey(slot, QLatin1StringView(it.key().toLatin1()))] = it.value();
            ++pasted;
        }
    });
    if (full > 0)
        emit message(tr("%n clip(s) had no room for another mask.", nullptr, full));
    return pasted;
}

int Timeline::duplicateMask(int id, int effect, int mask)
{
    // Through the mask clipboard, leaving what was copied there as it was.
    const auto params = m_maskClipParams;
    const auto strings = m_maskClipStrings;
    const Clip source = m_maskClipSource;
    int slot = 0;
    if (copyMask(id, effect, mask)) {
        m_maskClipStrings.remove("Name");
        slot = pasteMask(id, effect);
    }
    m_maskClipParams = params;
    m_maskClipStrings = strings;
    m_maskClipSource = source;
    return slot;
}

namespace {
bool takesMasks(const Effect &effect)
{
    const EffectDef *def = effects::find(effect.type);
    return def && std::any_of(def->params.begin(), def->params.end(), [](const ParamDef &p) { return p.key == QLatin1String("maskShape"); });
}
// Mask `from` of `source` into the free slot `to` of `target`.
void carryMask(const Effect &source, int from, Effect &target, int to)
{
    clearMask(target, to);
    for (const QString &suffix : maskSuffixes()) {
        const QString key = effects::maskKey(from, QLatin1StringView(suffix.toLatin1()));
        target.params[effects::maskKey(to, QLatin1StringView(suffix.toLatin1()))] =
            source.params.contains(key) ? source.params.value(key) : Param{source.param(key, 0), {}};
    }
    for (const char *suffix : {"Points", "Name", "Track"})
        if (const QString key = effects::maskKey(from, QLatin1StringView(suffix)); source.strings.contains(key))
            target.strings[effects::maskKey(to, QLatin1StringView(suffix))] = source.strings.value(key);
}
}

QVariantMap Timeline::moveMask(int id, int effect, int mask, int toEffect)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || effect < 0 || effect >= clip->effects.size() || toEffect < 0 || toEffect >= clip->effects.size() || effect == toEffect
        || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[effect], mask) || !takesMasks(clip->effects[toEffect]))
        return {};
    const int slot = freeMask(clip->effects[toEffect]);
    if (slot == 0) {
        emit message(tr("This effect has %1 masks already.").arg(effects::kMaxMasks));
        return {};
    }
    const bool done = edit(tr("Move Mask"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        const Effect source = c->effects[effect];
        carryMask(source, mask, c->effects[toEffect], slot);
        clearMask(c->effects[effect], mask);
    });
    return done ? QVariantMap{{"effect", toEffect}, {"slot", slot}} : QVariantMap{};
}

QVariantMap Timeline::assignMask(int id, int effect, int mask, const QVariant &target)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || effect < 0 || effect >= clip->effects.size() || mask < 1 || mask > effects::kMaxMasks || !maskUsed(clip->effects[effect], mask))
        return {};
    const QString name = target.toString();
    if (name == QLatin1String("opacity") || name == QLatin1String("blur")) {
        int to = firstEffect(*clip, name);
        if (to >= 0)
            return moveMask(id, effect, mask, to);
        if (name == QLatin1String("opacity"))
            return {};
        // No blur yet: one is added with the mask on it, as one step.
        int added = -1;
        const bool done = edit(tr("Assign Mask to Blur"), [&](TimelineState &state) {
            state.addEffect(id, name);
            Clip *c = state.find(id);
            added = firstEffect(*c, name);
            if (added < 0)
                return;
            const Effect source = c->effects[effect];
            carryMask(source, mask, c->effects[added], 1);
            clearMask(c->effects[effect], mask);
        });
        return done && added >= 0 ? QVariantMap{{"effect", added}, {"slot", 1}} : QVariantMap{};
    }
    bool ok = false;
    const int to = target.toInt(&ok);
    return ok ? moveMask(id, effect, mask, to) : QVariantMap{};
}

int Timeline::objectMaskTarget(qint64 frame) const
{
    int best = 0, bestTrack = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.start > frame || clip.end() <= frame || !m_state.tracks.value(clip.track).video || clip.kind == "transition")
            continue;
        if (m_selection.contains(clip.id))
            return clip.id;
        if (clip.track > bestTrack && firstEffect(clip, "opacity") >= 0) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

QVariantMap Timeline::objectOutline(int id, qint64 frame, double fx, double fy)
{
    const Clip *clip = m_state.peek(id);
    const bool style = id == TimelineState::kStyleClip;
    if (!clip || (!style && !m_state.tracks.value(clip->track).video) || frame < clip->start || frame >= clip->end())
        return {};
    QString problem;
    const QVariantMap values = outlineIn(scene(), id, frame, fx, fy, &problem);
    if (!problem.isEmpty())
        emit message(problem);
    return values;
}

// The clip alone, unmasked, at full opacity: what a click lands on (for
// the Sequence Style, the whole sequence without it). Any thread.
bool Timeline::objectPicture(SequenceSet set, int id, qint64 frame, int side, QImage *picture, ObjectGeometry *geometry)
{
    const bool style = id == TimelineState::kStyleClip;
    TimelineState &state = set.sequences[set.root];
    state.style.effects.clear();
    if (!style)
        state.keepOnly(id);
    if (Clip *copy = state.find(id))
        if (Effect *op = copy->effect("opacity")) {
            op->params["maskShape"] = Param{0, {}};
            op->params["opacity"] = Param{100, {}};
        }
    Compositor compositor(RenderOptions{false});
    const double scale = double(side) / std::max(1, std::max(state.width, state.height));
    const FrameLayers layers = compositor.layers(set, frame, scale);
    const Layer *layer = nullptr;
    Layer whole;
    if (style) {
        whole.size = QSizeF(state.width, state.height);
        whole.center = QPointF(state.width / 2.0, state.height / 2.0);
        layer = &whole;
    } else {
        for (const Layer &l : layers.layers)
            if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
                layer = &l;
    }
    if (!layer || layer->size.isEmpty())
        return false;
    const QSize size(std::max(1, layers.width), std::max(1, layers.height));
    *picture = Compositor::flatten(layers, size);
    geometry->center = layer->center;
    geometry->anchor = layer->anchor;
    geometry->size = layer->size;
    geometry->rotation = layer->rotation;
    geometry->frame = size;
    return !picture->isNull();
}

QVariantMap Timeline::objectMaskValues(const objectmask::Selection &selection, const ObjectGeometry &geometry, int maxPoints,
                                       QString *problem)
{
    const int total = selection.width * selection.height;
    if (total <= 0 || selection.area < std::max(12, total / 2000) || selection.area > total * 0.97) {
        *problem = tr("Object Mask: nothing there stands apart from its surroundings.");
        return {};
    }
    // Its outline, in the layer's own space (unturned, centered on 0), as
    // a polygon mask: the box round it, the points relative to the box.
    const QSize size = geometry.frame;
    const double px = double(size.width()) / selection.width, py = double(size.height()) / selection.height;
    const double turn = -geometry.rotation * M_PI / 180, c = std::cos(turn), sn = std::sin(turn);
    QVector<QPointF> points;
    for (const QPointF &q : objectmask::outline(selection, maxPoints)) {
        const QPointF d = QPointF(q.x() * px, q.y() * py) - geometry.center - geometry.anchor;
        points.append(QPointF(c * d.x() - sn * d.y() + geometry.anchor.x(), sn * d.x() + c * d.y() + geometry.anchor.y()));
    }
    if (points.size() < 3) {
        *problem = tr("Object Mask: nothing there stands apart from its surroundings.");
        return {};
    }
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const QPointF &q : points) {
        x0 = std::min(x0, q.x());
        y0 = std::min(y0, q.y());
        x1 = std::max(x1, q.x());
        y1 = std::max(y1, q.y());
    }
    // Half a sampled pixel out on every side: the trace runs through the
    // edge pixels' centers.
    x0 -= px / 2;
    y0 -= py / 2;
    x1 += px / 2;
    y1 += py / 2;
    const double boxW = std::max(1e-6, x1 - x0), boxH = std::max(1e-6, y1 - y0);
    const QPointF middle((x0 + x1) / 2, (y0 + y1) / 2);
    QVector<QPointF> relative;
    for (const QPointF &q : points)
        relative.append(QPointF((q.x() - middle.x()) / boxW, (q.y() - middle.y()) / boxH));
    return QVariantMap{{"maskShape", maskshape::Polygon},
                       {"maskX", std::round((middle.x() / geometry.size.width() + 0.5) * 1000) / 10},
                       {"maskY", std::round((middle.y() / geometry.size.height() + 0.5) * 1000) / 10},
                       {"maskWidth", std::round(boxW / geometry.size.width() * 1000) / 10},
                       {"maskHeight", std::round(boxH / geometry.size.height() * 1000) / 10},
                       {"maskRotation", 0.0},
                       {"maskPoints", maskshape::formatPoints(relative)}};
}

// objectOutline()'s render and trace, from a copy of the scene (any thread):
// MobileSAM when it is installed, else the color graph cut.
QVariantMap Timeline::outlineIn(SequenceSet set, int id, qint64 frame, double fx, double fy, QString *problem)
{
    const bool model = aimodels::installed("sam") && onnx::available();
    QImage picture;
    ObjectGeometry geometry;
    if (!objectPicture(std::move(set), id, frame, model ? 1024 : 480, &picture, &geometry))
        return {};
    if (model) {
        QString error;
        if (const auto embedding = aiseg::embed(picture, &error)) {
            const QSize maskSize = picture.size().scaled(512, 512, Qt::KeepAspectRatio);
            const aiseg::Selection found = aiseg::select(*embedding, aiseg::Prompt{{aiseg::Point{QPointF(fx, fy), true}}, {}, {}}, maskSize, &error);
            if (!found.mask.isNull())
                return objectMaskValues(objectmask::fromMask(found.mask, QPointF(fx, fy)), geometry, 128, problem);
        }
        // The model failed: the graph cut below, on a smaller picture.
        picture = picture.scaled(picture.size().scaled(480, 480, Qt::KeepAspectRatio), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    const QSize size = picture.size();
    const objectmask::Selection selection = objectmask::select(picture, QPoint(int(fx * size.width()), int(fy * size.height())));
    return objectMaskValues(selection, geometry, 64, problem);
}

QVariantMap Timeline::objectMask(int id, qint64 frame, double fx, double fy)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || id == TimelineState::kStyleClip)
        return {};
    const int index = firstEffect(*clip, "opacity");
    if (index < 0)
        return {};
    return applyObjectMask(id, frame, objectOutline(id, frame, fx, fy));
}

bool Timeline::objectMaskLater(int id, qint64 frame, double fx, double fy)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || id == TimelineState::kStyleClip || firstEffect(*clip, "opacity") < 0 || !m_state.tracks.value(clip->track).video
        || frame < clip->start || frame >= clip->end())
        return false;
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, set = scene(), id, frame, fx, fy] {
        QString problem;
        const QVariantMap values = outlineIn(set, id, frame, fx, fy, &problem);
        QMetaObject::invokeMethod(qApp, [self, id, frame, values, problem] {
            if (!self)
                return;
            if (!problem.isEmpty())
                emit self->message(problem);
            emit self->objectMaskReady(id, self->applyObjectMask(id, frame, values));
        }, Qt::QueuedConnection);
    });
    return true;
}

QVariantMap Timeline::applyObjectMask(int id, qint64 frame, QVariantMap values)
{
    const Clip *clip = m_state.peek(id);
    const int index = clip ? firstEffect(*clip, "opacity") : -1;
    if (index < 0 || values.isEmpty())
        return {};
    const QString outline = values.take("maskPoints").toString();
    const double time = keyTime(*clip, frame);
    const bool done = edit(tr("Object Mask"), [&](TimelineState &state) {
        for (auto it = values.begin(); it != values.end(); ++it)
            state.setParam(id, index, it.key(), it.value().toDouble(), time);
        if (Clip *target = state.find(id))
            target->effects[index].strings["maskPoints"] = outline;
    });
    if (!done)
        return {};
    values.insert("maskPoints", outline);
    return values;
}

int Timeline::addColorAdjustment(int id)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || !clip->video)
        return -1;
    const bool style = id == TimelineState::kStyleClip;
    // The next free number: Adjust 3 after Adjust 1 and 2, whatever was removed.
    int number = 1;
    const QString prefix = style ? tr("Sequence Style %1") : tr("Adjust %1");
    for (const Effect &e : clip->effects)
        if (e.type == "colorMode")
            for (int n = number; n < 100; ++n)
                if (e.strings.value("instanceName").toString() == prefix.arg(n))
                    number = n + 1;
    const int index = int(clip->effects.size());
    const bool done = edit(style ? tr("Add Sequence Style") : tr("Add Adjustment"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        Effect adjustment = effects::make("colorMode");
        adjustment.strings["instanceName"] = prefix.arg(number);
        target->effects.append(adjustment);
    });
    return done ? index : -1;
}

bool Timeline::removeColorAdjustment(int id, int index)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || clip->effects[index].type != "colorMode")
        return false;
    QVector<int> gone = effects::adjustmentMasks(clip->effects, index);
    gone.prepend(index);
    return edit(tr("Remove Adjustment"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (int i = int(gone.size()) - 1; i >= 0; --i)
            target->effects.removeAt(gone[i]);
    });
}

bool Timeline::colorMaskCheck(int id, int adjustment, qint64 *frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || adjustment < 0 || adjustment >= clip->effects.size() || clip->effects[adjustment].type != "colorMode")
        return false;
    if (refuseLevelOperation(id, adjustment, tr("masked")))
        return false;
    if (effects::adjustmentMasks(clip->effects, adjustment).size() >= layerfx::kMaxAdjustMasks) {
        emit message(tr("An Adjustment takes up to %1 masks.").arg(layerfx::kMaxAdjustMasks));
        return false;
    }
    *frame = qBound(clip->start, *frame, clip->end() - 1);
    return true;
}

// The new mask of each kind, from a copy of the scene (any thread: the
// object, HSL and luminance picks render the frame).
bool Timeline::colorMaskFor(const SequenceSet &set, int id, int adjustment, int kind, qint64 frame, double fx, double fy,
                            const QVariantMap &box, Effect &mask, QString &name, QString *problem)
{
    auto set_ = [&](const char *key, double value) { mask.params[key] = Param{value, {}}; };
    mask = effects::make("colorMask");
    if (kind == 1 || kind == 2) {
        name = kind == 1 ? tr("Ellipse Mask") : tr("Rectangle Mask");
        set_("maskShape", kind);
        if (box.contains("w") && box.value("w").toDouble() > 0.01 && box.value("h").toDouble() > 0.01) {
            set_("maskX", (box.value("x").toDouble() + box.value("w").toDouble() / 2) * 100);
            set_("maskY", (box.value("y").toDouble() + box.value("h").toDouble() / 2) * 100);
            set_("maskWidth", box.value("w").toDouble() * 100);
            set_("maskHeight", box.value("h").toDouble() * 100);
        } else if (fx >= 0 && fy >= 0) {
            set_("maskX", fx * 100);
            set_("maskY", fy * 100);
        }
    } else if (kind == 4) {
        // Drawn next in the Program Monitor; until then it covers nothing.
        name = tr("Pen Mask");
        set_("maskShape", 0);
    } else if (kind == 5) {
        name = tr("Object Mask");
        QVariantMap values = outlineIn(set, id, frame, fx, fy, problem);
        if (values.isEmpty())
            return false;
        mask.strings["maskPoints"] = values.take("maskPoints").toString();
        for (auto it = values.begin(); it != values.end(); ++it)
            mask.params[it.key()] = Param{it.value().toDouble(), {}};
    } else if (kind == 6 || kind == 7) {
        name = kind == 6 ? tr("HSL Mask") : tr("Luminance Mask");
        set_("maskKind", kind == 6 ? 1 : 2);
        set_("maskShape", 0);
        // The color the Adjustment sees there: the picture without this
        // Adjustment and the ones after it.
        QColor picked;
        if (fx >= 0 && fy >= 0 && fx <= 1 && fy <= 1) {
            SequenceSet sampled = set;
            TimelineState &state = sampled.sequences[sampled.root];
            state.style.effects.clear();
            if (Clip *copy = state.find(id)) {
                for (int i = int(copy->effects.size()) - 1; i >= adjustment; --i)
                    if (copy->effects[i].type == "colorMode" || copy->effects[i].type == "colorMask")
                        copy->effects.removeAt(i);
            }
            Compositor compositor(RenderOptions{false});
            const QSize size = QSize(state.width, state.height).scaled(480, 480, Qt::KeepAspectRatio);
            const QImage picture = Compositor::flatten(compositor.layers(sampled, frame, double(size.width()) / std::max(1, state.width)), size);
            picked = picture.pixelColor(std::clamp(int(fx * size.width()), 0, size.width() - 1),
                                        std::clamp(int(fy * size.height()), 0, size.height() - 1));
        }
        if (kind == 6) {
            // Skin tones when nothing was picked.
            const double hue = picked.isValid() && picked.hsvHueF() >= 0 ? picked.hsvHueF() * 360 : 25;
            const double sat = picked.isValid() ? picked.hsvSaturationF() * 100 : 40;
            const double lum = picked.isValid() ? (0.2126 * picked.redF() + 0.7152 * picked.greenF() + 0.0722 * picked.blueF()) * 100 : 50;
            set_("hueCenter", std::round(hue));
            set_("hueRange", 40);
            set_("satMin", std::round(std::clamp(sat * 0.4, 0.0, 100.0)));
            set_("satMax", 100);
            set_("lumMin", std::round(std::clamp(lum - 40, 0.0, 100.0)));
            set_("lumMax", std::round(std::clamp(lum + 40, 0.0, 100.0)));
        } else {
            // The highlights when nothing was picked.
            const double lum = picked.isValid() ? (0.2126 * picked.redF() + 0.7152 * picked.greenF() + 0.0722 * picked.blueF()) * 100 : 80;
            set_("lumMin", std::round(std::clamp(lum - 15, 0.0, 100.0)));
            set_("lumMax", std::round(std::clamp(lum + 15, 0.0, 100.0)));
        }
    } else {
        return false;
    }
    return true;
}

int Timeline::insertColorMask(int id, int adjustment, Effect mask, const QString &name)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || adjustment < 0 || adjustment >= clip->effects.size())
        return -1;
    const QVector<int> existing = effects::adjustmentMasks(clip->effects, adjustment);
    int count = 0;
    for (const Effect &e : clip->effects)
        count += e.type == "colorMask";
    mask.strings["instanceName"] = QString("%1 (%2)").arg(name).arg(count + 1, 2, 10, QChar('0'));
    const int at = existing.isEmpty() ? adjustment + 1 : existing.last() + 1;
    const bool done = edit(tr("Add %1").arg(name), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        target->effects.insert(at, mask);
    });
    return done ? at : -1;
}

int Timeline::addColorMask(int id, int adjustment, int kind, qint64 frame, double fx, double fy, const QVariantMap &box)
{
    if (!colorMaskCheck(id, adjustment, &frame))
        return -1;
    Effect mask;
    QString name, problem;
    if (!colorMaskFor(scene(), id, adjustment, kind, frame, fx, fy, box, mask, name, &problem)) {
        if (!problem.isEmpty())
            emit message(problem);
        return -1;
    }
    return insertColorMask(id, adjustment, mask, name);
}

bool Timeline::addColorMaskLater(int id, int adjustment, int kind, qint64 frame, double fx, double fy, const QVariantMap &box)
{
    if (!colorMaskCheck(id, adjustment, &frame))
        return false;
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, set = scene(), id, adjustment, kind, frame, fx, fy, box] {
        Effect mask;
        QString name, problem;
        const bool ok = colorMaskFor(set, id, adjustment, kind, frame, fx, fy, box, mask, name, &problem);
        QMetaObject::invokeMethod(qApp, [self, ok, id, adjustment, kind, mask, name, problem] {
            if (!self)
                return;
            if (!problem.isEmpty())
                emit self->message(problem);
            emit self->colorMaskAdded(id, kind, ok ? self->insertColorMask(id, adjustment, mask, name) : -1);
        }, Qt::QueuedConnection);
    });
    return true;
}

QVariantMap Timeline::matchColor(int id, qint64 frame, const QString &referencePath, bool faces)
{
    if (!m_state.peek(id))
        return {};
    return matchColorIn(scene(), id, frame, referencePath, faces);
}

bool Timeline::matchColorLater(int id, qint64 frame, const QString &referencePath, bool faces)
{
    if (!m_state.peek(id))
        return false;
    QPointer<Timeline> self(this);
    QThreadPool::globalInstance()->start([self, set = scene(), id, frame, referencePath, faces] {
        const QVariantMap values = matchColorIn(set, id, frame, referencePath, faces);
        QMetaObject::invokeMethod(qApp, [self, id, values] {
            if (self)
                emit self->colorMatched(id, values);
        }, Qt::QueuedConnection);
    });
    return true;
}

QVariantMap Timeline::matchColorIn(SequenceSet set, int id, qint64 frame, const QString &referencePath, bool faces)
{
    const QImage reference(referencePath);
    if (reference.isNull())
        return {};
    // The frame as the clip would look without its wheels, so the match
    // replaces them rather than piling on.
    TimelineState &state = set.sequences[set.root];
    if (Clip *copy = state.find(id))
        for (Effect &effect : copy->effects)
            if (effect.type == "lumetri")
                for (const char *key : {"liftX", "liftY", "liftL", "gammaX", "gammaY", "gammaL", "gainX", "gainY", "gainL"})
                    effect.params[key] = Param{0, {}};
    Compositor compositor(RenderOptions{false});
    const QSize size = QSize(state.width, state.height).scaled(480, 480, Qt::KeepAspectRatio);
    const QImage current = Compositor::flatten(compositor.layers(set, frame, double(size.width()) / std::max(1, state.width)), size);
    return colormatch::wheelsToMatch(current, reference, faces);
}

bool Timeline::trackMask(int id, qint64 frame, int direction, bool all, int method, int effect, int mask)
{
    mask = std::clamp(mask, 1, effects::kMaxMasks);
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const Clip *clip = m_state.peek(id);
    if (m_maskTracking || !clip || clip->kind != "media" || clip->path.isEmpty())
        return false;
    const int index = maskEffect(*clip, effect);
    if (index < 0 || clip->effects[index].param(K("Shape"), 0) < 1)
        return false;
    const Effect &op = clip->effects[index];
    frame = qBound(clip->start, frame, clip->end() - 1);
    const double startTime = keyTime(*clip, frame);
    masktrack::Mask start;
    start.x = op.param(K("X"), startTime) / 100;
    start.y = op.param(K("Y"), startTime) / 100;
    start.width = op.param(K("Width"), startTime) / 100;
    start.height = op.param(K("Height"), startTime) / 100;
    start.rotation = op.param(K("Rotation"), startTime);
    // The frames to follow it through, up to the clip's edge: back, forward,
    // or (direction 0, Track bi-directionally) back to the start and then
    // forward to the end, each from where the mask sits now.
    QVector<qint64> back, forward;
    const int limit = all ? 900 : 1;
    if (direction <= 0)
        for (qint64 f = frame - 1; f >= clip->start && back.size() < limit; --f)
            back.append(f);
    if (direction >= 0)
        for (qint64 f = frame + 1; f < clip->end() && forward.size() < limit; ++f)
            forward.append(f);
    if (back.isEmpty() && forward.isEmpty())
        return false;
    if (method == masktrack::kShape)
        return trackShape(id, index, mask, frame, back, forward);
    // #106: Perspective (4-corner planar homography) mask tracking.
    if (method == masktrack::kPerspective) {
        // The path's points are the mask's own: offsets from its box's
        // center in box widths and heights, turned with the box. A box
        // shape (rectangle, ellipse) becomes the polygon of its outline.
        const int shape = int(op.param(K("Shape"), startTime));
        QVector<QPointF> startPoints, startHandles;
        if (shape == maskshape::Polygon || shape == maskshape::Bezier)
            effects::maskShapeAt(op, mask, startTime, &startPoints, &startHandles);
        if (startPoints.size() < 3) {
            startHandles.clear();
            if (shape == maskshape::Ellipse)
                for (int k = 0; k < 64; ++k)
                    startPoints.append(QPointF(0.5 * std::cos(2 * M_PI * k / 64), 0.5 * std::sin(2 * M_PI * k / 64)));
            else
                startPoints = maskshape::defaultPoints();
        }
        if (startHandles.size() != 2 * startPoints.size())
            startHandles.clear();
        const int pathShape = shape == maskshape::Bezier && startPoints.size() >= 3 ? maskshape::Bezier : maskshape::Polygon;
        QVector<double> backTimes, forwardTimes;
        for (const qint64 f : back) backTimes.append(keyTime(*clip, f));
        for (const qint64 f : forward) forwardTimes.append(keyTime(*clip, f));
        const QString path = clip->path;
        const double usPerFrame = 1e6 * m_state.fpsDen / m_state.fpsNum * MediaInfo::interpretation(path);
        m_maskTracking = true;
        m_maskProgress = 0;
        m_maskFrame = frame;
        m_maskCancel = std::make_shared<std::atomic<bool>>(false);
        emit maskTrackingChanged();
        QPointer<Timeline> self(this);
        const auto cancel = m_maskCancel;
        const int sequence = m_active;
        const quint64 project = m_projectSerial;
        const QString effectType = clip->effects[index].type;
        const Effect box = op;
        backgroundPool()->start([self, cancel, id, index, mask, path, usPerFrame, startTime, startPoints, startHandles, back, forward, backTimes,
                                 forwardTimes, sequence, project, effectType, box, K, pathShape] {
            VideoDecoder decoder(path, false);
            const QSize size(480, 480);
            const QImage first = decoder.isOpen() ? decoder.frameAt(qint64(startTime * usPerFrame), size) : QImage();
            // The box at a key time, as a map from mask offsets to picture
            // pixels (the tracker's pictures keep the clip's shape).
            const QSizeF picture = first.isNull() ? QSizeF(1, 1) : QSizeF(first.size());
            auto boxAt = [&](double time) {
                QTransform t;
                t.translate(box.param(K("X"), time) / 100 * picture.width(), box.param(K("Y"), time) / 100 * picture.height());
                t.rotate(box.param(K("Rotation"), time));
                t.scale(box.param(K("Width"), time) / 100 * picture.width(), box.param(K("Height"), time) / 100 * picture.height());
                return t;
            };
            // The corners followed: the points of a four-point path, else the
            // corners of the path's bounds; every point then goes where the
            // plane through them takes it.
            QVector<QPointF> quad = startPoints;
            if (quad.size() != 4) {
                const QRectF bounds = QPolygonF(startPoints).boundingRect();
                quad = {bounds.topLeft(), bounds.topRight(), bounds.bottomRight(), bounds.bottomLeft()};
            }
            const QTransform startBox = boxAt(startTime);
            QPolygonF startQuad;
            QVector<QPointF> startCorners;
            for (const QPointF &q : quad) {
                const QPointF px = startBox.map(q);
                startQuad.append(px);
                startCorners.append(QPointF(px.x() / picture.width(), px.y() / picture.height()));
            }
            QVector<QPair<double, QString>> found;
            int uncertain = 0;
            const double total = std::max<double>(1.0, back.size() + forward.size());
            auto run = [&](const QVector<qint64> &frames, const QVector<double> &times, double done) {
                const auto got = masktrack::trackPerspective(
                    first, startCorners, [&](int i) { return decoder.frameAt(qint64(times[i] * usPerFrame), size); }, int(times.size()),
                    [self, cancel, frames, done, total](double value) {
                        const qint64 reached = frames[qBound(0, int(std::lround(value * frames.size())) - 1, int(frames.size()) - 1)];
                        const double overall = (done + value * frames.size()) / total;
                        QMetaObject::invokeMethod(qApp, [self, overall, reached] {
                            if (self) {
                                self->m_maskProgress = overall;
                                self->m_maskFrame = reached;
                                emit self->maskTrackingChanged();
                            }
                        }, Qt::QueuedConnection);
                        return !cancel->load();
                    });
                for (int i = 0; i < got.size(); ++i) {
                    QPolygonF now;
                    for (const QPointF &c : got[i].corners)
                        now.append(QPointF(c.x() * picture.width(), c.y() * picture.height()));
                    QTransform plane;
                    bool invertible = false;
                    const QTransform toMask = boxAt(times[i]).inverted(&invertible);
                    if (now.size() != 4 || !QTransform::quadToQuad(startQuad, now, plane) || !invertible)
                        continue;
                    // Picture pixels at the start, through the plane, to this
                    // frame's mask offsets.
                    const QTransform step = startBox * plane * toMask;
                    QVector<QPointF> pts, handles;
                    for (const QPointF &p : startPoints)
                        pts.append(step.map(p));
                    for (int h = 0; h < startHandles.size(); ++h)
                        handles.append(step.map(startPoints[h / 2] + startHandles[h]) - pts[h / 2]);
                    uncertain += got[i].uncertain;
                    found.append({times[i], handles.isEmpty() ? maskshape::formatPoints(pts) : maskshape::formatPoints(pts, handles)});
                }
            };
            if (!first.isNull()) {
                if (!back.isEmpty()) run(back, backTimes, 0);
                if (!forward.isEmpty() && !cancel->load()) run(forward, forwardTimes, back.size());
            }
            const QString startText = startHandles.isEmpty() ? maskshape::formatPoints(startPoints) : maskshape::formatPoints(startPoints, startHandles);
            QMetaObject::invokeMethod(qApp, [self, id, index, mask, startTime, startText, found, uncertain, sequence, project, effectType, K,
                                             pathShape] {
                if (!self) return;
                self->m_maskTracking = false;
                emit self->maskTrackingChanged();
                const Clip *now = self->m_state.find(id);
                if (found.isEmpty() || !now || self->m_active != sequence || self->m_projectSerial != project || index >= now->effects.size()
                    || now->effects[index].type != effectType)
                    return;
                // Every key in one go, in one History step: the path as it
                // stands keyed at the start, then each tracked frame's.
                self->edit(tr("Perspective Track Mask"), [&](TimelineState &state) {
                    Clip *c = state.find(id);
                    if (!c || index >= c->effects.size()) return;
                    Effect &fx = c->effects[index];
                    QVector<QPair<double, QString>> keys = effects::parseShapeKeys(fx.strings.value(K("Shapes")).toString());
                    keys.removeIf([&](const auto &k) {
                        return std::abs(k.first - startTime) < 1e-6
                               || std::any_of(found.begin(), found.end(), [&](const auto &f) { return std::abs(f.first - k.first) < 1e-6; });
                    });
                    keys.append({startTime, startText});
                    keys += found;
                    std::sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
                    fx.strings[K("Points")] = startText;
                    fx.strings[K("Shapes")] = effects::formatShapeKeys(keys);
                    state.setParam(id, index, K("Shape"), pathShape, startTime);
                });
                if (uncertain > 0)
                    emit self->message(tr("Perspective track finished with %1 uncertain frame(s) — refine corners and resume.").arg(uncertain));
                emit self->maskTracked(id, int(found.size()));
            }, Qt::QueuedConnection);
        });
        return true;
    }
    QVector<double> backTimes, forwardTimes;
    for (const qint64 f : back)
        backTimes.append(keyTime(*clip, f));
    for (const qint64 f : forward)
        forwardTimes.append(keyTime(*clip, f));
    const QString path = clip->path;
    const double usPerFrame = 1e6 * m_state.fpsDen / m_state.fpsNum * MediaInfo::interpretation(path);
    m_maskTracking = true;
    m_maskProgress = 0;
    m_maskFrame = frame;
    m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    emit maskTrackingChanged();
    QPointer<Timeline> self(this);
    const auto cancel = m_maskCancel;
    const int sequence = m_active;
    const QString effectType = clip->effects[index].type;
    // On the background pool (a new thread per run before), stopped by the
    // cancel token.
    const quint64 project = m_projectSerial;
    backgroundPool()->start([self, cancel, id, index, path, usPerFrame, startTime, back, forward, backTimes, forwardTimes, start, sequence, project,
                             effectType, method, K] {
        VideoDecoder decoder(path, false);
        const QSize size(480, 480);
        const QImage first = decoder.isOpen() ? decoder.frameAt(qint64(startTime * usPerFrame), size) : QImage();
        // (time, mask) for every frame followed.
        QVector<QPair<double, masktrack::Mask>> found;
        // Nothing under the mask to follow, or the frame it was lost at.
        bool weak = false;
        double lostAt = -1;
        const double total = back.size() + forward.size();
        auto run = [&](const QVector<qint64> &frames, const QVector<double> &times, double done) {
            masktrack::Outcome outcome;
            const QVector<masktrack::Mask> got = masktrack::track(
                first, start, [&](int i) { return decoder.frameAt(qint64(times[i] * usPerFrame), size); }, int(times.size()), method,
                [self, cancel, frames, done, total](double value) {
                    const qint64 reached = frames[qBound(0, int(std::lround(value * frames.size())) - 1, int(frames.size()) - 1)];
                    const double overall = (done + value * frames.size()) / total;
                    QMetaObject::invokeMethod(qApp, [self, overall, reached] {
                        if (self) {
                            self->m_maskProgress = overall;
                            self->m_maskFrame = reached;
                            emit self->maskTrackingChanged();
                        }
                    }, Qt::QueuedConnection);
                    return !cancel->load();
                }, &outcome);
            for (int i = 0; i < got.size(); ++i)
                found.append({times[i], got[i]});
            weak = weak || outcome.weakSeed;
            if (outcome.lostAt >= 0 && lostAt < 0)
                lostAt = double(frames[outcome.lostAt]);
        };
        if (!first.isNull()) {
            if (!back.isEmpty())
                run(back, backTimes, 0);
            if (!forward.isEmpty() && !cancel->load())
                run(forward, forwardTimes, back.size());
        }
        QMetaObject::invokeMethod(qApp, [self, id, index, startTime, start, found, method, K, sequence, project, effectType, weak, lostAt] {
            if (!self)
                return;
            self->m_maskTracking = false;
            emit self->maskTrackingChanged();
            // The same sequence, clip and effect it started on: clip ids are
            // per sequence (another tab's clip of the same id isn't this
            // one), and the effects may have been reordered meanwhile.
            const Clip *now = self->m_state.find(id);
            if (weak)
                emit self->message(tr("Nothing under the mask to follow: place it over something with detail."));
            if (found.isEmpty() || !now || self->m_active != sequence || self->m_projectSerial != project || index >= now->effects.size()
                || now->effects[index].type != effectType)
                return;
            if (lostAt >= 0)
                emit self->message(tr("The mask was lost at frame %1: tracked up to there. Move it onto the subject there and track on.")
                                       .arg(qint64(lostAt)));
            const int flags = masktrack::flagsOf(method);
            QStringList keys;
            if (flags & masktrack::TrackPosition)
                keys << K("X") << K("Y");
            if (flags & masktrack::TrackScale)
                keys << K("Width") << K("Height");
            if (flags & masktrack::TrackRotation)
                keys << K("Rotation");
            auto valueOf = [&](const masktrack::Mask &m, const QString &key) {
                return key == K("X") ? m.x * 100 : key == K("Y") ? m.y * 100 : key == K("Width") ? m.width * 100
                       : key == K("Height") ? m.height * 100 : m.rotation;
            };
            self->edit(tr("Track Mask"), [&](TimelineState &state) {
                for (const QString &key : keys) {
                    state.setAnimated(id, index, key, true, startTime);
                    state.setParam(id, index, key, valueOf(start, key), startTime);
                }
                for (const auto &[time, m] : found)
                    for (const QString &key : keys)
                        state.setParam(id, index, key, valueOf(m, key), time);
            });
            emit self->maskTracked(id, int(found.size()));
        }, Qt::QueuedConnection);
    });
    return true;
}

namespace {

// A closed outline as exactly `n` points evenly spaced along it, from its
// topmost point on: every tracked frame's shape then has the same points
// in the same order, so shapes between keys blend and a 1-2-1 pass over
// neighbouring frames calms the model's edge flicker.
QVector<QPointF> resampleClosed(const QVector<QPointF> &points, int n)
{
    const int m = int(points.size());
    if (m < 3)
        return points;
    int top = 0;
    for (int i = 1; i < m; ++i)
        if (points[i].y() < points[top].y() || (points[i].y() == points[top].y() && points[i].x() < points[top].x()))
            top = i;
    QVector<double> along(m + 1, 0);
    for (int i = 0; i < m; ++i) {
        const QPointF d = points[(top + i + 1) % m] - points[(top + i) % m];
        along[i + 1] = along[i] + std::hypot(d.x(), d.y());
    }
    const double total = along[m];
    if (total <= 0)
        return points;
    QVector<QPointF> out;
    out.reserve(n);
    int seg = 0;
    for (int k = 0; k < n; ++k) {
        const double at = total * k / n;
        while (seg < m - 1 && along[seg + 1] < at)
            ++seg;
        const double len = along[seg + 1] - along[seg];
        const double f = len > 0 ? (at - along[seg]) / len : 0;
        const QPointF a = points[(top + seg) % m], b = points[(top + seg + 1) % m];
        out.append(a + (b - a) * f);
    }
    return out;
}

// The mask as the model sees it: filled white on black at `size`, over a
// picture `geometry` describes (objectMaskValues() run backwards).
QImage rasterMask(const MaskFrame &m, const Timeline::ObjectGeometry &geometry, QSize size)
{
    QImage out(size, QImage::Format_Grayscale8);
    out.fill(0);
    const QPainterPath path = maskshape::path(m.shape, m.box, m.rotation, 0, m.points, m.handles, m.roundness);
    // Layer pixels (top-left origin) to the picture: centered, unturned
    // about the anchor, placed at the layer's center, then scaled.
    QTransform t;
    t.scale(double(size.width()) / std::max(1, geometry.frame.width()), double(size.height()) / std::max(1, geometry.frame.height()));
    t.translate(geometry.center.x() + geometry.anchor.x(), geometry.center.y() + geometry.anchor.y());
    t.rotate(geometry.rotation);
    t.translate(-geometry.anchor.x() - geometry.size.width() / 2, -geometry.anchor.y() - geometry.size.height() / 2);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(t);
    painter.fillPath(path, Qt::white);
    return out;
}

int maskArea(const QImage &mask)
{
    int area = 0;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *row = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x)
            area += row[x] > 127;
    }
    return area;
}

}

bool Timeline::trackShape(int id, int index, int mask, qint64 frame, const QVector<qint64> &back, const QVector<qint64> &forward)
{
    if (!aimodels::installed("sam")) {
        emit message(tr("AI Shape tracking needs the MobileSAM model: Preferences > Media Analysis & Transcription > AI Models."));
        return false;
    }
    const Clip *clip = m_state.peek(id);
    const double startTime = keyTime(*clip, frame);
    QVector<double> backTimes, forwardTimes;
    for (const qint64 f : back)
        backTimes.append(keyTime(*clip, f));
    for (const qint64 f : forward)
        forwardTimes.append(keyTime(*clip, f));
    m_maskTracking = true;
    m_maskProgress = 0;
    m_maskFrame = frame;
    m_maskCancel = std::make_shared<std::atomic<bool>>(false);
    emit maskTrackingChanged();
    QPointer<Timeline> self(this);
    const auto cancel = m_maskCancel;
    const int sequence = m_active;
    const QString effectType = clip->effects[index].type;
    const Effect op = clip->effects[index];
    const SequenceSet set = scene();
    // Every write of this run (as it goes, then the smoothed whole) is one
    // step in History.
    const QString mergeKey = QStringLiteral("track:shape:%1:%2:%3:%4").arg(id).arg(index).arg(mask).arg(++m_trackSerial);
    backgroundPool()->start([self, cancel, id, index, mask, frame, startTime, back, forward, backTimes, forwardTimes, sequence, effectType, op, set,
                             mergeKey] {
        constexpr int kSide = 1024, kMaskSide = 512, kPoints = 128;
        QElapsedTimer clock;
        clock.start();
        TrackedShapes found;
        QString problem;
        qint64 lostAt = -1;
        const double total = std::max<qsizetype>(1, back.size() + forward.size());
        int done = 0;
        auto picture = [&set, id](qint64 f, QImage *image, Timeline::ObjectGeometry *geometry) {
            return Timeline::objectPicture(set, id, f, kSide, image, geometry);
        };
        QImage startPicture;
        Timeline::ObjectGeometry startGeometry;
        QImage startMask;
        if (picture(frame, &startPicture, &startGeometry)) {
            const QSize maskSize = startPicture.size().scaled(kMaskSide, kMaskSide, Qt::KeepAspectRatio);
            const MaskFrame m = maskFrameOf(op, startTime, startGeometry.size, mask);
            startMask = rasterMask(m, startGeometry, maskSize);
        }
        // A frame's picture doesn't depend on the frame before it: the next
        // one's is decoded on a thread of its own while this one is
        // embedded and its mask cut. The embedding stays on this thread:
        // one encoder run at a time (on the GPU two would share its memory
        // and time), always from the same thread (a CUDA session sets up
        // per thread). On the GPU the decode is the longer part (about
        // 110 ms against 60 for the embedding of a 1080p frame).
        struct Prepared {
            bool ok = false;
            QImage image;
            Timeline::ObjectGeometry geometry;
        };
        auto prepare = [picture](qint64 f) {
            Prepared p;
            p.ok = picture(f, &p.image, &p.geometry);
            return p;
        };
        // What's found goes on the clip about twice a second, so the mask
        // follows the playhead while tracking (and a cancel keeps it).
        qsizetype posted = 0;
        QElapsedTimer sincePost;
        sincePost.start();
        auto post = [&](bool now) {
            if (found.size() == posted || (!now && sincePost.elapsed() < 500))
                return;
            TrackedShapes part = found.mid(posted);
            posted = found.size();
            sincePost.restart();
            QMetaObject::invokeMethod(qApp, [self, id, index, mask, startTime, part, sequence, effectType, mergeKey] {
                if (self)
                    self->applyTrackedShapes(id, index, mask, startTime, part, sequence, effectType, mergeKey);
            }, Qt::QueuedConnection);
        };
        // One direction from the start: each frame prompted by the last
        // one's box, middle and logits.
        auto run = [&](const QVector<qint64> &frames, const QVector<double> &times) {
            QImage previous = startMask;
            std::vector<float> lowRes;
            int previousArea = maskArea(previous);
            std::future<Prepared> ahead;
            if (!frames.isEmpty())
                ahead = std::async(std::launch::async, prepare, frames[0]);
            for (int i = 0; i < frames.size() && !cancel->load(); ++i) {
                const Prepared current = ahead.get();
                if (i + 1 < frames.size())
                    ahead = std::async(std::launch::async, prepare, frames[i + 1]);
                if (!current.ok)
                    break;
                const std::shared_ptr<const aiseg::Embedding> embedding = aiseg::embed(current.image, &problem);
                if (!embedding)
                    break;
                QPointF middle;
                QRectF box;
                if (!aiseg::maskPrompt(previous, &middle, &box))
                    break;
                const QSize maskSize = current.image.size().scaled(kMaskSide, kMaskSide, Qt::KeepAspectRatio);
                const aiseg::Selection got = aiseg::select(*embedding, aiseg::Prompt{{aiseg::Point{middle, true}}, box, lowRes}, maskSize, &problem);
                const objectmask::Selection piece = got.mask.isNull() ? objectmask::Selection{} : objectmask::fromMask(got.mask, middle);
                // Gone, or suddenly something else (a fifth or five times
                // the size): the object was lost here.
                if (piece.area <= 0 || piece.area < previousArea / 5 || piece.area > previousArea * 5) {
                    lostAt = frames[i];
                    break;
                }
                QString why;
                QVariantMap values = Timeline::objectMaskValues(piece, current.geometry, kPoints, &why);
                if (values.isEmpty()) {
                    lostAt = frames[i];
                    break;
                }
                values["maskPoints"] = maskshape::formatPoints(resampleClosed(maskshape::parsePoints(values.value("maskPoints").toString()), kPoints));
                found.append({times[i], values});
                QImage next(piece.width, piece.height, QImage::Format_Grayscale8);
                for (int y = 0; y < piece.height; ++y) {
                    uchar *row = next.scanLine(y);
                    for (int x = 0; x < piece.width; ++x)
                        row[x] = piece.inside[size_t(y) * piece.width + x] ? 255 : 0;
                }
                previous = next;
                previousArea = piece.area;
                lowRes = got.lowRes;
                post(false);
                const double overall = ++done / total;
                const qint64 reached = frames[i];
                QMetaObject::invokeMethod(qApp, [self, overall, reached] {
                    if (self) {
                        self->m_maskProgress = overall;
                        self->m_maskFrame = reached;
                        emit self->maskTrackingChanged();
                    }
                }, Qt::QueuedConnection);
            }
            // A frame made ahead and not used: wait for it (its thread reads
            // this run's data) before going on.
            if (ahead.valid())
                ahead.wait();
        };
        if (!startMask.isNull() && maskArea(startMask) > 0) {
            run(back, backTimes);
            done = int(back.size());
            if (!cancel->load())
                run(forward, forwardTimes);
        }
        post(true);
        const qsizetype tracked = found.size();
        std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        // A 1-2-1 pass over neighbouring frames (box and points): the
        // model's edges flicker by a pixel or two from frame to frame.
        if (found.size() >= 3) {
            const TrackedShapes raw = found;
            const char *boxKeys[] = {"maskX", "maskY", "maskWidth", "maskHeight"};
            for (int i = 1; i + 1 < raw.size(); ++i) {
                for (const char *key : boxKeys)
                    found[i].second[key] = (raw[i - 1].second.value(key).toDouble() + 2 * raw[i].second.value(key).toDouble()
                                            + raw[i + 1].second.value(key).toDouble()) / 4;
                const QVector<QPointF> a = maskshape::parsePoints(raw[i - 1].second.value("maskPoints").toString());
                const QVector<QPointF> b = maskshape::parsePoints(raw[i].second.value("maskPoints").toString());
                const QVector<QPointF> c = maskshape::parsePoints(raw[i + 1].second.value("maskPoints").toString());
                if (a.size() == b.size() && c.size() == b.size()) {
                    QVector<QPointF> mid(b.size());
                    for (int k = 0; k < b.size(); ++k)
                        mid[k] = (a[k] + 2 * b[k] + c[k]) / 4;
                    found[i].second["maskPoints"] = maskshape::formatPoints(mid);
                }
            }
        }
        if (tracked > 0)
            qInfo("AI Shape tracked %lld frames in %.1f s (%lld ms a frame)", static_cast<long long>(tracked), clock.elapsed() / 1000.0,
                  static_cast<long long>(clock.elapsed() / tracked));
        QMetaObject::invokeMethod(qApp, [self, id, index, mask, startTime, found, sequence, effectType, problem, lostAt, mergeKey] {
            if (!self)
                return;
            self->m_maskTracking = false;
            emit self->maskTrackingChanged();
            if (lostAt >= 0)
                emit self->message(tr("AI Shape tracking lost the object at %1; the frames before it are keyed.").arg(self->timecode(lostAt)));
            else if (found.isEmpty() && !problem.isEmpty())
                emit self->message(problem);
            // The smoothed shapes over the ones written while tracking.
            if (self->applyTrackedShapes(id, index, mask, startTime, found, sequence, effectType, mergeKey))
                emit self->maskTracked(id, int(found.size()));
        }, Qt::QueuedConnection);
    });
    return true;
}

// AI Shape tracking's results on the mask: the shape and its box keyed at
// each tracked frame, the mask as it stood keyed at the start. One History
// step per tracking run (`mergeKey`), however many times it's called.
bool Timeline::applyTrackedShapes(int id, int index, int mask, double startTime, const TrackedShapes &found, int sequence,
                                  const QString &effectType, const QString &mergeKey)
{
    const Clip *now = m_state.peek(id);
    if (found.isEmpty() || !now || m_active != sequence || index >= now->effects.size() || now->effects[index].type != effectType)
        return false;
    const auto K = [mask](const char *suffix) { return effects::maskKey(mask, QLatin1StringView(suffix)); };
    const QStringList boxKeys{K("X"), K("Y"), K("Width"), K("Height")};
    const QStringList names{"maskX", "maskY", "maskWidth", "maskHeight"};
    return edit(tr("Track Mask"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        Effect &fx = target->effects[index];
        // The mask as it stands is the first key; a box mask becomes
        // the polygon of its corners (or the ellipse's outline).
        const QString shapeKey = K("Shape"), pointsKey = K("Points"), shapesKey = K("Shapes");
        const int shape = int(fx.param(shapeKey, startTime));
        QString startPoints = fx.strings.value(pointsKey).toString();
        if (shape == maskshape::Ellipse || shape == maskshape::Rectangle || startPoints.isEmpty()) {
            QVector<QPointF> corners;
            if (shape == maskshape::Ellipse)
                for (int k = 0; k < 64; ++k)
                    corners.append(QPointF(0.5 * std::cos(2 * M_PI * k / 64), 0.5 * std::sin(2 * M_PI * k / 64)));
            else
                corners = maskshape::defaultPoints();
            startPoints = maskshape::formatPoints(corners);
            fx.strings[pointsKey] = startPoints;
        }
        QVector<QPair<double, QString>> keys = effects::parseShapeKeys(fx.strings.value(shapesKey).toString());
        keys.removeIf([&](const auto &k) { return std::any_of(found.begin(), found.end(), [&](const auto &f) { return std::abs(f.first - k.first) < 1e-6; }); });
        if (!std::any_of(keys.begin(), keys.end(), [&](const auto &k) { return std::abs(k.first - startTime) < 1e-6; }))
            keys.append({startTime, startPoints});
        for (const auto &f : found)
            keys.append({f.first, f.second.value("maskPoints").toString()});
        std::sort(keys.begin(), keys.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        fx.strings[shapesKey] = effects::formatShapeKeys(keys);
        state.setParam(id, index, shapeKey, maskshape::Polygon, startTime);
        // The traced shapes stand upright: a turned mask turns back
        // to 0 over the first tracked frame.
        QStringList keyed = boxKeys;
        QStringList named = names;
        if (std::abs(fx.param(K("Rotation"), startTime)) > 1e-6) {
            keyed << K("Rotation");
            named << "maskRotation";
        }
        for (const QString &key : keyed) {
            if (!state.find(id)->effects[index].params.value(key).animated())
                state.setAnimated(id, index, key, true, startTime);
            state.setParam(id, index, key, state.find(id)->effects[index].param(key, startTime), startTime);
        }
        for (const auto &f : found)
            for (int k = 0; k < keyed.size(); ++k)
                state.setParam(id, index, keyed[k], f.second.value(named[k]).toDouble(), f.first);
    }, mergeKey);
}

// Color Mode's rule: only Clip operations are keyframed, masked and
// tracked; a Custom Group's or the Sequence's apply as they stand. Says so
// and is true for a color operation at those levels. (Older projects'
// keyframes and masks there still play.)
bool Timeline::refuseLevelOperation(int id, int index, const QString &what)
{
    if (id != TimelineState::kStyleClip && !TimelineState::isGroupClip(id))
        return false;
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size()
        || (clip->effects[index].type != "colorMode" && clip->effects[index].type != "colorStyle"))
        return false;
    emit message(tr("Only Clip operations can be %1. Move the operation to the Clip level first.").arg(what));
    return true;
}

bool Timeline::setAnimated(int id, int index, const QString &key, bool animated, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    if (animated && refuseLevelOperation(id, index, tr("keyframed")))
        return false;
    const double time = keyTime(*clip, frame);
    return edit(animated ? tr("Toggle Animation On") : tr("Toggle Animation Off"),
                [&](TimelineState &state) { state.setAnimated(id, index, key, animated, time); });
}

bool Timeline::toggleKey(int id, int index, const QString &key, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    if (refuseLevelOperation(id, index, tr("keyframed")))
        return false;
    const double time = keyTime(*clip, frame);
    return edit(tr("Keyframe"), [&](TimelineState &state) { state.toggleKey(id, index, key, time); });
}

bool Timeline::setString(int id, int index, const QString &key, const QString &value)
{
    return edit(tr("Edit Text"), [&](TimelineState &state) { state.setString(id, index, key, value); },
                QString("%1:%2:%3").arg(id).arg(index).arg(key));
}

bool Timeline::setColor(int id, int index, const QString &key, const QString &value, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !QColor::isValidColorName(value))
        return false;
    if (!clip->effects[index].colorAnimated(key))
        return setString(id, index, key, value);
    const double time = keyTime(*clip, frame);
    return edit(tr("Edit Color"), [&](TimelineState &state) {
        if (Clip *c = state.find(id))
            c->effects[index].setColorKey(key, time, QColor(value));
    }, QString("%1:%2:%3:color").arg(id).arg(index).arg(key));
}

bool Timeline::setColorAnimated(int id, int index, const QString &key, bool on, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || clip->effects[index].colorAnimated(key) == on)
        return false;
    const double time = keyTime(*clip, frame);
    return edit(on ? tr("Animate Color") : tr("Stop Animating Color"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c)
            return;
        Effect &e = c->effects[index];
        const QColor now = e.colorAt(key, time);
        if (on) {
            e.setColorKey(key, time, now);
        } else {
            e.clearColorKeys(key);
            e.strings.insert(key, now.name());
        }
    });
}

bool Timeline::removeColorKey(int id, int index, const QString &key, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !clip->effects[index].colorAnimated(key))
        return false;
    const double time = keyTime(*clip, frame);
    return edit(tr("Delete Keyframe"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c)
            return;
        Effect &e = c->effects[index];
        const QColor now = e.colorAt(key, time);
        for (int ch = 0; ch < 3; ++ch) {
            Param &p = e.params[Effect::colorChannel(key, ch)];
            p.keys.removeIf([&](const Keyframe &k) { return std::abs(k.time - time) < 0.5; });
        }
        // The last key gone: the color stays as it was shown, unanimated.
        if (!e.colorAnimated(key)) {
            e.clearColorKeys(key);
            e.strings.insert(key, now.name());
        }
    });
}

QJsonArray Timeline::effectsJson(int id, const QVariantList &indexes) const
{
    QJsonArray list;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return list;
    for (int i = 0; i < clip->effects.size(); ++i) {
        if (!indexes.isEmpty() && !indexes.contains(i))
            continue;
        Effect effect = clip->effects[i];
        for (Param &param : effect.params)
            for (Keyframe &key : param.keys)
                key.time -= clip->in;
        list.append(effectToJson(effect));
    }
    return list;
}

bool Timeline::applyEffects(const QVariantList &ids, const QJsonArray &list, const QString &label,
                            const QString &anchor, double span)
{
    const QList<int> targets = idList(ids);
    if (targets.isEmpty() || list.isEmpty())
        return false;
    return edit(label.isEmpty() ? tr("Apply Preset") : label, [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !state.editable(clip->track))
                continue;
            const double target = keySpan(id);
            const bool fit = span > 0 && target > 0;
            const double factor = fit && anchor == "scale" ? target / span : 1;
            const double shift = fit && anchor == "out" ? target - span : 0;
            for (const QJsonValue value : list) {
                Effect effect = effectFromJson(value.toObject());
                const EffectDef *def = effects::find(effect.type);
                if (!def || def->video != clip->video || (def->layer && clip->kind != "title"))
                    continue;
                for (Param &param : effect.params)
                    for (Keyframe &key : param.keys) {
                        key.time = key.time * factor + shift + clip->in;
                        key.inSpeed /= factor;
                        key.outSpeed /= factor;
                    }
                if (def->intrinsic) {
                    // Motion, Opacity, Volume, Panner: take over the values.
                    if (Effect *existing = clip->effect(effect.type))
                        *existing = effect;
                } else {
                    clip->effects.append(effect);
                }
            }
        }
    });
}

int Timeline::addGraphic(const QJsonArray &layers, qint64 frame, qint64 frames, const QString &name, const QVariantMap &item, int track)
{
    int id = 0;
    const qint64 length = frames > 0 ? frames : std::llround(5 * m_state.fps());
    edit(tr("Insert Graphic"), [&](TimelineState &state) {
        int target = -1;
        if (track >= 0 && state.validTrack(track) && state.tracks[track].video && state.editable(track)) {
            target = track;
        } else {
            target = state.overlayVideoTrack(frame, length, m_videoTarget);
            if (target < 0 && state.addTrack(true))
                target = state.overlayVideoTrack(frame, length, m_videoTarget);
            if (target < 0)
                target = m_videoTarget;
        }
        id = state.placeTitle(frame, target, length, QString());
        Clip *clip = state.find(id);
        if (!clip)
            return;
        clip->effects.removeIf([](const Effect &e) { return effects::isLayer(e.type); });
        int at = 0;
        for (const QJsonValue value : layers) {
            Effect effect = effectFromJson(value.toObject());
            if (effects::isLayer(effect.type))
                clip->effects.insert(at++, effect);
            else if (const EffectDef *def = effects::find(effect.type); def && def->video) {
                if (def->intrinsic) {
                    if (Effect *existing = clip->effect(effect.type))
                        *existing = effect;
                } else {
                    clip->effects.append(effect);
                }
            }
        }
        if (!name.isEmpty())
            clip->name = name.left(60);
        for (auto it = item.begin(); it != item.end(); ++it)
            clip->item.insert(it.key(), it.value());
    });
    if (id)
        setSelection({id});
    return id;
}

bool Timeline::addLayer(int id, const QString &type)
{
    return edit(type == "text" ? tr("New Text Layer") : tr("New Shape Layer"),
                [&](TimelineState &state) { state.addEffect(id, type); });
}

bool Timeline::canSurprise(const QString &type) const
{
    return modernfx::handles(type) || transitions::isModern(type) || type == QLatin1String("dissolve");
}

bool Timeline::surpriseEffect(int id, int index, qint64 frame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const QVariantMap look = modernfx::surprise(clip->effects[index].type, QRandomGenerator::global()->generate());
    return !look.isEmpty() && setParams(id, index, look, frame, tr("Surprise Me"));
}

bool Timeline::surpriseTransition(int id, bool head)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const QVariantMap look = transitions::surprise(head ? clip->transInType : clip->transOutType, QRandomGenerator::global()->generate());
    if (look.isEmpty())
        return false;
    return edit(tr("Surprise Me"), [&](TimelineState &state) {
        for (auto it = look.begin(); it != look.end(); ++it)
            state.setTransitionSetting(id, head, it.key(), it.value());
    });
}

bool Timeline::resetEffect(int id, int index)
{
    return edit(tr("Reset Effect"), [&](TimelineState &state) {
        Clip *clip = state.find(id);
        if (!clip || index < 0 || index >= clip->effects.size() || !state.editable(clip->track))
            return;
        Effect fresh = effects::make(clip->effects[index].type);
        fresh.enabled = clip->effects[index].enabled;
        const Effect &old = clip->effects[index];
        if (old.type == "text")
            fresh.strings["text"] = old.strings.value("text");
        // A renamed instance keeps its name (Adjust 1, a Lumetri's), and a
        // Color panel mask its kind and path.
        if (old.strings.contains("instanceName"))
            fresh.strings["instanceName"] = old.strings.value("instanceName");
        if (old.type == "colorMask") {
            for (const char *key : {"maskKind", "maskShape"})
                fresh.params[key] = Param{old.param(key, 0), {}};
            fresh.strings["maskPoints"] = old.strings.value("maskPoints");
        }
        clip->effects[index] = fresh;
    });
}

QString Timeline::lookPreviewId(int id, qint64 frame, const QString &look) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->path.isEmpty() || look.isEmpty())
        return {};
    const double at = std::clamp(double(frame), double(clip->start), double(qMax(clip->start, clip->end() - 1)));
    const double fps = m_state.fps() > 0 ? m_state.fps() : 30;
    const qint64 us = qint64(std::llround(qMax(0.0, clip->sourceAt(at)) / fps * 1e6));
    // Paths in hex: no URL decoding can split them.
    return QString::number(us) + u'/' + QString::fromLatin1(clip->path.toUtf8().toHex()) + u'/'
           + QString::fromLatin1(look.toUtf8().toHex());
}

qint64 Timeline::nextKey(int id, qint64 frame, bool forward) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return frame;
    qint64 best = forward ? std::numeric_limits<qint64>::max() : -1;
    for (const Effect &effect : clip->effects)
        for (const Param &param : effect.params)
            for (const Keyframe &key : param.keys) {
                // Where the key plays (Time Remapping included, as the band
                // shows it), and only keys inside the clip as trimmed.
                const qint64 at = std::llround(clip->frameAt(key.time));
                if (at < clip->start || at >= clip->end())
                    continue;
                if (forward ? at > frame && at < best : at < frame && at > best)
                    best = at;
            }
    return (best < 0 || best == std::numeric_limits<qint64>::max()) ? frame : best;
}

QTransform Timeline::graphicMotion(const Clip &clip, qint64 frame) const
{
    const double time = keyTime(clip, frame);
    const double W = m_state.width, H = m_state.height;
    const double scale = clip.param("motion", "scale", time, 100) / 100.0;
    const double scaleWidth = clip.param("motion", "uniform", time, 1) >= 0.5 ? scale : clip.param("motion", "scaleWidth", time, 100) / 100.0;
    const QPointF anchor(clip.param("motion", "anchorX", time, 0), clip.param("motion", "anchorY", time, 0));
    const QPointF center = QPointF(W / 2 + clip.param("motion", "x", time, 0), H / 2 + clip.param("motion", "y", time, 0))
                           + Compositor::rollOffset(clip, frame - clip.start, time, QSizeF(W, H)) * scale;
    // Scaled about the center, turned about the anchor (the compositor's order).
    QTransform motion;
    motion.translate(center.x() + anchor.x(), center.y() + anchor.y());
    motion.rotate(clip.param("motion", "rotation", time, 0));
    motion.translate(-anchor.x(), -anchor.y());
    motion.scale(scaleWidth, scale);
    motion.translate(-W / 2, -H / 2);
    return motion;
}

QVariantList Timeline::graphicLayers(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    QVariantList list;
    if (!clip || clip->kind != "title")
        return list;
    const double time = keyTime(*clip, frame);
    const double W = m_state.width, H = m_state.height;
    const double clipScale = clip->param("motion", "scale", time, 100) / 100.0;
    const double clipRotation = clip->param("motion", "rotation", time, 0);
    const QTransform motion = graphicMotion(*clip, frame);
    const QVector<Effect> pinned = Compositor::pinLayers(clip->effects, time, QSizeF(W, H));
    for (int i = 0; i < pinned.size(); ++i) {
        const Effect &e = pinned[i];
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        const QRectF box = Compositor::layerBox(e, time);
        const double layerScale = e.param("scale", time) / 100.0;
        QTransform local;
        local.translate(W / 2 + e.param("x", time), H / 2 + e.param("y", time));
        local.rotate(e.param("rotation", time));
        local.scale(layerScale, layerScale);
        const QPointF center = motion.map(local.map(box.center()));
        list.append(QVariantMap{{"index", i}, {"type", e.type}, {"text", e.strings.value("text").toString()},
                                {"cx", center.x()}, {"cy", center.y()},
                                {"w", box.width() * layerScale * clipScale}, {"h", box.height() * layerScale * clipScale},
                                {"rotation", e.param("rotation", time) + clipRotation},
                                {"fontSize", qMax(1.0, e.param("size", time)) * layerScale * clipScale},
                                {"font", e.strings.value("font", "Noto Sans").toString()},
                                {"weight", e.strings.value("weight", "Bold").toString()},
                                {"italic", e.strings.value("style").toString() == "Italic"},
                                {"align", e.strings.value("align", "Center").toString()},
                                {"paragraph", e.type == QLatin1String("text") && e.param("boxWidth", time) > 0},
                                {"color", e.strings.value("color", "#ffffff").toString()}});
    }
    return list;
}

int Timeline::pictureClipAt(qint64 frame, double x, double y, bool fitToFrame) const
{
    int best = 0, bestTrack = -1;
    for (const Clip &clip : m_state.clips) {
        if (clip.start > frame || clip.end() <= frame || clip.track <= bestTrack || clip.kind == "transition"
            || !m_state.tracks.value(clip.track).video || m_state.tracks.value(clip.track).hidden || !clip.enabled)
            continue;
        const QVariantMap b = clipBounds(clip.id, frame, fitToFrame);
        if (!b.value("valid").toBool())
            continue;
        // Into the box's own frame: about the anchor, then unturned.
        const double ax = b.value("ax").toDouble(), ay = b.value("ay").toDouble();
        const double a = qDegreesToRadians(b.value("rotation").toDouble());
        const double px = b.value("cx").toDouble() + ax, py = b.value("cy").toDouble() + ay; // the pivot
        const double dx = x - px, dy = y - py;
        const double lx = std::cos(-a) * dx - std::sin(-a) * dy + ax, ly = std::sin(-a) * dx + std::cos(-a) * dy + ay;
        // A graphic is picked on what it draws, not its whole frame.
        const bool hugs = b.contains("bw");
        const double bx = b.value("bx").toDouble(), by = b.value("by").toDouble();
        const double bw = b.value(hugs ? "bw" : "w").toDouble(), bh = b.value(hugs ? "bh" : "h").toDouble();
        if (std::abs(lx - bx) <= bw / 2 && std::abs(ly - by) <= bh / 2) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

QVariantMap Timeline::clipBounds(int id, qint64 frame, bool fitToFrame, int effect) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return {};
    const double time = keyTime(*clip, frame);
    QSizeF native;
    if (clip->kind == "title" || clip->kind == "matte" || clip->kind == "black" || clip->kind == "bars" || clip->kind == "hdBars" || clip->kind == "leader"
        || clip->kind == "adjustment") {
        // Graphics and generated items fill the frame; Motion moves the lot.
        native = QSizeF(m_state.width, m_state.height);
        fitToFrame = false;
    } else if (clip->kind == "sequence") {
        const int index = entryIndex(clip->sequenceId);
        if (index >= 0)
            native = QSizeF(m_sequences[index].state.width, m_sequences[index].state.height);
        fitToFrame = true;
    } else {
        native = MediaInfo::knownDisplaySize(clip->path);
        if (clip->fit >= 0)
            fitToFrame = clip->fit == 1;
    }
    if (native.isEmpty())
        native = QSizeF(m_state.width, m_state.height);
    const double fit = fitToFrame ? qMin(m_state.width / native.width(), m_state.height / native.height()) : 1.0;
    const double scale = clip->param("motion", "scale", time, 100) / 100.0;
    // Uniform Scale off: Scale is the height, Scale Width the width.
    const bool uniform = clip->param("motion", "uniform", time, 1) >= 0.5;
    const double scaleWidth = uniform ? scale : clip->param("motion", "scaleWidth", time, 100) / 100.0;
    // A Transform effect's own box: on top of Motion's (the effects before
    // it that move the layer are Motion's job here, as Premiere draws it).
    if (effect >= 0 && effect < clip->effects.size() && clip->effects[effect].type == QLatin1String("transform")) {
        const Effect &t = clip->effects[effect];
        const double ts = t.param("scale", time) / 100.0;
        return {{"valid", true},
                {"start", clip->start},
                {"end", clip->end()},
                {"cx", m_state.width / 2.0 + clip->param("motion", "x", time, 0) + t.param("x", time)},
                {"cy", m_state.height / 2.0 + clip->param("motion", "y", time, 0) + t.param("y", time)},
                {"w", native.width() * fit * scaleWidth * ts},
                {"h", native.height() * fit * scale * ts},
                {"rotation", t.param("rotation", time)},
                {"rotationBase", clip->param("motion", "rotation", time, 0)},
                {"scale", ts * 100},
                {"scaleWidth", ts * 100},
                {"uniform", true},
                {"x", t.param("x", time)},
                {"y", t.param("y", time)},
                {"ax", t.param("anchorX", time)},
                {"ay", t.param("anchorY", time)},
                {"transformEffect", true},
                {"motionIndex", effect}};
    }
    QVariantMap bounds{{"valid", true},
            {"start", clip->start},
            {"end", clip->end()},
            {"cx", m_state.width / 2.0 + clip->param("motion", "x", time, 0)},
            {"cy", m_state.height / 2.0 + clip->param("motion", "y", time, 0)},
            {"w", native.width() * fit * scaleWidth},
            {"h", native.height() * fit * scale},
            {"rotation", clip->param("motion", "rotation", time, 0)},
            {"scale", scale * 100},
            {"scaleWidth", scaleWidth * 100},
            {"uniform", uniform},
            {"x", clip->param("motion", "x", time, 0)},
            {"y", clip->param("motion", "y", time, 0)},
            {"ax", clip->param("motion", "anchorX", time, 0)},
            {"ay", clip->param("motion", "anchorY", time, 0)},
            {"motionIndex", [clip] { for (int i = 0; i < clip->effects.size(); ++i) if (clip->effects[i].type == "motion") return i; return -1; }()}};
    // A graphic's box hugs what it draws (every layer's box, a credit roll's
    // offset with it), not the whole frame its layers sit in.
    if (clip->kind == "title") {
        const QSizeF frameSize(m_state.width, m_state.height);
        QRectF content;
        for (const Effect &e : Compositor::pinLayers(clip->effects, time, frameSize))
            if (e.enabled && effects::isLayer(e.type))
                content = content.united(Compositor::layerFrameRect(e, time));
        if (content.isValid()) {
            const QPointF offset = content.center() + Compositor::rollOffset(*clip, frame - clip->start, time, frameSize);
            bounds.insert("bx", offset.x() * scaleWidth);
            bounds.insert("by", offset.y() * scale);
            bounds.insert("bw", content.width() * scaleWidth);
            bounds.insert("bh", content.height() * scale);
        }
    }
    return bounds;
}

QVariant Timeline::clipBoundsIfChanged(int id, qint64 frame, bool fitToFrame, const QVariantMap &previous, int effect) const
{
    const QVariantMap next = clipBounds(id, frame, fitToFrame, effect);
    // From script, numbers come back as doubles: compare as numbers.
    bool same = next.size() == previous.size();
    for (auto it = next.cbegin(); same && it != next.cend(); ++it) {
        const auto was = previous.constFind(it.key());
        same = was != previous.cend()
               && (it->typeId() == QMetaType::Bool ? was->toBool() == it->toBool() : was->toDouble() == it->toDouble());
    }
    return same ? QVariant::fromValue(nullptr) : QVariant(next);
}

double Timeline::bandFromValue(bool video, double value)
{
    // Opacity is linear; volume maps -60..+15 dB onto the band like Premiere,
    // 0 dB sitting a little above the middle.
    return video ? qBound(0.0, value / 100.0, 1.0) : qBound(0.0, (value + 60) / 75.0, 1.0);
}

double Timeline::valueFromBand(bool video, double band)
{
    band = qBound(0.0, band, 1.0);
    if (video)
        return band * 100;
    const double db = band * 75 - 60;
    return db <= -59.5 ? -96 : db;
}

Timeline::BandTarget Timeline::bandTarget(const Clip &clip) const
{
    BandTarget t;
    // A parameter the clip picked (Show Clip Keyframes on its fx badge),
    // else the one its track picked for all its clips (the last effect of
    // that type that has it).
    // Most clips pick none: no map copy then (this runs per band read).
    static const QString bandParamKey = QStringLiteral("bandParam");
    const auto pickedIt = clip.item.constFind(bandParamKey);
    const QVariantMap picked = pickedIt != clip.item.constEnd() ? pickedIt->toMap() : QVariantMap();
    int index = picked.value("index", -1).toInt();
    QString key = picked.value("key").toString();
    // Time Remapping, picked on the clip (it isn't one of its effects).
    if (index == BandTimeRemap && clip.video)
        return {"timeRemap", "speed", "speed"};
    const QString &trackMode = m_state.validTrack(clip.track) ? m_state.tracks.at(clip.track).keyframes : QString();
    if (!(index >= 0 && index < clip.effects.size() && clip.effects[index].params.contains(key))
        && trackMode.startsWith(QLatin1String("fx:"))) {
        const qsizetype slash = trackMode.indexOf('/');
        const QStringView type = QStringView(trackMode).mid(3, slash - 3);
        key = trackMode.mid(slash + 1);
        index = -1;
        for (int i = 0; i < clip.effects.size(); ++i)
            if (clip.effects[i].type == type && clip.effects[i].params.contains(key))
                index = i;
    }
    if (index >= 0 && index < clip.effects.size() && clip.effects[index].params.contains(key)) {
        const Effect &effect = clip.effects[index];
        t = {effect.type, key, "param", index};
        double lo = 0, hi = 1;
        if (const EffectDef *def = effects::find(effect.type)) {
            for (const ParamDef &p : def->params)
                if (p.key == key) {
                    lo = p.min;
                    hi = p.max;
                }
        }
        // A wide range (Position, Rotation) would leave the line flat: the
        // band then spans the values in use, with room either side.
        if (hi - lo > 1000) {
            const Param &param = *effect.params.constFind(key); // present: checked above
            double a = param.value, b = param.value;
            for (const Keyframe &k : param.keys) {
                a = std::min(a, k.value);
                b = std::max(b, k.value);
            }
            const double pad = std::max(10.0, (b - a) * 0.25);
            const double l = std::max(lo, a - pad), h = std::min(hi, b + pad);
            lo = l;
            hi = h;
        }
        t.lo = lo;
        t.hi = hi > lo ? hi : lo + 1;
        return t;
    }
    if (clip.video && m_state.validTrack(clip.track) && m_state.tracks[clip.track].keyframes == "timeRemap") {
        t = {"timeRemap", "speed", "speed"};
    } else if (clip.video) {
        t = {"opacity", "opacity", "opacity"};
    } else {
        t = {"volume", "level", "volume"};
    }
    return t;
}

// Speed on the band is logarithmic: 1% at the bottom, 100% two thirds up,
// 1000% at the top.
double Timeline::BandTarget::toBand(double value) const
{
    if (kind == "param")
        return qBound(0.0, (value - lo) / (hi - lo), 1.0);
    if (kind == "speed")
        return qBound(0.0, std::log10(qMax(1.0, value)) / 3.0, 1.0);
    return bandFromValue(kind == "opacity", value);
}

double Timeline::BandTarget::fromBand(double band) const
{
    if (kind == "param")
        return lo + qBound(0.0, band, 1.0) * (hi - lo);
    if (kind == "speed")
        return std::round(std::pow(10.0, qBound(0.0, band, 1.0) * 3.0) * 10) / 10;
    return valueFromBand(kind == "opacity", band);
}

bool Timeline::setBand(int id, double value, qint64 frame, bool addKey)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const BandTarget target = bandTarget(*clip);
    const QString type = target.type, key = target.key;
    int index = target.index;
    if (index < 0)
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == type)
                index = i;
    if (index < 0)
        return false;
    const double time = keyTime(*clip, frame);
    const double v = target.fromBand(value);
    const bool animated = clip->effects[index].params.value(key).animated();
    // A Speed key, as Premiere's: the speed steps there (a Hold key), the
    // stretch before keeping the speed it had (a key at the clip's start).
    if (addKey && target.kind == QLatin1String("speed")) {
        const double head = clip->sourceAt(double(clip->start));
        return edit(tr("Time Remapping"), [&](TimelineState &state) {
            Param &param = state.find(id)->effects[index].params[key];
            if (param.keys.isEmpty())
                param.keys.append(Keyframe{head, param.value, 1});
            param.setKey(time, v, 1);
        });
    }
    return edit(target.kind == "speed" ? tr("Time Remapping") : target.kind == "param" ? tr("Keyframe") : clip->video ? tr("Opacity") : tr("Volume"), [&](TimelineState &state) {
        if (addKey && !animated)
            state.setAnimated(id, index, key, true, time);
        if (addKey || animated) {
            Param &param = state.find(id)->effects[index].params[key];
            param.setKey(time, v);
        } else {
            state.setParam(id, index, key, v, time);
        }
    }, addKey ? QString() : QString("band:%1").arg(id));
}

bool Timeline::moveBandKey(int id, double fromFrame, double toFrame, double value)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const BandTarget target = bandTarget(*clip);
    if (target.index >= 0)
        return moveKey(id, target.index, target.key, fromFrame, toFrame, target.fromBand(value));
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == target.type)
            return moveKey(id, i, target.key, fromFrame, toFrame, target.fromBand(value));
    return false;
}

bool Timeline::setClipBand(int id, int index, const QString &key)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const bool remap = index == BandTimeRemap && key == QLatin1String("speed") && clip->video && clip->kind == QLatin1String("media");
    if (!key.isEmpty() && !remap && (index < 0 || index >= clip->effects.size() || !clip->effects[index].params.contains(key)))
        return false;
    return edit(tr("Show Clip Keyframes"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (key.isEmpty())
            c->item.remove("bandParam");
        else
            c->item["bandParam"] = QVariantMap{{"index", index}, {"key", key}};
    });
}

QVariantList Timeline::trackBandChoices(int track) const
{
    QVariantList out;
    if (!m_state.validTrack(track))
        return out;
    const QString &mode = m_state.tracks.at(track).keyframes;
    QSet<QString> seen;
    for (const Clip &clip : m_state.clips) {
        if (clip.track != track)
            continue;
        for (const Effect &effect : clip.effects) {
            if (seen.contains(effect.type))
                continue;
            const EffectDef *def = effects::find(effect.type);
            if (!def)
                continue;
            QVariantList params;
            for (const ParamDef &p : def->params) {
                // As bandChoices: numbers that key on a line.
                if (!p.animatable || !p.choices.isEmpty() || p.max - p.min <= 1 || p.key.startsWith("mask") || !effect.params.contains(p.key))
                    continue;
                const QString spec = "fx:" + effect.type + '/' + p.key;
                params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"spec", spec}, {"shown", mode == spec}});
            }
            seen.insert(effect.type);
            if (!params.isEmpty())
                out.append(QVariantMap{{"name", def->name}, {"type", effect.type}, {"params", params}});
        }
    }
    return out;
}

QVariantMap Timeline::bandOf(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    const BandTarget target = bandTarget(*clip);
    int index = target.index;
    if (index < 0)
        for (int i = 0; i < clip->effects.size(); ++i)
            if (clip->effects[i].type == target.type)
                index = i;
    return {{"effect", index}, {"key", target.key}, {"kind", target.kind}};
}

QVariantList Timeline::bandChoices(int id) const
{
    QVariantList out;
    const Clip *clip = m_state.find(id);
    if (!clip)
        return out;
    const BandTarget shown = bandTarget(*clip);
    for (int i = 0; i < clip->effects.size(); ++i) {
        const Effect &effect = clip->effects[i];
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        QVariantList params;
        for (const ParamDef &p : def->params) {
            // Numbers only (menus and switches don't keyframe on a line);
            // a mask's own rows stay in Effect Controls.
            if (!p.animatable || !p.choices.isEmpty() || p.max - p.min <= 1 || p.key.startsWith("mask") || !effect.params.contains(p.key))
                continue;
            const bool on = shown.kind == "param" ? (shown.index == i && shown.key == p.key) : (effect.type == shown.type && p.key == shown.key);
            params.append(QVariantMap{{"key", p.key}, {"label", p.label}, {"shown", on}});
        }
        if (!params.isEmpty())
            out.append(QVariantMap{{"index", i}, {"name", def->name}, {"type", effect.type}, {"params", params}});
    }
    // Time Remapping's speed, as the track header offers it.
    if (clip->video && clip->kind == QLatin1String("media"))
        out.append(QVariantMap{{"index", BandTimeRemap}, {"name", tr("Time Remapping")}, {"type", "timeRemap"},
                               {"params", QVariantList{QVariantMap{{"key", "speed"}, {"label", tr("Speed")}, {"shown", shown.kind == QLatin1String("speed")}}}}});
    return out;
}

bool Timeline::moveKey(int id, int index, const QString &key, double fromFrame, double toFrame, double value)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const double from = clip->sourceAt(fromFrame);
    const double to = clip->sourceAt(qBound(double(clip->start), toFrame, double(clip->end() - 1)));
    return edit(tr("Move Keyframe"), [&](TimelineState &state) { state.moveKey(id, index, key, from, to, value); },
                QString("movekey:%1:%2:%3").arg(id).arg(index).arg(key));
}

double Timeline::moveKeys(const QVariantList &keys, double delta)
{
    struct Move { int id, index; QString key; double frame; };
    QVector<Move> moves;
    for (const QVariant &entry : keys) {
        const QVariantMap k = entry.toMap();
        const Clip *clip = m_state.peek(k.value("clipId").toInt());
        if (!clip)
            continue;
        const double frame = k.value("frame").toDouble();
        delta = qBound(double(clip->start) - frame, delta, double(clip->end() - 1) - frame);
        moves.append({clip->id, k.value("index").toInt(), k.value("key").toString(), frame});
    }
    delta = std::round(delta);
    if (moves.isEmpty() || delta == 0)
        return 0;
    // Move the keys furthest along first so none lands on one still waiting.
    std::sort(moves.begin(), moves.end(), [delta](const Move &a, const Move &b) {
        return delta > 0 ? a.frame > b.frame : a.frame < b.frame;
    });
    const bool done = edit(moves.size() > 1 ? tr("Move Keyframes") : tr("Move Keyframe"), [&](TimelineState &state) {
        for (const Move &m : moves) {
            const Clip *clip = state.find(m.id);
            if (!clip || m.index < 0 || m.index >= clip->effects.size())
                continue;
            const double from = clip->sourceAt(m.frame);
            const double to = clip->sourceAt(m.frame + delta);
            const auto &params = clip->effects[m.index].params;
            if (!params.contains(m.key))
                continue;
            double value = 0;
            bool found = false;
            for (const Keyframe &key : params[m.key].keys)
                if (std::abs(key.time - from) < 0.5) {
                    value = key.value;
                    found = true;
                    break;
                }
            if (found)
                state.moveKey(m.id, m.index, m.key, from, to, value);
        }
    });
    return done ? delta : 0;
}

bool Timeline::setKeyInterpolation(int id, int index, const QString &key, double frame, int interpolation)
{
    const Clip *clip = m_state.peek(id);
    if (!clip)
        return false;
    const double time = clip->sourceAt(frame);
    return edit(tr("Keyframe Interpolation"),
                [&](TimelineState &state) { state.setKeyInterpolation(id, index, key, time, interpolation); });
}

bool Timeline::pasteKeys(int id, const QVariantList &keys, qint64 atFrame)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || keys.isEmpty())
        return false;
    int pasted = 0;
    const bool done = edit(tr("Paste Keyframes"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            const QString type = k.value("type").toString(), key = k.value("key").toString();
            int index = k.value("index").toInt();
            if (index < 0 || index >= target->effects.size() || target->effects[index].type != type) {
                index = -1;
                for (int i = 0; i < target->effects.size(); ++i)
                    if (target->effects[i].type == type) {
                        index = i;
                        break;
                    }
            }
            if (index < 0)
                continue;
            Effect &effect = target->effects[index];
            const EffectDef *def = effects::find(effect.type);
            const ParamDef *param = nullptr;
            if (def)
                for (const ParamDef &p : def->params)
                    if (p.key == key)
                        param = &p;
            if (!param || !param->animatable)
                continue;
            const double frame = qBound(double(target->start), double(atFrame) + k.value("offset").toDouble(), double(target->end() - 1));
            const double time = target->sourceAt(frame);
            Param &value = effect.params[key];
            value.setKey(time, qBound(param->min, k.value("value").toDouble(), param->max));
            value.setInterpolation(time, k.value("interpolation").toInt());
            ++pasted;
        }
    });
    if (done && pasted == 0)
        emit message(tr("None of the copied keyframes fit this clip's effects."));
    return done && pasted > 0;
}

bool Timeline::deleteKeys(int id, const QVariantList &keys)
{
    const Clip *clip = m_state.peek(id);
    if (!clip || keys.isEmpty())
        return false;
    return edit(tr("Clear Keyframes"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const QVariant &entry : keys) {
            const QVariantMap k = entry.toMap();
            const int index = k.value("index").toInt();
            if (index < 0 || index >= target->effects.size())
                continue;
            auto it = target->effects[index].params.find(k.value("key").toString());
            if (it == target->effects[index].params.end())
                continue;
            const double time = target->sourceAt(k.value("frame").toDouble());
            Param &param = *it;
            for (int i = 0; i < param.keys.size(); ++i)
                if (std::abs(param.keys[i].time - time) < 0.5) {
                    const double held = param.keys[i].value;
                    param.keys.removeAt(i);
                    if (param.keys.isEmpty())
                        param.value = held;
                    break;
                }
        }
    });
}

QVariantMap Timeline::motionPath(int id) const
{
    const Clip *clip = m_state.find(id);
    const Effect *motion = clip ? clip->effect("motion") : nullptr;
    if (!motion || (!motion->params.value("x").animated() && !motion->params.value("y").animated()))
        return {};
    const Param px = motion->params.value("x"), py = motion->params.value("y");
    QVariantList points;
    const int samples = int(std::clamp<qint64>(clip->duration, 2, 240));
    for (int i = 0; i < samples; ++i) {
        const double frame = clip->start + double(i) / (samples - 1) * (clip->duration - 1);
        const double t = clip->sourceAt(frame);
        points.append(QVariantMap{{"x", m_state.width / 2.0 + px.at(t)}, {"y", m_state.height / 2.0 + py.at(t)}});
    }
    QVariantList keys;
    QList<double> times;
    for (const Keyframe &k : px.keys) times.append(k.time);
    for (const Keyframe &k : py.keys) if (!times.contains(k.time)) times.append(k.time);
    std::sort(times.begin(), times.end());
    // A Bezier key (spatial) has its two path handles, in sequence pixels.
    const auto keyIndex = [](const Param &p, double t) {
        for (int i = 0; i < p.keys.size(); ++i)
            if (std::abs(p.keys[i].time - t) < 0.5)
                return i;
        return -1;
    };
    for (const double t : times) {
        const double x = m_state.width / 2.0 + px.at(t), y = m_state.height / 2.0 + py.at(t);
        QVariantMap key{{"frame", clip->frameAt(t)}, {"x", x}, {"y", y}};
        const int ix = keyIndex(px, t), iy = keyIndex(py, t);
        if (ix >= 0 && iy >= 0 && (px.keys[ix].spatial == 3 || py.keys[iy].spatial == 3)) {
            const auto side = [](const Param &p, int i, bool out) {
                const Keyframe &k = p.keys[i];
                const double a = p.autoSpatialOut(i);
                return k.spatial == 3 ? (out ? k.spatialOut : k.spatialIn) : (out ? a : -a);
            };
            key["bezier"] = true;
            key["inX"] = x + side(px, ix, false);
            key["inY"] = y + side(py, iy, false);
            key["outX"] = x + side(px, ix, true);
            key["outY"] = y + side(py, iy, true);
        }
        keys.append(key);
    }
    int index = 0;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "motion")
            index = i;
    return {{"points", points}, {"keys", keys}, {"motionIndex", index}};
}

QVariantList Timeline::effectCatalog() const
{
    return withBadges(effects::catalogForQml());
}

QVariantList Timeline::effectList() const
{
    return withBadges(effects::listForQml());
}

QVariantList Timeline::withBadges(QVariantList list)
{
    // With each video effect's badges (Accelerated, 32-bit, YUV); video
    // transitions all draw on the GPU.
    list.removeIf([](const QVariant &row) { return vst3::isMissing(row.toMap().value("type").toString()); });
    for (QVariant &v : list) {
        QVariantMap e = v.toMap();
        if (e.value("video").toBool() == false) {
            // Badges are a video effect's; an audio effect has none.
            if (e.remove("accelerated"))
                v = e;
            continue;
        }
        const int badges = e.value("transition").toBool() ? Compositor::BadgeAccelerated : Compositor::effectBadges(e.value("type").toString());
        e.insert("accelerated", (badges & Compositor::BadgeAccelerated) != 0);
        e.insert("bits32", (badges & Compositor::Badge32) != 0);
        e.insert("yuv", (badges & Compositor::BadgeYuv) != 0);
        v = e;
    }
    return list;
}

QVariantList Timeline::transitionCatalog() const
{
    QVariantList list;
    for (const transitions::Info &info : transitions::all())
        list.append(QVariantMap{{"type", info.type}, {"name", effects::transitionName(info.type)}, {"video", info.video},
                                {"category", info.category}, {"listed", info.listed}, {"modern", transitions::isModern(info.type)}});
    return list;
}

QVariantList Timeline::colorAwareEffects() const
{
    // One pass over the clips, then one over the catalog.
    QHash<QString, int> used;
    for (const Clip &c : m_state.clips) {
        if (c.track < 0 || c.track >= m_state.tracks.size() || !m_state.tracks[c.track].video)
            continue;
        QSet<QString> seen;
        for (const Effect &e : c.effects)
            if (!seen.contains(e.type)) {
                seen.insert(e.type);
                ++used[e.type];
            }
    }
    struct Row { QString type, name, level, note; int used; };
    QVector<Row> rows;
    for (const EffectDef &d : effects::catalog()) {
        QString note;
        const QString level = effects::colorAwareness(d.type, &note);
        if (!level.isEmpty())
            rows.append({d.type, d.name, level, note, used.value(d.type)});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if ((a.level == "none") != (b.level == "none"))
            return a.level != "none";
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    QVariantList out;
    out.reserve(rows.size());
    for (const Row &r : rows)
        out.append(QVariantMap{{"type", r.type}, {"name", r.name}, {"level", r.level}, {"note", r.note}, {"used", r.used}});
    return out;
}

int Timeline::scanAudioPlugins(const QStringList &extra)
{
    int added = effects::addPlugins(ladspa::scan(ladspa::folders(extra)));
    added += effects::addPlugins(vst3::scan(vst3::folders(extra)));
    ++m_pluginRevision;
    emit pluginsChanged();
    return added;
}

void Timeline::scanVideoPluginsLater()
{
    QPointer<Timeline> self(this);
    if (m_pluginScans++ == 0)
        emit scanningPluginsChanged();
    processPool()->start([self] {
        const QVector<EffectDef> defs = ofx::scan(ofx::folders());
        QMetaObject::invokeMethod(qApp, [self, defs] {
            if (!self)
                return;
            const int added = effects::addPlugins(defs);
            if (added) {
                ++self->m_pluginRevision;
                emit self->pluginsChanged();
                // Pictures drawn without them are stale now.
                emit self->stateChanged();
            }
            if (--self->m_pluginScans == 0)
                emit self->scanningPluginsChanged();
        }, Qt::QueuedConnection);
    });
}

void Timeline::scanAudioPluginsLater(const QStringList &extra)
{
    QPointer<Timeline> self(this);
    if (m_pluginScans++ == 0)
        emit scanningPluginsChanged();
    processPool()->start([self, extra] {
        QVector<EffectDef> defs = ladspa::scan(ladspa::folders(extra));
        defs += vst3::scan(vst3::folders(extra));
        QMetaObject::invokeMethod(qApp, [self, defs] {
            if (!self)
                return;
            const int added = effects::addPlugins(defs);
            ++self->m_pluginRevision;
            emit self->pluginsChanged();
            if (--self->m_pluginScans == 0)
                emit self->scanningPluginsChanged();
            emit self->pluginsScanned(added);
        }, Qt::QueuedConnection);
    });
}

QVariantList Timeline::audioPlugins() const
{
    QVariantList list;
    for (const ladspa::Plugin &p : ladspa::known())
        list.append(QVariantMap{{"type", QStringLiteral("ladspa:%1").arg(p.id)}, {"format", QStringLiteral("LADSPA")},
                                {"name", p.name}, {"maker", p.maker}, {"file", p.file},
                                {"channels", p.audioIn >= 2 ? tr("Stereo") : tr("Mono (run per channel)")}});
    for (const vst3::Plugin &p : vst3::known())
        list.append(QVariantMap{{"type", QStringLiteral("vst3:%1").arg(p.cid)}, {"format", QStringLiteral("VST3")},
                                {"name", p.name}, {"maker", p.vendor}, {"file", p.bundle},
                                {"channels", p.audioIn >= 2 ? tr("Stereo") : tr("Mono")}});
    return list;
}

QVariantList Timeline::audioPluginFailures() const
{
    QVariantList list;
    for (const vst3::Failure &f : vst3::failures())
        list.append(QVariantMap{{"bundle", f.bundle}, {"reason", f.reason}});
    return list;
}

bool Timeline::isAudioPluginMissing(const QString &type) const
{
    return vst3::isMissing(type);
}

QVariantList Timeline::videoPlugins() const
{
    QVariantList list;
    for (const ofx::Binary &b : ofx::binaries(ofx::folders()))
        list.append(QVariantMap{{"file", b.file}, {"name", b.name}, {"effects", b.labels}, {"enabled", b.enabled},
                                {"crashed", b.crashed}, {"loaded", b.loaded}});
    return list;
}

bool Timeline::setVideoPluginEnabled(const QString &file, bool enabled)
{
    const int added = effects::addPlugins(ofx::setEnabled(file, enabled));
    ++m_pluginRevision;
    emit pluginsChanged();
    return added > 0;
}

QString Timeline::videoPluginCrash()
{
    const QString file = ofx::takeCrashed();
    if (file.isEmpty())
        return {};
    for (const ofx::Binary &b : ofx::binaries(ofx::folders()))
        if (b.file == file)
            return b.name;
    return QFileInfo(file).fileName();
}

QStringList Timeline::audioPluginFolders(const QStringList &extra) const
{
    // Keep unavailable custom paths removable (for example, a detached drive).
    QStringList all = extra;
    for (const QString &d : ladspa::folders(extra))
        if (!all.contains(d))
            all.append(d);
    for (const QString &d : vst3::folders(extra))
        if (!all.contains(d))
            all.append(d);
    return all;
}

// ---- Selection --------------------------------------------------------------------

void Timeline::ensureSelectionSummary() const
{
    if (m_selectionSummaryValid)
        return;
    m_selectionSummaryValid = true;
    m_firstSelVideo = 0;
    m_firstSelAudio = 0;
    m_singleSelTitle = 0;
    if (m_selection.isEmpty())
        return;
    int titleCount = 0;
    for (int row : selectionRows(m_selection)) {
        const Clip &clip = m_state.clips[row];
        if (clip.video && m_firstSelVideo == 0)
            m_firstSelVideo = clip.id;
        else if (!clip.video && m_firstSelAudio == 0)
            m_firstSelAudio = clip.id;
        if (clip.kind == QLatin1String("title")) {
            ++titleCount;
            m_singleSelTitle = titleCount == 1 ? clip.id : 0;
        }
        if (m_firstSelVideo && m_firstSelAudio && titleCount >= 2)
            break;
    }
}

int Timeline::firstSelectedVideo() const { ensureSelectionSummary(); return m_firstSelVideo; }
int Timeline::firstSelectedAudio() const { ensureSelectionSummary(); return m_firstSelAudio; }
int Timeline::singleSelectedTitle() const { ensureSelectionSummary(); return m_singleSelTitle; }

void Timeline::setSelection(QSet<int> ids)
{
    if (ids == m_selection)
        return;
    const QSet<int> old = m_selection;
    if (!m_restoringSelection) {
        if (m_selectionUndo.isEmpty() || !m_selectionPushed.isValid() || m_selectionPushed.elapsed() > 400) {
            m_selectionUndo.append(old);
            if (m_selectionUndo.size() > 100)
                m_selectionUndo.removeFirst();
        }
        m_selectionPushed.start();
        m_selectionRedo.clear();
    }
    m_selection = ids;
    m_selectionListValid = false;
    m_selectionSummaryValid = false;
    // Runs of rows that flipped go out as one change each.
    QList<int> changed;
    if ((old.size() + ids.size()) * 8 < m_state.clips.size()) {
        QSet<int> flipped = old - ids;
        flipped.unite(ids - old);
        changed = selectionRows(flipped);
    } else {
        for (int row = 0; row < m_state.clips.size(); ++row) {
            const int id = m_state.clips.at(row).id;
            if (old.contains(id) != ids.contains(id))
                changed.append(row);
        }
    }
    for (int i = 0; i < changed.size(); ++i) {
        const int first = changed.at(i);
        while (i + 1 < changed.size() && changed.at(i + 1) == changed.at(i) + 1)
            ++i;
        emit dataChanged(index(first), index(changed.at(i)), {SelectedRole});
    }
    emit selectionChanged();
}

bool Timeline::restoreSelection(QVector<QSet<int>> &from, QVector<QSet<int>> &to)
{
    QSet<int> live;
    for (const Clip &clip : std::as_const(m_state.clips))
        live.insert(clip.id);
    // Skip back over selections of clips that are all gone now.
    while (!from.isEmpty()) {
        QSet<int> ids = from.takeLast();
        ids.intersect(live);
        if (ids == m_selection)
            continue;
        to.append(m_selection);
        m_restoringSelection = true;
        setSelection(ids);
        m_restoringSelection = false;
        m_selectionPushed.invalidate();
        return true;
    }
    return false;
}

bool Timeline::undoSelection()
{
    return restoreSelection(m_selectionUndo, m_selectionRedo);
}

bool Timeline::redoSelection()
{
    return restoreSelection(m_selectionRedo, m_selectionUndo);
}

void Timeline::select(int id, bool additive)
{
    const QList<int> group = expand({id});
    QSet<int> next = additive ? m_selection : QSet<int>{};
    if (additive && m_selection.contains(id))
        for (const int member : group)
            next.remove(member);
    else
        for (const int member : group)
            next.insert(member);
    setSelection(next);
}

void Timeline::selectIds(const QVariantList &ids)
{
    const QList<int> list = expand(idList(ids));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectForward(qint64 frame, int track)
{
    QSet<int> ids;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (clip.end() > frame && (track < 0 || clip.track == track))
            ids.insert(clip.id);
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectBackward(qint64 frame, int track)
{
    QSet<int> ids;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (clip.start < frame && (track < 0 || clip.track == track))
            ids.insert(clip.id);
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectSingle(int id, bool additive)
{
    if (!std::as_const(m_state).find(id))
        return;
    QSet<int> next = additive ? m_selection : QSet<int>{};
    if (additive && next.contains(id))
        next.remove(id);
    else
        next.insert(id);
    setSelection(next);
}

void Timeline::selectAllMatching()
{
    // Every use of the selected clips' sources, as Premiere's Select All Matching.
    // Sources as paths and sequence ids, compared without formatting a
    // string per clip.
    QSet<QString> paths;
    QSet<int> sequences;
    for (const Clip &clip : std::as_const(m_state.clips)) {
        if (!m_selection.contains(clip.id))
            continue;
        if (clip.kind == QLatin1String("sequence"))
            sequences.insert(clip.sequenceId);
        else if (clip.kind == QLatin1String("media") && !clip.path.isEmpty())
            paths.insert(clip.path);
    }
    if (paths.isEmpty() && sequences.isEmpty())
        return;
    QSet<int> ids;
    for (const Clip &clip : std::as_const(m_state.clips))
        if (clip.kind == QLatin1String("sequence") ? sequences.contains(clip.sequenceId) : paths.contains(clip.path))
            ids.insert(clip.id);
    setSelection(ids);
}

bool Timeline::groupSelection(bool grouped)
{
    const QList<int> ids(m_selection.begin(), m_selection.end());
    if (grouped && ids.size() < 2) {
        emit message(tr("Select two or more clips to group."));
        return false;
    }
    return edit(grouped ? tr("Group") : tr("Ungroup"), [&](TimelineState &state) { state.group(ids, grouped); });
}

bool Timeline::selectionGrouped() const
{
    // One pass over the clips (a lookup per selected id was O(sel x clips)).
    if (m_selection.isEmpty())
        return false;
    for (const Clip &clip : m_state.clips)
        if (clip.group && m_selection.contains(clip.id))
            return true;
    return false;
}

bool Timeline::closeGaps()
{
    const qint64 from = qMax<qint64>(0, m_state.inPoint);
    const qint64 to = m_state.outPoint;
    TimelineState probe = m_state;
    if (!probe.closeGaps(from, to)) {
        emit message(m_state.gaps().isEmpty() ? tr("There are no gaps in this sequence.")
                                              : tr("Gaps before clips on locked tracks stay open."));
        return false;
    }
    return edit(tr("Close Gap"), [&](TimelineState &state) { state.closeGaps(from, to); });
}

bool Timeline::closeGapsOnTrack(int track)
{
    if (!m_state.validTrack(track))
        return false;
    if (!m_state.editable(track)) {
        emit message(tr("Track is locked — unlock it to close gaps."));
        return false;
    }
    auto apply = [track](TimelineState &state) -> bool {
        QVector<Clip *> onTrack;
        for (Clip &c : state.clips)
            if (c.track == track)
                onTrack.append(&c);
        if (onTrack.isEmpty())
            return false;
        std::sort(onTrack.begin(), onTrack.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
        qint64 cursor = 0;
        bool moved = false;
        for (Clip *c : onTrack) {
            if (c->start > cursor) {
                c->start = cursor;
                moved = true;
            }
            cursor = qMax(cursor, c->end());
        }
        return moved;
    };
    TimelineState probe = m_state;
    if (!apply(probe)) {
        emit message(tr("There are no gaps on this track."));
        return false;
    }
    return edit(tr("Close Gaps on Track"), [&](TimelineState &state) { apply(state); });
}

QVariantMap Timeline::gapAtPlayhead(qint64 frame) const
{
    // #83: check targeted tracks first, then fallback to first editable track with a gap at frame.
    const QList<int> targets = targetedTracks();
    for (const int t : targets) {
        if (!m_state.validTrack(t) || !m_state.editable(t))
            continue;
        const QVariantMap g = gapAt(t, frame);
        if (!g.isEmpty())
            return QVariantMap{{"track", t}, {"start", g.value("start")}, {"end", g.value("end")}, {"tracks", g.value("tracks")}};
    }
    for (int t = 0; t < int(m_state.tracks.size()); ++t) {
        if (!m_state.editable(t))
            continue;
        const QVariantMap g = gapAt(t, frame);
        if (!g.isEmpty())
            return QVariantMap{{"track", t}, {"start", g.value("start")}, {"end", g.value("end")}, {"tracks", g.value("tracks")}};
    }
    return {};
}

QVariantMap Timeline::stepGap(qint64 frame, bool forward, int track) const
{
    QList<int> tracks;
    if (m_state.validTrack(track))
        tracks.append(track);
    else {
        tracks = targetedTracks();
        if (tracks.isEmpty())
            for (int t = 0; t < int(m_state.tracks.size()); ++t)
                tracks.append(t);
    }
    int bestTrack = -1;
    qint64 bestStart = -1;
    for (const int t : tracks) {
        if (!m_state.validTrack(t))
            continue;
        const qint64 cand = gapOnTrack(t, frame, forward);
        if (cand == frame)
            continue;
        if (bestTrack < 0 || (forward ? cand < bestStart : cand > bestStart)) {
            bestTrack = t;
            bestStart = cand;
        }
    }
    if (bestTrack < 0)
        return {};
    const QVariantMap g = gapAt(bestTrack, bestStart);
    if (g.isEmpty())
        return {};
    return QVariantMap{{"track", bestTrack}, {"start", g.value("start")}, {"end", g.value("end")}, {"tracks", g.value("tracks")}};
}

int Timeline::selectTrack(int track)
{
    if (!m_state.validTrack(track))
        return 0;
    QSet<int> ids;
    for (const Clip &c : std::as_const(m_state.clips))
        if (c.track == track)
            ids.insert(c.id);
    setSelection(ids);
    return int(ids.size());
}

int Timeline::selectAllVideo()
{
    QSet<int> ids;
    for (const Clip &c : std::as_const(m_state.clips))
        if (c.video)
            ids.insert(c.id);
    setSelection(ids);
    return int(ids.size());
}

int Timeline::selectAllAudio()
{
    QSet<int> ids;
    for (const Clip &c : std::as_const(m_state.clips))
        if (!c.video)
            ids.insert(c.id);
    setSelection(ids);
    return int(ids.size());
}

QVariantList Timeline::transitionsOnTrack(int track) const
{
    QVariantList out;
    for (const Clip &c : m_state.clips) {
        if (track >= 0 && c.track != track)
            continue;
        if (c.transIn > 0)
            out.append(QVariantMap{{"clipId", c.id}, {"head", true}, {"track", c.track}, {"length", c.transIn}, {"type", c.transInType}});
        if (c.transOut > 0)
            out.append(QVariantMap{{"clipId", c.id}, {"head", false}, {"track", c.track}, {"length", c.transOut}, {"type", c.transOutType}});
    }
    return out;
}

int Timeline::clearTransitions(const QVariantList &transitions)
{
    if (transitions.isEmpty())
        return 0;
    int cleared = 0;
    edit(tr("Delete Transitions"), [&](TimelineState &state) {
        for (const QVariant &v : transitions) {
            const QVariantMap m = v.toMap();
            Clip *c = state.find(m.value("clipId").toInt());
            if (!c || !state.editable(c->track))
                continue;
            const bool head = m.value("head").toBool();
            if (head && c->transIn > 0) {
                c->transIn = 0;
                c->transInType.clear();
                ++cleared;
            } else if (!head && c->transOut > 0) {
                c->transOut = 0;
                c->transOutType.clear();
                ++cleared;
            }
        }
    });
    return cleared;
}

int Timeline::setTransitionsDuration(const QVariantList &transitions, qint64 frames)
{
    if (transitions.isEmpty() || frames < 0)
        return 0;
    int changed = 0;
    edit(tr("Set Transitions Duration"), [&](TimelineState &state) {
        for (const QVariant &v : transitions) {
            const QVariantMap m = v.toMap();
            Clip *c = state.find(m.value("clipId").toInt());
            if (!c || !state.editable(c->track))
                continue;
            const qint64 clamped = qBound<qint64>(1, frames, qMax<qint64>(1, c->duration));
            if (m.value("head").toBool() && c->transIn > 0) {
                c->transIn = clamped;
                ++changed;
            } else if (!m.value("head").toBool() && c->transOut > 0) {
                c->transOut = clamped;
                ++changed;
            }
        }
    });
    return changed;
}

const Timeline::GapCache &Timeline::gapCache() const
{
    // Worked out once per state of the clips (each Up/Down key repeat built
    // and sorted every clip's span again).
    if (!m_gapCache.valid || !m_gapCache.clips.isSharedWith(m_state.clips) || !m_gapCache.tracks.isSharedWith(m_state.tracks)) {
        m_gapCache.gaps = m_state.gaps();
        m_gapCache.trackStarts.clear();
        QHash<int, QVector<const Clip *>> byTrack;
        for (const Clip &clip : m_state.clips)
            byTrack[clip.track].append(&clip);
        for (auto it = byTrack.begin(); it != byTrack.end(); ++it) {
            QVector<const Clip *> &list = it.value();
            std::sort(list.begin(), list.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
            // Gap starts on the track: 0 when the first clip starts late, and
            // every clip end that isn't followed straight away by another clip.
            QVector<qint64> starts;
            qint64 reached = 0;
            for (const Clip *clip : std::as_const(list)) {
                if (clip->start > reached)
                    starts.append(reached);
                reached = qMax(reached, clip->end());
            }
            m_gapCache.trackStarts.insert(it.key(), starts);
        }
        m_gapCache.clips = m_state.clips;
        m_gapCache.tracks = m_state.tracks;
        m_gapCache.valid = true;
    }
    return m_gapCache;
}

qint64 Timeline::nextGap(qint64 frame) const
{
    const auto &holes = gapCache().gaps;
    const auto it = std::upper_bound(holes.begin(), holes.end(), frame, [](qint64 f, const auto &g) { return f < g.first; });
    return it == holes.end() ? frame : it->first;
}

qint64 Timeline::previousGap(qint64 frame) const
{
    const auto &holes = gapCache().gaps;
    auto it = std::lower_bound(holes.begin(), holes.end(), frame, [](const auto &g, qint64 f) { return g.first < f; });
    return it == holes.begin() ? frame : (it - 1)->first;
}

qint64 Timeline::gapOnTrack(int track, qint64 frame, bool forward) const
{
    if (!m_state.validTrack(track))
        return frame;
    const QVector<qint64> starts = gapCache().trackStarts.value(track);
    if (forward) {
        const auto it = std::upper_bound(starts.begin(), starts.end(), frame);
        return it == starts.end() ? frame : *it;
    }
    const auto it = std::lower_bound(starts.begin(), starts.end(), frame);
    return it == starts.begin() ? frame : *(it - 1);
}

// Automatic follow picks one visible edit, unlike D which selects across
// all targeted tracks. A voice-over underneath a picture is not its link.
bool Timeline::followPlayhead(qint64 frame)
{
    const auto pick = [&](int track) {
        if (const Clip *clip = m_state.clipAt(track, frame); clip && clip->enabled) {
            select(clip->id, false);
            return true;
        }
        return false;
    };
    for (int i = int(m_state.tracks.size()) - 1; i >= 0; --i) {
        const Track &track = m_state.tracks.at(i);
        if (track.video && !track.hidden && pick(i))
            return true;
    }
    for (int i = 0; i < m_state.tracks.size(); ++i) {
        const Track &track = m_state.tracks.at(i);
        if (!track.video && !track.muted && pick(i))
            return true;
    }
    clearSelection();
    return false;
}

bool Timeline::selectAtPlayhead(qint64 frame)
{
    QList<int> ids;
    for (const int track : targetedTracks())
        if (const Clip *clip = m_state.validTrack(track) ? m_state.clipAt(track, frame) : nullptr)
            ids.append(clip->id);
    // Nothing on a targeted track here (titles on V2 and V3 of a nest whose
    // only target is V1, say): the topmost clip under the playhead, else an
    // audio clip there, so the selection follows wherever the clips are.
    if (ids.isEmpty()) {
        if (const int top = topVideoClipAt(frame); top > 0)
            ids.append(top);
        else
            for (int track = 0; track < int(m_state.tracks.size()) && ids.isEmpty(); ++track)
                if (const Clip *clip = m_state.tracks[track].video ? nullptr : m_state.clipAt(track, frame))
                    ids.append(clip->id);
    }
    if (ids.isEmpty())
        return false;
    const QList<int> list = expand(ids);
    setSelection(QSet<int>(list.begin(), list.end()));
    return true;
}

bool Timeline::selectAdjacent(qint64 frame, bool forward)
{
    if (m_selection.isEmpty())
        return selectAtPlayhead(frame);
    // One step per track that has a selected clip: from its last (or
    // first) selected clip to the next (or previous) clip there.
    QHash<int, const Clip *> edge;
    for (const Clip &each : std::as_const(m_state.clips)) {
        if (!m_selection.contains(each.id))
            continue;
        const Clip *clip = &each;
        const Clip *&best = edge[clip->track];
        if (!best || (forward ? clip->start > best->start : clip->start < best->start))
            best = clip;
    }
    QList<int> next;
    for (auto it = edge.cbegin(); it != edge.cend(); ++it) {
        const Clip *from = it.value(), *pick = nullptr;
        for (const Clip &clip : std::as_const(m_state.clips)) {
            if (clip.track != from->track || clip.id == from->id)
                continue;
            if (forward ? clip.start > from->start : clip.start < from->start) {
                if (!pick || (forward ? clip.start < pick->start : clip.start > pick->start))
                    pick = &clip;
            }
        }
        if (pick)
            next.append(pick->id);
    }
    if (next.isEmpty())
        return false;
    const QList<int> list = expand(next);
    setSelection(QSet<int>(list.begin(), list.end()));
    return true;
}

qint64 Timeline::nextTargetedEdit(qint64 frame, bool forward) const
{
    // With nothing targeted, every track's edits count, as in Premiere.
    if (!m_videoTargeted && !m_audioTargeted)
        return forward ? m_state.nextEdit(frame) : m_state.previousEdit(frame);
    QVector<char> targeted(m_state.tracks.size());
    for (int t = 0; t < targeted.size(); ++t)
        targeted[t] = isTrackTargeted(t);
    return m_state.editOnTracks(frame, forward, targeted);
}

void Timeline::selectRange(qint64 from, qint64 to, int rowFrom, int rowTo, bool additive)
{
    if (to < from)
        std::swap(from, to);
    if (rowTo < rowFrom)
        std::swap(rowFrom, rowTo);
    QSet<int> ids = additive ? m_selection : QSet<int>{};
    for (const Clip &clip : std::as_const(m_state.clips)) {
        const int row = rowOfTrack(clip.track);
        if (row >= rowFrom && row <= rowTo && clip.start < to && clip.end() > from)
            ids.insert(clip.id);
    }
    const QList<int> list = expand(QList<int>(ids.begin(), ids.end()));
    setSelection(QSet<int>(list.begin(), list.end()));
}

void Timeline::selectAll()
{
    QSet<int> ids;
    for (const Clip &clip : std::as_const(m_state.clips))
        ids.insert(clip.id);
    setSelection(ids);
}

void Timeline::clearSelection()
{
    setSelection({});
}

QVariantList Timeline::dragGroup(int id) const
{
    QList<int> ids = m_selection.contains(id) ? QList<int>(m_selection.begin(), m_selection.end()) : expand({id});
    ids.removeAll(id);
    ids.prepend(id);
    QVariantList list;
    for (const int member : ids)
        list.append(member);
    return list;
}

// ---- Queries ----------------------------------------------------------------------

QVariantMap Timeline::clipColorInfo(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    return {{"clipId", clip->id}, {"path", clip->path}, {"kind", clip->kind}, {"name", clip->name}, {"colorClip", clip->colorClip}};
}

// One param as clip() lists it, its value at key time `time`. A key's
// frame is where it plays: Time Remapping included, as the band and the
// graph place it.
static QVariantMap paramEntry(const Clip &clip, const Effect &effect, const ParamDef &p, double time)
{
    static const Param missing;
    // By reference: a copy per param copied its keyframes too.
    const auto found = effect.params.constFind(p.key);
    const bool has = found != effect.params.constEnd();
    const Param &param = has ? *found : missing;
    QVariantList keys;
    for (const Keyframe &key : param.keys)
        keys.append(QVariantMap{{"frame", clip.frameAt(key.time)}, {"value", key.value}, {"interpolation", key.interpolation}, {"spatial", key.spatial},
                                {"rove", key.rove}});
    return QVariantMap{{"key", p.key}, {"label", p.label}, {"value", has ? param.at(time) : p.defaultValue},
                       {"defaultValue", p.defaultValue}, {"min", p.min}, {"max", p.max},
                       {"step", p.step}, {"decimals", p.decimals}, {"suffix", p.suffix},
                       {"choices", p.choices}, {"animatable", p.animatable},
                       {"animated", param.animated()}, {"keys", keys}};
}

// One string as clip() lists it; a keyframed color has its color at `time`.
static QVariantMap stringEntry(const Clip &clip, const Effect &effect, const StringDef &s, double time)
{
    QVariantMap entry{{"key", s.key}, {"label", s.label}, {"kind", s.kind}, {"choices", s.choices},
                      {"value", effect.strings.value(s.key, s.defaultValue)}};
    // A keyframed color: its color here and where its keys are.
    if (s.kind == QLatin1String("color") && effect.colorAnimated(s.key)) {
        entry.insert("value", effect.colorAt(s.key, time, s.defaultValue).name());
        QVariantList keys, interpolations;
        const auto redIt = effect.params.constFind(s.key + QStringLiteral("@r"));
        const QVector<Keyframe> noKeys;
        const QVector<Keyframe> &red = redIt != effect.params.constEnd() ? redIt->keys : noKeys;
        // Both lists are in time order: walked together, not one
        // scan of the red keys per key time.
        qsizetype at = 0;
        for (const double t : effect.colorKeyTimes(s.key)) {
            keys.append(clip.frameAt(t));
            int interpolation = 0;
            while (at < red.size() && red[at].time < t - 1e-9)
                ++at;
            for (qsizetype k = at; k < red.size() && std::abs(red[k].time - t) < 1e-9; ++k)
                interpolation = red[k].interpolation;
            interpolations.append(interpolation);
        }
        entry.insert("animated", true);
        entry.insert("keys", keys);
        // Each key's interpolation (the channels share it), for its shape in the lane.
        entry.insert("keyInterpolations", interpolations);
    }
    return entry;
}

QVariantMap Timeline::clip(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    const double time = keyTime(*clip, frame < 0 ? clip->start : frame);
    QVariantList effectList;
    int adjustmentAt = -1; // the Color Mode a colorMask belongs to
    // Layers by uid, made on the first pin or text path that asks (a scan
    // of every layer for each one that did).
    QHash<QString, QList<int>> uids;
    bool uidsMade = false;
    const auto layersWithUid = [&](const QString &uid) -> QList<int> {
        if (!uidsMade) {
            for (int j = 0; j < clip->effects.size(); ++j)
                if (const QString own = clip->effects[j].strings.value("uid").toString(); !own.isEmpty())
                    uids[own].append(j);
            uidsMade = true;
        }
        return uids.value(uid);
    };
    for (int i = 0; i < clip->effects.size(); ++i) {
        const Effect &effect = clip->effects[i];
        if (!m_effectFilter.isEmpty() && !m_effectFilter.contains(effect.type)) {
            if (effect.type == "colorMode" || effect.type == "colorStyle")
                adjustmentAt = i;
            continue;
        }
        const EffectDef *def = effects::find(effect.type);
        if (!def) {
            // An effect this version doesn't have (removed, a plug-in, a
            // newer release): kept with its settings, listed so it can be
            // seen and deleted, and drawn as nothing.
            effectList.append(QVariantMap{{"index", i}, {"type", effect.type}, {"name", effects::missingName(effect.type)},
                                          {"missing", true}, {"enabled", effect.enabled}, {"intrinsic", false},
                                          {"video", clip->video}, {"params", QVariantList()}, {"strings", QVariantList()},
                                          {"pin", QVariantMap()}, {"textPathTarget", -1}, {"styleId", 0}, {"group", QString()}});
            continue;
        }
        QVariantList params;
        const bool puppet = puppet::handles(effect.type);
        for (const ParamDef &p : def->params) {
            if (puppet && puppet::unusedPinParam(effect, p.key))
                continue;
            params.append(paramEntry(*clip, effect, p, time));
        }
        QVariantList strings;
        for (const StringDef &s : def->strings)
            strings.append(stringEntry(*clip, effect, s, time));
        // A layer's Responsive Design pin: target -1 the frame, else a layer's index.
        QVariantMap pin;
        const QString pinTo = effect.strings.value("pinTo").toString();
        if (def->layer && !pinTo.isEmpty()) {
            int target = pinTo == "frame" ? -1 : -2;
            for (const int j : layersWithUid(pinTo))
                if (j != i && target == -2)
                    target = j;
            if (target != -2)
                pin = {{"target", target}, {"edges", effect.strings.value("pinEdges").toString()}};
        }
        // Text on a Shape layer's path: that layer's index, -1 without one.
        int pathTarget = -1;
        if (const QString uid = effect.strings.value("textPathLayer").toString(); effect.type == "text" && !uid.isEmpty())
            for (const int j : layersWithUid(uid))
                if (clip->effects[j].type == "shape" && pathTarget < 0)
                    pathTarget = j;
        // A renamed instance (Lumetri's dropdown) shows its own name; a
        // Color panel Adjustment reads "Adjustment (Adjust 1)".
        QString shown = effect.strings.value("instanceName").toString();
        if (effect.type == "colorMode") {
            adjustmentAt = i;
            if (!shown.isEmpty())
                shown = tr("Adjustment (%1)").arg(shown);
        } else if (effect.type == "colorStyle") {
            adjustmentAt = i;
            if (!shown.isEmpty())
                shown = tr("Style (%1)").arg(shown);
        }
        effectList.append(QVariantMap{{"index", i}, {"type", effect.type}, {"name", shown.isEmpty() ? def->name : shown},
                                      {"adjustment", effect.type == "colorMask" ? adjustmentAt : -1},
                                      {"instance", effect.strings.value("instanceName").toString()},
                                      {"enabled", effect.enabled}, {"intrinsic", def->intrinsic},
                                      {"params", params}, {"strings", strings}, {"pin", pin},
                                      {"textPathTarget", pathTarget},
                                      {"styleId", effect.strings.value("styleId").toInt()},
                                      {"group", effect.strings.value("group").toString()}});
    }
    return {{"clipId", clip->id},          {"name", clip->name},
            {"kind", clip->kind},          {"path", clip->path},
            {"track", clip->track},        {"trackName", m_state.trackName(clip->track)},
            {"start", clip->start},        {"length", clip->duration},
            {"inPoint", clip->in},         {"isVideo", clip->video},
            {"link", clip->link}, {"group", clip->group}, {"speed", clip->speed},
            {"reverse", clip->reverse},    {"label", clip->label}, {"maintainPitch", clip->maintainPitch},
            {"headSec", clip->headSec},    {"tailSec", clip->tailSec},
            {"stretchQuality", clip->stretchQuality}, {"stretchMode", clip->stretchMode},
            {"soundType", clip->soundType}, {"ignoreTranscript", clip->ignoreTranscript}, {"channels", clip->channels}, {"sourceChannels", clip->sourceChannels}, {"layout", clip->layout()}, {"interpolation", clip->interpolation}, {"fieldMode", clip->fieldMode}, {"reverseFields", clip->reverseFields}, {"angle", clip->angle},
            {"holdAt", clip->holdAt}, {"holdFilters", clip->holdFilters}, {"fit", clip->fit}, {"colorClip", clip->colorClip},
            {"markers", [clip] {
                 QVariantList list;
                 for (const Marker &marker : clip->markers)
                     list.append(QVariantMap{{"frame", marker.frame}, {"name", marker.name}, {"at", clip->frameAt(double(marker.frame))}});
                 return list;
             }()},
            {"enabled", clip->enabled},    {"transIn", clip->transIn},
            {"transOut", clip->transOut},  {"transInType", clip->transInType},
            {"transOutType", clip->transOutType}, {"sourceUs", clip->sourceUs},
            {"transInSettings", clip->transInSettings}, {"transOutSettings", clip->transOutSettings},
            {"hasPrev", derived(clip->id).prev}, {"hasNext", derived(clip->id).next},
            {"startTimecode", m_state.displayTime(clip->start)},
            {"endTimecode", m_state.displayTime(clip->end())},
            {"durationTimecode", m_state.displayTime(clip->duration)},
            {"locked", m_state.validTrack(clip->track) && m_state.tracks[clip->track].locked},
            {"item", clip->item},
            {"effects", effectList}};
}

// Compact JSON straight from variants. QJsonObject::fromVariantMap goes
// through QCbor and cost several times the clip() it serialized, on every
// slider tick. Same output: keys in map order, numbers shortest round-trip.
static void writeJson(QString &out, const QVariant &value)
{
    const auto writeString = [&out](const QString &text) {
        out += u'"';
        for (const QChar c : text) {
            switch (c.unicode()) {
            case '"': out += QLatin1String("\\\""); break;
            case '\\': out += QLatin1String("\\\\"); break;
            case '\b': out += QLatin1String("\\b"); break;
            case '\f': out += QLatin1String("\\f"); break;
            case '\n': out += QLatin1String("\\n"); break;
            case '\r': out += QLatin1String("\\r"); break;
            case '\t': out += QLatin1String("\\t"); break;
            default:
                if (c.unicode() < 0x20)
                    out += QStringLiteral("\\u%1").arg(int(c.unicode()), 4, 16, QLatin1Char('0'));
                else
                    out += c;
            }
        }
        out += u'"';
    };
    switch (value.typeId()) {
    case QMetaType::UnknownType:
    case QMetaType::Nullptr:
        out += QLatin1String("null");
        return;
    case QMetaType::Bool:
        out += value.toBool() ? QLatin1String("true") : QLatin1String("false");
        return;
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::Long:
    case QMetaType::LongLong:
    case QMetaType::Short:
        out += QString::number(value.toLongLong());
        return;
    case QMetaType::Double:
    case QMetaType::Float: {
        const double d = value.toDouble();
        if (qIsFinite(d))
            out += QString::number(d == 0.0 ? 0.0 : d, 'g', QLocale::FloatingPointShortest);
        else
            out += QLatin1String("null");
        return;
    }
    case QMetaType::QString:
        writeString(value.toString());
        return;
    case QMetaType::QStringList: {
        out += u'[';
        bool first = true;
        for (const QString &text : value.toStringList()) {
            if (!first)
                out += u',';
            first = false;
            writeString(text);
        }
        out += u']';
        return;
    }
    case QMetaType::QVariantList: {
        out += u'[';
        bool first = true;
        for (const QVariant &item : value.toList()) {
            if (!first)
                out += u',';
            first = false;
            writeJson(out, item);
        }
        out += u']';
        return;
    }
    case QMetaType::QVariantMap: {
        out += u'{';
        const QVariantMap map = value.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            if (it != map.cbegin())
                out += u',';
            writeString(it.key());
            out += u':';
            writeJson(out, it.value());
        }
        out += u'}';
        return;
    }
    default: {
        // Anything else (rare here) the way Qt writes it.
        const QByteArray text = QJsonDocument(QJsonArray{QJsonValue::fromVariant(value)}).toJson(QJsonDocument::Compact);
        out += QString::fromUtf8(text.mid(1, text.size() - 2));
    }
    }
}

QStringList Timeline::clipJson(int id, qint64 frame, const QStringList &types) const
{
    m_effectFilter = types;
    QVariantMap map = clip(id, frame);
    m_effectFilter.clear();
    if (map.isEmpty())
        return {};
    const QVariantList effects = map.take("effects").toList();
    QStringList parts;
    parts.reserve(effects.size() + 1);
    QString text;
    writeJson(text, map);
    parts.append(text);
    for (const QVariant &effect : effects) {
        text.clear();
        writeJson(text, effect);
        parts.append(text);
    }
    return parts;
}

const QStringList &Timeline::cachedClipPartTexts(int id, qint64 frame) const
{
    static const QStringList empty;
    // Every part's text, kept for the last few clips asked (Color asks three
    // times per refresh while playing, and propertiesKey shares the same memo):
    // rebuilt only when the clip may have changed, or updated in place for
    // keyed params when the playhead moved over an animated clip.
    constexpr qint64 still = std::numeric_limits<qint64>::min();
    for (PartsMemo &memo : m_partsMemo) {
        if (memo.revision != m_revision || memo.pluginRevision != m_pluginRevision || memo.id != id)
            continue;
        // The animation status was determined when the entry was built.
        if (memo.frame != still && memo.frame != frame) {
            QStringList moved = memo.texts;
            if (keyedPartsAt(id, frame, moved)) {
                memo.frame = frame;
                memo.texts = std::move(moved);
            } else {
                memo.texts = clipPartTexts(id, frame);
                memo.frame = frame;
            }
        }
        return memo.texts;
    }
    const qint64 frameKey = anyAnimated({id}) ? frame : still;
    QStringList all = clipPartTexts(id, frame);
    if (all.isEmpty())
        return empty;
    if (m_partsMemo.size() >= 4)
        m_partsMemo.removeFirst();
    m_partsMemo.append({m_revision, m_pluginRevision, id, frameKey, std::move(all)});
    return m_partsMemo.last().texts;
}

QVariantMap Timeline::clipParts(int id, qint64 frame, const QStringList &known) const
{
    const QStringList &all = cachedClipPartTexts(id, frame);
    if (all.isEmpty())
        return {{"count", 0}, {"at", QVariantList()}, {"texts", QStringList()}};
    QVariantList at;
    QStringList texts;
    // Beside each changed text: its new value when the value alone moved
    // (a param's text as before up to its last field, "value"), else null.
    // A playhead step over keyframes changes only those, and JS then
    // doesn't compare and parse the texts again (Ui.readParam).
    QVariantList moved;
    const auto valueMove = [](const QString &before, const QString &now) -> QVariant {
        constexpr QStringView marker = u",\"value\":";
        const qsizetype pos = now.lastIndexOf(marker);
        if (pos < 0 || before.lastIndexOf(marker) != pos || !now.endsWith(u'}')
            || QStringView(before).left(pos) != QStringView(now).left(pos))
            return {};
        bool ok = false;
        const double value = QStringView(now).sliced(pos + marker.size()).chopped(1).toDouble(&ok);
        return ok && std::isfinite(value) ? QVariant(value) : QVariant();
    };
    if (known.isEmpty()) {
        // First visit: share the memoized strings, including large mask stacks.
        texts = all;
        at.reserve(all.size());
        for (int i = 0; i < all.size(); ++i)
            at.append(i);
    } else {
        for (int i = 0; i < all.size(); ++i)
            if (i >= known.size() || known.at(i) != all.at(i)) {
                at.append(i);
                texts.append(all.at(i));
                moved.append(i < known.size() ? valueMove(known.at(i), all.at(i)) : QVariant());
            }
    }
    return {{"count", int(all.size())}, {"at", at}, {"texts", texts}, {"moved", moved}};
}

bool Timeline::keyedPartsAt(int id, qint64 frame, QStringList &texts) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || texts.isEmpty())
        return false;
    const double time = keyTime(*clip, frame < 0 ? clip->start : frame);
    QString text;
    // The parts in clipPartTexts()' order: the clip's own, then each
    // effect's head, its params (Puppet's unused pins left out) and strings.
    qsizetype part = 1;
    for (const Effect &effect : clip->effects) {
        ++part;
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        const bool puppet = puppet::handles(effect.type);
        bool anyEffectAnimated = false;
        for (const Param &param : effect.params)
            if (param.animated()) {
                anyEffectAnimated = true;
                break;
            }
        if (!anyEffectAnimated && !puppet) {
            part += def->params.size() + def->strings.size();
            continue;
        }
        for (const ParamDef &p : def->params) {
            if (puppet && puppet::unusedPinParam(effect, p.key))
                continue;
            if (const auto found = effect.params.constFind(p.key); found != effect.params.constEnd() && found->animated()) {
                if (part >= texts.size())
                    return false;
                // Within one revision only the sampled value changes. Our
                // sorted JSON writer puts "value" last, after the key list.
                // Check the suffix so a schema change falls back to a full entry.
                const QString &old = texts.at(part);
                constexpr QStringView marker = u",\"value\":";
                const qsizetype pos = old.lastIndexOf(marker);
                const qsizetype start = pos + marker.size();
                const QStringView tail = QStringView(old).mid(start);
                if (pos >= 0 && tail.endsWith(u'}') && !tail.contains(u',') && !tail.contains(u']')) {
                    text.clear();
                    writeJson(text, found->at(time));
                    if (tail.chopped(1) != text)
                        texts[part] = QStringView(old).left(start).toString() + text + u'}';
                } else {
                    text.clear();
                    writeJson(text, paramEntry(*clip, effect, p, time));
                    texts[part] = text;
                }
            }
            ++part;
        }
        for (const StringDef &s : def->strings) {
            if (s.kind == QLatin1String("color") && effect.colorAnimated(s.key)) {
                if (part >= texts.size())
                    return false;
                text.clear();
                writeJson(text, stringEntry(*clip, effect, s, time));
                texts[part] = text;
            }
            ++part;
        }
    }
    return part == texts.size();
}

QStringList Timeline::clipPartTexts(int id, qint64 frame) const
{
    const Clip *source = m_state.find(id);
    if (!source)
        return {};
    QString text;
    const auto json = [&text](const QVariant &value) {
        text.clear();
        writeJson(text, value);
        return text;
    };
    // One effect's parts: its head (counts in place of its lists), then
    // each param and each string.
    const auto effectTexts = [&json](const QVariant &effect) {
        QVariantMap head = effect.toMap();
        const QVariantList params = head.take("params").toList();
        const QVariantList strings = head.take("strings").toList();
        head.insert("paramCount", params.size());
        head.insert("stringCount", strings.size());
        QStringList out;
        out.reserve(1 + params.size() + strings.size());
        out.append(json(head));
        for (const QVariant &param : params)
            out.append(json(param));
        for (const QVariant &string : strings)
            out.append(json(string));
        return out;
    };
    // The clip's own part, with no effect listed.
    m_effectFilter = {QStringLiteral("\u0001")};
    QVariantMap own = clip(id, frame);
    m_effectFilter.clear();
    own.remove("effects");
    const QString head = json(own);
    // Values follow the playhead only on an animated clip.
    const qint64 frameKey = anyAnimated({id}) ? frame : std::numeric_limits<qint64>::min();
    EffectTextsMemo *memo = nullptr;
    for (EffectTextsMemo &m : m_effectTexts)
        if (m.id == id)
            memo = &m;
    // Effects that read other effects (Time Remapping moves every key,
    // Color Mode places its masks, layers pin to layers by uid) rebuild
    // the lot when they change.
    const auto linked = [](const Effect &e) {
        return e.type == QLatin1String("timeRemap") || e.type == QLatin1String("colorMode") || e.type == QLatin1String("colorStyle")
               || e.strings.contains(QStringLiteral("uid"));
    };
    const QVector<Effect> &effects = source->effects;
    QVector<int> changed;
    bool rebuildAll = !memo || memo->pluginRevision != m_pluginRevision || memo->head != head;
    // Another frame: only the keyed effects' values move.
    const bool moved = memo && memo->frame != frameKey;
    const auto keyed = [](const Effect &e) {
        for (const Param &p : e.params)
            if (!p.keys.isEmpty())
                return true;
        return false;
    };
    // Effects whose parameter and string parts don't depend on the others'
    // order: only their header (which names the index) changes when they
    // shift. Pins, masks and retiming may read other effects.
    const auto independent = [&](const Effect &e) {
        return !linked(e) && e.type != QLatin1String("colorMask")
               && !e.strings.contains("pinTo") && !e.strings.contains("textPathLayer");
    };
    const auto reindex = [&json](QString &header, int index) {
        QVariantMap fields = QJsonDocument::fromJson(header.toUtf8()).object().toVariantMap();
        fields.insert("index", index);
        header = json(fields);
    };
    // An effect added or removed: those before it keep their texts (each
    // names its index), the rest are made again. Most are added at the end.
    int common = effects.size();
    if (!rebuildAll && memo->effects.size() != effects.size()) {
        common = 0;
        while (common < effects.size() && common < memo->effects.size() && effects[common] == memo->effects[common])
            ++common;
        for (int i = common; i < memo->effects.size() && !rebuildAll; ++i)
            rebuildAll = linked(memo->effects[i]);
        // One added or removed in the middle at the same frame: the effects
        // after it only shift by one. Their texts are kept and their
        // headers renumbered (a middle removal re-made 12 effects' 600
        // parts on a heavy clip).
        const qsizetype was = memo->effects.size(), now = effects.size();
        const bool added = now == was + 1, removed = was == now + 1;
        bool shifted = !rebuildAll && !moved && (added || removed) && memo->texts.size() == was && common < now - (added ? 1 : 0);
        for (qsizetype i = common + (added ? 1 : 0); shifted && i < now; ++i)
            shifted = effects[i] == memo->effects[added ? i - 1 : i + 1] && independent(effects[i]);
        if (shifted && added)
            shifted = independent(effects[common]);
        if (shifted) {
            if (added) {
                memo->texts.insert(common, QStringList());
                changed.append(common);
            } else {
                memo->texts.remove(common);
            }
            for (qsizetype i = common + (added ? 1 : 0); i < now; ++i)
                if (!memo->texts[i].isEmpty())
                    reindex(memo->texts[i].first(), int(i));
        } else {
            for (int i = common; i < effects.size() && !rebuildAll; ++i) {
                rebuildAll = linked(effects[i]);
                changed.append(i);
            }
            memo->texts.resize(effects.size());
        }
    }
    for (int i = 0; !rebuildAll && i < common; ++i) {
        // Unchanged effects share their data with the memo's copy: equal at
        // once.
        if (effects[i] == memo->effects[i]) {
            if (moved && keyed(effects[i])) {
                if (linked(effects[i]))
                    rebuildAll = true;
                else
                    changed.append(i);
            }
            continue;
        }
        if (effects[i].type != memo->effects[i].type || linked(effects[i]) || linked(memo->effects[i]))
            rebuildAll = true;
        else
            changed.append(i);
    }
    // A move changes the index in each shifted header, but leaves
    // independent effects' parameter and string parts intact. Only reuse
    // an exact permutation at the same frame. Pins, masks and retiming may
    // depend on the order of other effects and need the full listing.
    if (rebuildAll && memo && !moved && memo->pluginRevision == m_pluginRevision && memo->head == head
        && memo->effects.size() == effects.size() && memo->texts.size() == effects.size()) {
        int first = 0, last = effects.size() - 1;
        while (first <= last && effects[first] == memo->effects.at(first))
            ++first;
        while (last > first && effects[last] == memo->effects.at(last))
            --last;
        if (first < last && std::all_of(effects.cbegin() + first, effects.cbegin() + last + 1, independent)) {
            const auto &old = std::as_const(memo->effects);
            const bool left = old[first] == effects[last]
                              && std::equal(old.cbegin() + first + 1, old.cbegin() + last + 1, effects.cbegin() + first);
            const bool right = old[last] == effects[first]
                               && std::equal(old.cbegin() + first, old.cbegin() + last, effects.cbegin() + first + 1);
            if (left || right) {
                memo->texts.move(left ? first : last, left ? last : first);
                for (int i = first; i <= last; ++i)
                    reindex(memo->texts[i].first(), i);
                changed.clear();
                rebuildAll = false;
            }
        }
    }
    if (!memo) {
        if (m_effectTexts.size() >= 4)
            m_effectTexts.removeFirst();
        m_effectTexts.append(EffectTextsMemo{});
        memo = &m_effectTexts.last();
        memo->id = id;
    }
    if (rebuildAll) {
        const QVariantList list = clip(id, frame).value("effects").toList();
        memo->texts.clear();
        memo->texts.reserve(list.size());
        for (const QVariant &effect : list)
            memo->texts.append(effectTexts(effect));
    } else {
        // Only the changed ones, made in one clip() listing their types
        // (the others of those types are passed over).
        QSet<int> wanted;
        for (const int i : changed) {
            wanted.insert(i);
            if (!m_effectFilter.contains(effects[i].type))
                m_effectFilter.append(effects[i].type);
        }
        const QVariantList list = changed.isEmpty() ? QVariantList() : clip(id, frame).value("effects").toList();
        m_effectFilter.clear();
        for (const QVariant &effect : list)
            if (const int i = effect.toMap().value("index").toInt(); wanted.contains(i))
                memo->texts[i] = effectTexts(effect);
    }
    memo->frame = frameKey;
    memo->pluginRevision = m_pluginRevision;
    memo->head = head;
    memo->effects = effects;
    QStringList all;
    all.reserve(1 + 32 * memo->texts.size());
    all.append(head);
    for (const QStringList &part : std::as_const(memo->texts))
        all.append(part);
    return all;
}

qint64 Timeline::snap(qint64 frame, qint64 threshold, const QVariantList &exclude, qint64 playhead) const
{
    cacheSnapExclusions(exclude);
    return m_state.snap(frame, threshold, m_snapExclude, playhead);
}

void Timeline::cacheSnapExclusions(const QVariantList &exclude) const
{
    // A drag asks with the same exclude list on every mouse move: made into
    // a set once.
    if (exclude != m_snapExcludeList) {
        m_snapExcludeList = exclude;
        m_snapExclude.clear();
        for (const QVariant &id : exclude)
            m_snapExclude.insert(id.toInt());
    }
}

// Return the landing frame and the edge to highlight. An exact hit
// must win over a nearby edge, including when moving only between tracks.
QVariantList Timeline::snapMove(qint64 start, qint64 length, qint64 threshold,
                               const QVariantList &exclude, qint64 playhead) const
{
    // Reuse the exclusion cache shared with trims.
    bool headHit = false, tailHit = false;
    cacheSnapExclusions(exclude);
    const auto head = m_state.snap(start, threshold, m_snapExclude, playhead, &headHit);
    const auto end = start + length;
    const auto tail = m_state.snap(end, threshold, m_snapExclude, playhead, &tailHit);
    if (tailHit && tail >= length && (!headHit || std::abs(tail - end) < std::abs(head - start)))
        return {tail - length, tail};
    return {head, headHit ? head : qint64(-1)};
}

qint64 Timeline::nextMarker(qint64 frame) const
{
    for (const Marker &marker : m_state.markers)
        if (marker.frame > frame)
            return marker.frame;
    return frame;
}

qint64 Timeline::previousMarker(qint64 frame) const
{
    for (auto it = m_state.markers.crbegin(); it != m_state.markers.crend(); ++it)
        if (it->frame < frame)
            return it->frame;
    return frame;
}

qint64 Timeline::parseTimecode(const QString &text, qint64 fallback) const
{
    return parseTimecodeIn(text, fallback, false);
}

bool Timeline::setStartTimecode(const QString &text)
{
    const QStringList parts = text.trimmed().split(QRegularExpression("[:;.,]"), Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.size() > 4)
        return false;
    qint64 fields[4] = {0, 0, 0, 0};
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const qint64 value = parts[i].toLongLong(&ok);
        if (!ok || value < 0)
            return false;
        fields[4 - parts.size() + i] = value;
    }
    // Fields as a clock reads them: minutes and seconds under 60, frames
    // under the rate, and at drop frame no label that's skipped (minute N
    // starts at frame 2 or 4 unless N is a multiple of ten).
    const qint64 nominal = qMax<qint64>(1, std::llround(m_state.fps()));
    if (fields[1] >= 60 || fields[2] >= 60 || fields[3] >= nominal)
        return false;
    const bool ntsc = std::abs(m_state.fps() - std::round(m_state.fps())) > 0.01;
    if (m_state.dropFrame && ntsc && (nominal == 30 || nominal == 60) && fields[2] == 0 && fields[1] % 10 != 0
        && fields[3] < nominal / 15)
        return false;
    const qint64 frames = m_state.framesFromTimecode(fields[0], fields[1], fields[2], fields[3]);
    if (frames == m_state.startTimecode)
        return true;
    return edit(tr("Start Time"), [&](TimelineState &state) { state.startTimecode = frames; });
}

qint64 Timeline::parseTimecodeIn(const QString &text, qint64 fallback, bool relative) const
{
    // 00:01:02:03 with any separators, bare digits read from the right in
    // pairs as Premiere does, or +/- a number of frames from `fallback`.
    QString digits = text.trimmed();
    if (digits.isEmpty())
        return fallback;
    // Frames or Feet + Frames (Project Settings > Display Format) read as
    // shown; timecode, relative and .N forms below still work too.
    if (!digits.startsWith('+') && !digits.startsWith('-') && !digits.startsWith('.')) {
        const qint64 shown = m_state.parseDisplay(digits);
        if (shown >= 0)
            return shown;
        if (shown == -1 && TimelineState::displayOptions().video == "frames")
            return fallback;
    }
    if (digits.startsWith('+') || digits.startsWith('-')) {
        bool ok = false;
        const qint64 delta = TimelineState::displayOptions().video == "frames" ? digits.mid(1).toLongLong(&ok)
                                                                               : parseTimecodeIn(digits.mid(1), -1, true);
        ok = delta >= 0;
        return ok ? qMax<qint64>(0, fallback + (digits.startsWith('-') ? -delta : delta)) : fallback;
    }
    // .N: an absolute frame number, as Premiere's timecode fields take it.
    if (digits.startsWith('.') && QRegularExpression("^\\.\\d{1,9}$").match(digits).hasMatch())
        return digits.mid(1).toLongLong();
    QStringList parts = digits.split(QRegularExpression("[:;.,]"), Qt::SkipEmptyParts);
    if (parts.size() == 1) {
        const QString run = parts.first();
        if (!QRegularExpression("^\\d{1,8}$").match(run).hasMatch())
            return fallback;
        parts.clear();
        for (int end = run.size(); end > 0; end -= 2)
            parts.prepend(run.mid(qMax(0, end - 2), end - qMax(0, end - 2)));
    }
    if (parts.size() > 4)
        return fallback;
    qint64 fields[4] = {0, 0, 0, 0}; // hours, minutes, seconds, frames
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const qint64 value = parts[i].toLongLong(&ok);
        if (!ok || value < 0)
            return fallback;
        fields[4 - parts.size() + i] = value;
    }
    const qint64 frames = m_state.framesFromTimecode(fields[0], fields[1], fields[2], fields[3]);
    return relative ? frames : qMax<qint64>(0, frames - m_state.startTimecode);
}

void Timeline::setDisplayOptions(const QString &video, int frameStart, const QString &audio)
{
    TimelineState::DisplayOptions &options = TimelineState::displayOptions();
    const QString format = video == "frames" || video == "feet16" || video == "feet35" ? video : QStringLiteral("timecode");
    const QString units = audio == "ms" ? QStringLiteral("ms") : QStringLiteral("samples");
    const int start = frameStart < 0 ? -1 : qBound(0, frameStart, 1);
    if (options.video == format && options.frameStart == start && options.audio == units)
        return;
    options.video = format;
    options.frameStart = start;
    options.audio = units;
    emit displayFormatChanged();
    ++m_allSequencesRevision;
    emit stateChanged(); // lists and labels made from the state show times
}

void Timeline::setDropFrame(bool on)
{
    if (on == m_state.dropFrame)
        return;
    edit(on ? tr("Drop-Frame Timecode") : tr("Non Drop-Frame Timecode"), [&](TimelineState &state) { state.dropFrame = on; });
    emit formatChanged();
}

int Timeline::trackAtRow(int row) const
{
    // The row cache's inverse (it was a fresh display order per call).
    rowOfTrack(0);
    for (int track = 0; track < m_rowOfTrack.size(); ++track)
        if (m_rowOfTrack[track] == row)
            return track;
    return -1;
}

int Timeline::topVideoClipAt(qint64 frame) const
{
    // Down from the highest track through the span index (a scan of every
    // clip per pointer move over the monitor before); a disabled clip there
    // falls back to that track's own clips.
    for (int track = int(m_state.tracks.size()) - 1; track >= 0; --track) {
        if (!m_state.tracks[track].video)
            continue;
        const Clip *clip = m_state.clipAt(track, frame);
        if (!clip)
            continue;
        if (clip->enabled)
            return clip->id;
        for (const Clip &other : m_state.clips)
            if (other.track == track && other.enabled && other.start <= frame && other.end() > frame)
                return other.id;
    }
    return 0;
}

int Timeline::clipAt(int track, qint64 frame) const
{
    const Clip *clip = m_state.clipAt(track, frame);
    return clip ? clip->id : 0;
}

void Timeline::beginGesture()
{
    if (m_gestureDepth++ == 0)
        m_gesture = ++m_gestureSerial;
}

void Timeline::endGesture()
{
    if (m_gestureDepth == 0)
        return;
    if (--m_gestureDepth == 0)
        m_gesture = 0;
}

void Timeline::beginBatch(const QString &label)
{
    if (m_batchDepth++ == 0) {
        m_batchDirty = false;
        m_batchSeq = m_active;
        m_batchLabel = label;
        m_batchBefore = m_state;
    }
}

void Timeline::flushBatch()
{
    if (!m_batchDirty)
        return;
    m_batchDirty = false;
    TimelineState finalState = m_state;
    m_state = m_batchBefore;
    const bool needDuck = !m_skipAutoDuck && (!finalState.clips.isSharedWith(m_batchBefore.clips) || m_hasAutoDuck || m_forceDuck);
    if (needDuck)
        updateAutoDuck(finalState);
    m_forceDuck = false;
    if (!(finalState == m_batchBefore)) {
        const QString lbl = m_batchLabel.isEmpty() ? tr("Batch Edit") : m_batchLabel;
        m_undo->push(new StateCommand(this, m_batchSeq, m_batchBefore, finalState, lbl, QString(), m_gesture));
    }
    m_batchBefore = m_state;
    m_batchSeq = m_active;
}

void Timeline::endBatch()
{
    if (m_batchDepth == 0)
        return;
    if (--m_batchDepth == 0) {
        flushBatch();
        m_batchLabel.clear();
        m_batchBefore = TimelineState();
    }
}

#include "previewcache.h"

#include <QTimer>

#include "audiopreview.h"
#include "colorlut.h"
#include "parallel.h"
#include "compositor.h"
#include "exporter.h"

#include <QByteArrayView>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <algorithm>

PreviewCache *PreviewCache::instance()
{
    // Render threads look previews up too; whichever thread asks first,
    // the object lives on the main thread with the interface.
    static PreviewCache *cache = [] {
        auto *created = new PreviewCache;
        if (QCoreApplication::instance())
            created->moveToThread(QCoreApplication::instance()->thread());
        return created;
    }();
    return cache;
}

// What a preview renders with: the sequence's preview size and quality.
static Exporter::Settings previewSettings(const SequenceSettings &look)
{
    Exporter::Settings settings;
    settings.quality = "best";
    settings.width = look.previewWidth;
    settings.height = look.previewHeight;
    settings.maxDepth = look.maxBitDepth;
    settings.maxQuality = look.maxRenderQuality;
    settings.captions = "keep";
    settings.metadata = "none";
    // A preview shows what the monitor shows: an effect not ready yet
    // (Remove Background without its model) leaves the clip as it is.
    settings.ignoreEffectProblems = true;
    return settings;
}

// Sequence Settings > Video Previews in ProRes or DNxHR: the preset, when
// ffmpeg has it. Only these previews smart render (untouched source in the
// same codec is copied, not encoded).
static QString intraPreviewPreset(const SequenceSettings &look)
{
    const QString wanted = look.previewFormat == "prores" ? "prores" : look.previewFormat == "dnxhr" ? "dnxhr" : QString();
    if (wanted.isEmpty())
        return {};
    for (const Exporter::Preset &p : Exporter::availablePresets())
        if (p.id == wanted)
            return wanted;
    return {};
}

PreviewCache::PreviewCache(QObject *parent)
    : QObject(parent)
{
    m_revalidatePool = new QThreadPool(this);
    m_revalidatePool->setMaxThreadCount(1);
    m_smartPool = new QThreadPool(this);
    m_smartPool->setMaxThreadCount(1);
    m_barTimer = new QTimer(this);
    m_barTimer->setSingleShot(true);
    m_barTimer->setInterval(120);
    connect(m_barTimer, &QTimer::timeout, this, [this] { updateBar(true); });
    m_revalidateTimer = new QTimer(this);
    m_revalidateTimer->setSingleShot(true);
    m_revalidateTimer->setInterval(150);
    connect(m_revalidateTimer, &QTimer::timeout, this, &PreviewCache::revalidateAsync);
}

PreviewCache::~PreviewCache()
{
    shutdown();
}

// The preview encoder that last produced a file, for this run of the app.
static QMutex g_workedLock;
static QString g_worked;

void PreviewCache::shutdown()
{
    m_cancel = true;
    m_revalidateGen.fetch_add(1, std::memory_order_acq_rel);
    if (m_revalidateTimer)
        m_revalidateTimer->stop();
    m_revalidatePending = false;
    if (m_revalidatePool) {
        m_revalidatePool->clear();
        m_revalidatePool->waitForDone();
    }
    m_revalidateRunning = false;
    if (m_smartPool) {
        m_smartPool->clear();
        m_smartPool->waitForDone();
    }
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

QString PreviewCache::directory() const
{
    return m_videoFolder.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_videoFolder;
}

QString PreviewCache::audioDirectory() const
{
    return m_audioFolder.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_audioFolder;
}

void PreviewCache::setFolders(const QString &video, const QString &audio)
{
    AudioPreviews::instance()->setFolder(audio.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : audio);
    if (video == m_videoFolder && audio == m_audioFolder)
        return;
    m_videoFolder = video;
    m_audioFolder = audio;
    m_all.clear();
    loadIndex();
    revalidate();
}

// ---- What a stretch of the sequence depends on -------------------------------------

namespace {

struct NestedJsonEntry {
    TimelineState state;
    QByteArray compactJson;
    quint64 lastUsed = 0;
};

constexpr int kMaxNestedJsonCache = 64;
QMutex g_nestedJsonMutex;
QHash<int, NestedJsonEntry> g_nestedJsonCache;
quint64 g_nestedJsonClock = 0;

bool visibleVideo(const TimelineState &state, const Clip &clip)
{
    return clip.video && clip.enabled && clip.track >= 0 && clip.track < state.tracks.size()
           && state.tracks[clip.track].video && !state.tracks[clip.track].hidden;
}

void collectNested(const SequenceSet &scene, int id, QSet<int> *seen)
{
    if (seen->contains(id))
        return;
    seen->insert(id);
    if (const TimelineState *state = scene.find(id))
        for (const Clip &clip : state->clips)
            if (clip.kind == "sequence")
                collectNested(scene, clip.sequenceId, seen);
}

// Interval boundaries: every point where the set of visible clips changes.
QVector<qint64> boundaries(const TimelineState &state, qint64 from, qint64 to)
{
    QVector<qint64> points{from, to};
    for (const Clip &clip : state.clips) {
        if (!visibleVideo(state, clip))
            continue;
        const ClipSpan span = clipSpan(state, clip);
        for (const qint64 p : {span.from, span.to, clip.start + clip.transIn, clip.end() - clip.transOut})
            if (p > from && p < to)
                points.append(p);
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    return points;
}

}

QByteArray PreviewCache::nestedSequenceJson(int id, const TimelineState &state)
{
    {
        QMutexLocker lock(&g_nestedJsonMutex);
        auto it = g_nestedJsonCache.find(id);
        if (it != g_nestedJsonCache.end() && it->state == state) {
            it->lastUsed = ++g_nestedJsonClock;
            return it->compactJson;
        }
    }
    const QByteArray compact = QJsonDocument(state.toJson()).toJson(QJsonDocument::Compact);
    {
        QMutexLocker lock(&g_nestedJsonMutex);
        auto it = g_nestedJsonCache.find(id);
        if (it != g_nestedJsonCache.end()) {
            it->state = state;
            it->compactJson = compact;
            it->lastUsed = ++g_nestedJsonClock;
            return compact;
        }
        if (g_nestedJsonCache.size() >= kMaxNestedJsonCache) {
            auto oldest = g_nestedJsonCache.begin();
            for (auto cur = g_nestedJsonCache.begin(); cur != g_nestedJsonCache.end(); ++cur)
                if (cur->lastUsed < oldest->lastUsed)
                    oldest = cur;
            g_nestedJsonCache.erase(oldest);
        }
        g_nestedJsonCache.insert(id, {state, compact, ++g_nestedJsonClock});
    }
    return compact;
}

QByteArray PreviewCache::signature(const SequenceSet &scene, qint64 from, qint64 to, QHash<QString, qint64> *mtimes)
{
    auto modified = [mtimes](const QString &path) -> qint64 {
        if (!mtimes)
            return QFileInfo(path).lastModified().toMSecsSinceEpoch();
        auto it = mtimes->constFind(path);
        if (it == mtimes->constEnd())
            it = mtimes->insert(path, QFileInfo(path).lastModified().toMSecsSinceEpoch());
        return *it;
    };
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return {};
    QJsonArray parts;
    parts.append(QJsonArray{state->width, state->height, state->fpsNum, state->fpsDen, double(from), double(to)});
    // Sequence Settings > Video Previews shape the files too.
    const SequenceSettings &look = state->settings;
    if (look.previewFormat != "auto" || look.previewWidth > 0 || look.maxBitDepth || look.maxRenderQuality)
        parts.append(QJsonArray{look.previewFormat, look.previewWidth, look.previewHeight, look.maxBitDepth, look.maxRenderQuality});
    QJsonArray tracks;
    for (const Track &track : state->tracks)
        tracks.append(track.video && !track.hidden);
    parts.append(tracks);
    // What draws over every clip: the Sequence Style, Color Mode's custom
    // groups, burned-in captions, the sequence's settings (working color
    // space, tone mapping) and the app's color management.
    {
        QJsonArray style;
        for (const Effect &effect : state->style.effects)
            style.append(effectToJson(effect));
        parts.append(QJsonObject{{"style", style}, {"styleEnabled", state->style.enabled}});
        QJsonArray groups;
        for (const TimelineState::ColorGroup &group : state->colorGroups) {
            QJsonArray ops, members;
            for (const Effect &effect : group.op.effects)
                ops.append(effectToJson(effect));
            for (const int member : group.members)
                members.append(member);
            groups.append(QJsonObject{{"ops", ops}, {"members", members}, {"enabled", group.op.enabled}});
        }
        parts.append(groups);
        QJsonArray captions;
        if (state->showCaptions) {
            for (const Caption &caption : state->captions)
                if (caption.end() > from && caption.start < to)
                    captions.append(captionToJson(caption));
            parts.append(captionStylesToJson(*state));
            parts.append(captionTracksToJson(*state));
        }
        parts.append(QJsonObject{{"showCaptions", state->showCaptions}, {"captions", captions}});
        parts.append(look.toJson());
        const colorpipe::Options &color = colorpipe::options();
        parts.append(QJsonArray{color.tetrahedral.load(), double(color.hdrWhite.load()), color.manageLog.load(), color.linearEffects.load(),
                                color.passthrough.load()});
    }
    QSet<int> nested;
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip))
            continue;
        const ClipSpan span = clipSpan(*state, clip);
        if (span.to <= from || span.from >= to)
            continue;
        // Names, labels and links don't change pixels; everything else does.
        QJsonArray effects;
        for (const Effect &effect : clip.effects)
            effects.append(effectToJson(effect));
        parts.append(QJsonObject{{"kind", clip.kind}, {"path", clip.path}, {"sequence", clip.sequenceId},
                                 {"track", clip.track}, {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                 {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse}, {"interpolation", clip.interpolation}, {"holdAt", clip.holdAt}, {"holdFilters", clip.holdFilters}, {"fit", clip.fit}, {"colorClip", QJsonObject::fromVariantMap(clip.colorClip)},
                                 {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                 {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
                                 {"transInSettings", QJsonObject::fromVariantMap(clip.transInSettings)},
                                 {"transOutSettings", QJsonObject::fromVariantMap(clip.transOutSettings)},
                                 {"modified", modified(clip.path)}});
        if (clip.kind == "sequence")
            collectNested(scene, clip.sequenceId, &nested);
    }
    // A nested sequence counts whole: any change inside it shows through.
    QList<int> ids(nested.begin(), nested.end());
    std::sort(ids.begin(), ids.end());
    const QByteArray baseJson = QJsonDocument(parts).toJson(QJsonDocument::Compact);
    if (ids.isEmpty())
        return QCryptographicHash::hash(baseJson, QCryptographicHash::Sha1).toHex();
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QByteArrayView(baseJson).first(baseJson.size() - 1));
    for (const int id : ids)
        if (const TimelineState *inner = scene.find(id)) {
            hash.addData(",");
            hash.addData(nestedSequenceJson(id, *inner));
        }
    hash.addData("]");
    return hash.result().toHex();
}

QVector<QByteArray> PreviewCache::signatures(const SequenceSet &scene, const QVector<QPair<qint64, qint64>> &ranges, QHash<QString, qint64> *mtimes)
{
    QVector<QByteArray> out(ranges.size());
    if (ranges.isEmpty())
        return out;
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return out;

    auto modified = [mtimes](const QString &path) -> qint64 {
        if (!mtimes)
            return QFileInfo(path).lastModified().toMSecsSinceEpoch();
        auto it = mtimes->constFind(path);
        if (it == mtimes->constEnd())
            it = mtimes->insert(path, QFileInfo(path).lastModified().toMSecsSinceEpoch());
        return *it;
    };

    auto jsonBytes = [](const QJsonValue &v) -> QByteArray {
        if (v.isArray())
            return QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact);
        if (v.isObject())
            return QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
        return {};
    };

    // Sequence-wide static header JSON bytes computed ONCE per batch (#123).
    const SequenceSettings &look = state->settings;
    const bool hasPreviewOpts = look.previewFormat != "auto" || look.previewWidth > 0 || look.maxBitDepth || look.maxRenderQuality;
    QByteArray midBeforeCaptions;
    {
        QJsonArray mid;
        if (hasPreviewOpts)
            mid.append(QJsonArray{look.previewFormat, look.previewWidth, look.previewHeight, look.maxBitDepth, look.maxRenderQuality});
        QJsonArray tracks;
        for (const Track &track : state->tracks)
            tracks.append(track.video && !track.hidden);
        mid.append(tracks);
        QJsonArray style;
        for (const Effect &effect : state->style.effects)
            style.append(effectToJson(effect));
        mid.append(QJsonObject{{"style", style}, {"styleEnabled", state->style.enabled}});
        QJsonArray groups;
        for (const TimelineState::ColorGroup &group : state->colorGroups) {
            QJsonArray ops, members;
            for (const Effect &effect : group.op.effects)
                ops.append(effectToJson(effect));
            for (const int member : group.members)
                members.append(member);
            groups.append(QJsonObject{{"ops", ops}, {"members", members}, {"enabled", group.op.enabled}});
        }
        mid.append(groups);
        if (state->showCaptions) {
            mid.append(captionStylesToJson(*state));
            mid.append(captionTracksToJson(*state));
        }
        midBeforeCaptions = QJsonDocument(mid).toJson(QJsonDocument::Compact);
        // Strip outer '[' and ']' so it splices directly into the outer array.
        if (midBeforeCaptions.size() >= 2)
            midBeforeCaptions = midBeforeCaptions.mid(1, midBeforeCaptions.size() - 2);
    }
    QByteArray midAfterCaptions;
    {
        QJsonArray tail;
        tail.append(look.toJson());
        const colorpipe::Options &color = colorpipe::options();
        tail.append(QJsonArray{color.tetrahedral.load(), double(color.hdrWhite.load()), color.manageLog.load(), color.linearEffects.load(),
                               color.passthrough.load()});
        midAfterCaptions = QJsonDocument(tail).toJson(QJsonDocument::Compact);
        if (midAfterCaptions.size() >= 2)
            midAfterCaptions = midAfterCaptions.mid(1, midAfterCaptions.size() - 2);
    }
    const QByteArray emptyCapsObj = QJsonDocument(QJsonObject{{"showCaptions", state->showCaptions}, {"captions", QJsonArray{}}}).toJson(QJsonDocument::Compact);

    // Index captions by start with prefix maxEnd (lazily serialized to JSON bytes once).
    struct CapEntry {
        const Caption *cap = nullptr;
        qint64 start = 0;
        qint64 end = 0;
        qint64 maxEnd = 0;
        int order = 0;
        bool hasJson = false;
        QByteArray json;
    };
    QVector<CapEntry> capIdx;
    if (state->showCaptions && !state->captions.isEmpty()) {
        capIdx.reserve(state->captions.size());
        for (int i = 0; i < state->captions.size(); ++i) {
            const Caption &c = state->captions[i];
            capIdx.append({&c, c.start, c.end(), c.end(), i, false, {}});
        }
        std::sort(capIdx.begin(), capIdx.end(), [](const CapEntry &a, const CapEntry &b) {
            return a.start != b.start ? a.start < b.start : a.order < b.order;
        });
        qint64 hi = std::numeric_limits<qint64>::min();
        for (CapEntry &e : capIdx) {
            hi = std::max(hi, e.end);
            e.maxEnd = hi;
        }
    }

    // Index visible video clips by span.from with prefix maxTo (lazily serialized to JSON bytes once).
    struct ClipEntry {
        const Clip *clip = nullptr;
        double from = 0;
        double to = 0;
        double maxTo = 0;
        int order = 0;
        bool hasJson = false;
        QByteArray json;
    };
    QVector<ClipEntry> clipIdx;
    clipIdx.reserve(state->clips.size());
    for (int i = 0; i < state->clips.size(); ++i) {
        const Clip &c = state->clips[i];
        if (!visibleVideo(*state, c))
            continue;
        const ClipSpan sp = clipSpan(*state, c);
        if (sp.to <= sp.from)
            continue;
        clipIdx.append({&c, double(sp.from), double(sp.to), double(sp.to), i, false, {}});
    }
    std::sort(clipIdx.begin(), clipIdx.end(), [](const ClipEntry &a, const ClipEntry &b) {
        return a.from != b.from ? a.from < b.from : a.order < b.order;
    });
    double clipHi = -std::numeric_limits<double>::infinity();
    for (ClipEntry &e : clipIdx) {
        clipHi = std::max(clipHi, e.to);
        e.maxTo = clipHi;
    }

    QHash<int, QByteArray> nestedJsonCache;
    QVector<int> capHits;
    QVector<int> clipHits;
    const QByteArray showCapSuffix = state->showCaptions ? QByteArrayLiteral("],\"showCaptions\":true}")
                                                         : QByteArrayLiteral("],\"showCaptions\":false}");
    for (int r = 0; r < ranges.size(); ++r) {
        const qint64 from = ranges[r].first;
        const qint64 to = ranges[r].second;
        QCryptographicHash hash(QCryptographicHash::Sha1);
        hash.addData("[");
        hash.addData(jsonBytes(QJsonArray{state->width, state->height, state->fpsNum, state->fpsDen, double(from), double(to)}));
        hash.addData(",");
        hash.addData(midBeforeCaptions);
        hash.addData(",");
        if (state->showCaptions) {
            capHits.clear();
            auto up = std::lower_bound(capIdx.begin(), capIdx.end(), to, [](const CapEntry &e, qint64 v) { return e.start < v; });
            for (int i = int(up - capIdx.begin()) - 1; i >= 0 && capIdx[i].maxEnd > from; --i)
                if (capIdx[i].end > from)
                    capHits.append(i);
            if (capHits.isEmpty()) {
                hash.addData(emptyCapsObj);
            } else {
                std::sort(capHits.begin(), capHits.end(), [&](int a, int b) { return capIdx[a].order < capIdx[b].order; });
                // Qt QJsonObject sorts keys alphabetically: "captions" before "showCaptions".
                hash.addData("{\"captions\":[");
                for (int k = 0; k < capHits.size(); ++k) {
                    if (k > 0)
                        hash.addData(",");
                    CapEntry &ce = capIdx[capHits[k]];
                    if (!ce.hasJson) {
                        ce.json = QJsonDocument(captionToJson(*ce.cap)).toJson(QJsonDocument::Compact);
                        ce.hasJson = true;
                    }
                    hash.addData(ce.json);
                }
                hash.addData(showCapSuffix);
            }
        } else {
            hash.addData(emptyCapsObj);
        }
        hash.addData(",");
        hash.addData(midAfterCaptions);

        clipHits.clear();
        auto cup = std::lower_bound(clipIdx.begin(), clipIdx.end(), double(to), [](const ClipEntry &e, double v) { return e.from < v; });
        for (int i = int(cup - clipIdx.begin()) - 1; i >= 0 && clipIdx[i].maxTo > double(from); --i)
            if (clipIdx[i].to > double(from))
                clipHits.append(i);
        std::sort(clipHits.begin(), clipHits.end(), [&](int a, int b) { return clipIdx[a].order < clipIdx[b].order; });

        QSet<int> nested;
        for (int idx : clipHits) {
            ClipEntry &ce = clipIdx[idx];
            const Clip &clip = *ce.clip;
            if (!ce.hasJson) {
                QJsonArray effects;
                for (const Effect &effect : clip.effects)
                    effects.append(effectToJson(effect));
                const QJsonObject obj{{"kind", clip.kind}, {"path", clip.path}, {"sequence", clip.sequenceId},
                                      {"track", clip.track}, {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                      {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse},
                                      {"interpolation", clip.interpolation}, {"holdAt", clip.holdAt}, {"holdFilters", clip.holdFilters},
                                      {"fit", clip.fit}, {"colorClip", QJsonObject::fromVariantMap(clip.colorClip)},
                                      {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                      {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
                                      {"transInSettings", QJsonObject::fromVariantMap(clip.transInSettings)},
                                      {"transOutSettings", QJsonObject::fromVariantMap(clip.transOutSettings)},
                                      {"modified", modified(clip.path)}};
                ce.json = QJsonDocument(obj).toJson(QJsonDocument::Compact);
                ce.hasJson = true;
            }
            hash.addData(",");
            hash.addData(ce.json);
            if (clip.kind == "sequence")
                collectNested(scene, clip.sequenceId, &nested);
        }
        QList<int> ids(nested.begin(), nested.end());
        std::sort(ids.begin(), ids.end());
        for (const int id : ids) {
            auto it = nestedJsonCache.constFind(id);
            if (it == nestedJsonCache.constEnd()) {
                if (const TimelineState *inner = scene.find(id))
                    it = nestedJsonCache.insert(id, nestedSequenceJson(id, *inner));
                else
                    continue;
            }
            hash.addData(",");
            hash.addData(*it);
        }
        hash.addData("]");
        out[r] = hash.result().toHex();
    }
    return out;
}

int PreviewCache::cost(const SequenceSet &scene, qint64 frame)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return 0;
    int layers = 0;
    bool heavy = false, live = false;
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip) || !clipSpan(*state, clip).active(double(frame)))
            continue;
        ++layers;
        if (clip.kind == "sequence" || clip.kind == "adjustment" || clip.item.value("adjustmentLayer").toBool())
            heavy = true;
        if (clip.speed != 1.0 || clip.reverse)
            live = true;
        if (frame < clip.start + clip.transIn || frame >= clip.end() - clip.transOut)
            live = true;
        for (const Effect &effect : clip.effects) {
            if (!effect.enabled)
                continue;
            if (effect.type == "blur" && effect.param("blurriness", 0) > 0)
                heavy = true;
            else if (effect.type == "motion" || effect.type == "opacity")
                live |= effect.param("blend", 0) != 0 || effects::hasMask(effect, 0);
            else if (effect.type != "volume" && effect.type != "panner" && effect.type != "channelGain" && effect.type != "timeRemap" && effect.type != "masks" && !effects::isLayer(effect.type))
                live = true;
        }
    }
    // The monitors composite layers on the GPU, so a few stacked clips play
    // live (yellow); red is for what really can't: nested sequences,
    // adjustment layers, blurs, or a deep stack.
    if (heavy || layers >= 5)
        return 2;
    return live || layers >= 2 ? 1 : 0;
}

// cost() at each of `points` (sorted), in one pass: each clip's own flags are
// worked out once, and only the clips under a point are looked at there.
// cost() for every interval scanned every clip each time, which on a
// 500-clip timeline cost the render bar 20 ms on every edit.
QVector<int> PreviewCache::costs(const SequenceSet &scene, const QVector<qint64> &points)
{
    QVector<int> out(points.size(), 0);
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return out;
    struct Item {
        ClipSpan span;
        qint64 transInEnd, transOutStart;
        bool heavy, live;
    };
    std::vector<Item> items;
    items.reserve(state->clips.size());
    // What a clip's effects make it cost, kept per clip while its effects
    // are the same shared data: an edit rescans only the clips it touched
    // (scanning all of them was 1.5 ms an edit at 500 clips). Holding the
    // effects keeps their data alive, so the pointer can't be reused.
    struct EffectCost {
        QVector<Effect> effects;
        bool heavy = false, live = false;
    };
    thread_local QHash<int, EffectCost> known;
    QHash<int, EffectCost> seen;
    seen.reserve(state->clips.size());
    for (const Clip &clip : state->clips) {
        if (!visibleVideo(*state, clip))
            continue;
        Item item{clipSpan(*state, clip), clip.start + clip.transIn, clip.end() - clip.transOut, false, false};
        if (item.span.to <= item.span.from)
            continue;
        if (clip.kind == "sequence" || clip.kind == "adjustment" || clip.item.value("adjustmentLayer").toBool())
            item.heavy = true;
        if (clip.speed != 1.0 || clip.reverse)
            item.live = true;
        EffectCost cost;
        const auto was = known.constFind(clip.id);
        if (was != known.constEnd() && was->effects.constData() == clip.effects.constData() && was->effects.size() == clip.effects.size()) {
            cost = *was;
        } else {
            cost.effects = clip.effects;
            for (const Effect &effect : clip.effects) {
                if (!effect.enabled)
                    continue;
                if (effect.type == "blur" && effect.param("blurriness", 0) > 0)
                    cost.heavy = true;
                else if (effect.type == "motion" || effect.type == "opacity")
                    cost.live |= effect.param("blend", 0) != 0 || effects::hasMask(effect, 0);
                else if (effect.type != "volume" && effect.type != "panner" && effect.type != "channelGain" && effect.type != "timeRemap" && effect.type != "masks" && !effects::isLayer(effect.type))
                    cost.live = true;
            }
        }
        item.heavy |= cost.heavy;
        item.live |= cost.live;
        seen.insert(clip.id, cost);
        items.push_back(item);
    }
    known = std::move(seen);
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.span.from < b.span.from; });
    std::vector<const Item *> active;
    size_t next = 0;
    for (int i = 0; i < points.size(); ++i) {
        const qint64 frame = points[i];
        while (next < items.size() && items[next].span.from <= frame)
            active.push_back(&items[next++]);
        std::erase_if(active, [frame](const Item *item) { return !item->span.active(double(frame)); });
        int layers = 0;
        bool heavy = false, live = false;
        for (const Item *item : active) {
            ++layers;
            heavy |= item->heavy;
            live |= item->live || frame < item->transInEnd || frame >= item->transOutStart;
        }
        out[i] = heavy || layers >= 5 ? 2 : live || layers >= 2 ? 1 : 0;
    }
    return out;
}

// ---- Scene and validity --------------------------------------------------------------

void PreviewCache::setScene(const SequenceSet &scene)
{
    if (!m_indexLoaded)
        loadIndex();
    {
        // Under the lock: render threads read the scene in lookup().
        QMutexLocker lock(&m_mutex);
        m_scene = scene;
        m_validFresh = false;
    }
    m_revalidateGen.fetch_add(1, std::memory_order_acq_rel);
    // The audio previews are re-signed with the rest below; until then the
    // live mix plays (cheap: no signing here).
    m_audioToken = AudioPreviews::instance()->invalidate();
    // Re-signed once the edits pause, or every half second through a long
    // stream of them (automation written while playing), off the GUI thread.
    if (!m_revalidateTimer->isActive())
        m_pendingSince.start();
    if (m_pendingSince.elapsed() >= 500) {
        m_pendingSince.restart();
        revalidateAsync();
    } else {
        m_revalidateTimer->start();
    }
    // The bar's red and yellow follow the edit now; its green follows
    // once the previews are re-signed.
    m_barDirty = true;
    if (!m_barTimer->isActive())
        m_barTimer->start();
}

void PreviewCache::flushPending()
{
    bool fresh = true;
    {
        QMutexLocker lock(&m_mutex);
        fresh = m_validFresh;
    }
    if (m_revalidateTimer->isActive() || m_revalidateRunning || m_revalidatePending || !fresh)
        revalidate();
}

// The previews on disk are listed in an index beside them, so they're used
// again in the next session while their stretch is unchanged.
void PreviewCache::loadIndex()
{
    m_indexLoaded = true;
    QFile file(directory() + "/index.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = value.toObject();
        const QString path = directory() + "/" + QFileInfo(o.value("file").toString()).fileName();
        if (QFileInfo::exists(path))
            m_all.append({qint64(o.value("from").toDouble()), qint64(o.value("to").toDouble()),
                          o.value("signature").toString().toLatin1(), path});
    }
}

void PreviewCache::saveIndex() const
{
    QJsonArray list;
    for (const Segment &segment : m_all)
        list.append(QJsonObject{{"from", double(segment.from)}, {"to", double(segment.to)},
                                {"signature", QString::fromLatin1(segment.signature)},
                                {"file", QFileInfo(segment.path).fileName()}});
    QDir().mkpath(directory());
    QFile file(directory() + "/index.json");
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
}

void PreviewCache::rebuildValidIndexLocked()
{
    m_validIndex.clear();
    m_validIndex.reserve(m_valid.size());
    for (int i = 0; i < m_valid.size(); ++i)
        m_validIndex.append({m_valid[i], i, m_valid[i].to});
    std::sort(m_validIndex.begin(), m_validIndex.end(), [](const IndexedSegment &a, const IndexedSegment &b) {
        return a.segment.from != b.segment.from ? a.segment.from < b.segment.from : a.order < b.order;
    });
    qint64 maxTo = std::numeric_limits<qint64>::min();
    for (IndexedSegment &e : m_validIndex) {
        maxTo = std::max(maxTo, e.segment.to);
        e.maxTo = maxTo;
    }
    if (const TimelineState *state = m_scene.find(m_scene.root)) {
        m_validFpsNum = std::max(1, state->fpsNum);
        m_validFpsDen = std::max(1, state->fpsDen);
    }
}

void PreviewCache::revalidate()
{
    m_revalidateTimer->stop();
    m_revalidatePending = false;
    m_revalidateGen.fetch_add(1, std::memory_order_acq_rel);
    // The audio previews re-sign on the same schedule (that was a hash of
    // the whole mix per preview on every drag step too).
    AudioPreviews::instance()->setScene(m_scene);
    QVector<Segment> valid;
    // The media's modification times are kept two seconds between passes:
    // a drag revalidates every 150 ms, and each pass statted every file
    // under every preview again, on this thread.
    if (!m_mtimesClock.isValid() || m_mtimesClock.elapsed() > 2000) {
        m_mtimes.clear();
        m_mtimesClock.restart();
        ++m_mtimesEpoch;
    }
    sweepMissing();
    if (!m_all.isEmpty()) {
        QVector<QPair<qint64, qint64>> ranges;
        ranges.reserve(m_all.size());
        for (const Segment &segment : std::as_const(m_all))
            ranges.append({segment.from, segment.to});
        const QVector<QByteArray> sigs = signatures(m_scene, ranges, &m_mtimes);
        valid.reserve(m_all.size());
        for (int i = 0; i < m_all.size(); ++i)
            if (sigs[i] == m_all[i].signature)
                valid.append(m_all[i]);
    }
    {
        QMutexLocker lock(&m_mutex);
        m_valid = valid;
        m_validRoot = m_scene.root;
        m_validFresh = true;
        rebuildValidIndexLocked();
    }
    m_barDirty = true;
    // Started by the first edit of a burst and not restarted by the rest:
    // a long drag's bar still follows it, a few times a second.
    if (!m_barTimer->isActive())
        m_barTimer->start();
}

void PreviewCache::revalidateAsync()
{
    m_revalidateTimer->stop();
    if (m_revalidateRunning) {
        m_revalidatePending = true;
        return;
    }
    m_revalidatePending = false;
    if (!m_mtimesClock.isValid() || m_mtimesClock.elapsed() > 2000) {
        m_mtimes.clear();
        m_mtimesClock.restart();
        ++m_mtimesEpoch;
    }
    sweepMissing();
    const quint64 gen = m_revalidateGen.load(std::memory_order_acquire);
    const quint64 audioToken = m_audioToken;
    const quint64 mtimesEpoch = m_mtimesEpoch;
    const SequenceSet scene = m_scene;
    const QVector<Segment> all = m_all;
    const QHash<QString, qint64> mtimesSnapshot = m_mtimes;
    m_revalidateRunning = true;
    QPointer<PreviewCache> self(this);
    m_revalidatePool->start([self, gen, audioToken, mtimesEpoch, scene, all, mtimesSnapshot] {
        // Re-sign audio previews off the GUI thread (guarded by scene token and generation).
        AudioPreviews::instance()->setSceneForToken(scene, audioToken);

        QVector<Segment> valid;
        QHash<QString, qint64> mtimes = mtimesSnapshot;
        bool computed = false;
        if (self && gen == self->m_revalidateGen.load(std::memory_order_acquire)) {
            if (!all.isEmpty()) {
                QVector<QPair<qint64, qint64>> ranges;
                ranges.reserve(all.size());
                for (const Segment &segment : all)
                    ranges.append({segment.from, segment.to});
                const QVector<QByteArray> sigs = signatures(scene, ranges, &mtimes);
                valid.reserve(all.size());
                for (int i = 0; i < all.size(); ++i)
                    if (sigs[i] == all[i].signature)
                        valid.append(all[i]);
            }
            computed = true;
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, gen, mtimesEpoch, root = scene.root, valid = std::move(valid), mtimes = std::move(mtimes), computed] {
            if (!self)
                return;
            self->m_revalidateRunning = false;
            if (computed && mtimesEpoch == self->m_mtimesEpoch)
                self->m_mtimes = mtimes;
            if (computed && gen == self->m_revalidateGen.load(std::memory_order_acquire)) {
                {
                    QMutexLocker lock(&self->m_mutex);
                    self->m_valid = valid;
                    self->m_validRoot = root;
                    self->m_validFresh = true;
                    self->rebuildValidIndexLocked();
                }
                self->m_barDirty = true;
                if (!self->m_barTimer->isActive())
                    self->m_barTimer->start();
            }
            if (self->m_revalidatePending) {
                self->m_revalidatePending = false;
                self->revalidateAsync();
            }
        }, Qt::QueuedConnection);
    });
}

void PreviewCache::sweepMissing()
{
    // Preview files gone from disk leave the index for good. Looked for on
    // an I/O thread, every five seconds at most: the stat of each one ran
    // here on every edit.
    if (m_sweeping || m_all.isEmpty() || (m_sweepClock.isValid() && m_sweepClock.elapsed() < 5000))
        return;
    m_sweeping = true;
    m_sweepClock.restart();
    QStringList paths;
    paths.reserve(m_all.size());
    for (const Segment &segment : std::as_const(m_all))
        paths.append(segment.path);
    QPointer<PreviewCache> self(this);
    ioPool()->start([self, paths] {
        QSet<QString> gone;
        for (const QString &path : paths)
            if (!QFileInfo::exists(path))
                gone.insert(path);
        QMetaObject::invokeMethod(qApp, [self, gone] {
            if (!self)
                return;
            self->m_sweeping = false;
            if (gone.isEmpty())
                return;
            const qsizetype before = self->m_all.size();
            self->m_all.removeIf([&](const Segment &segment) { return gone.contains(segment.path); });
            if (self->m_all.size() == before)
                return;
            self->saveIndex();
            self->m_revalidateGen.fetch_add(1, std::memory_order_acq_rel);
            {
                QMutexLocker lock(&self->m_mutex);
                self->m_valid.removeIf([&](const Segment &segment) { return gone.contains(segment.path); });
                self->rebuildValidIndexLocked();
            }
            if (self->m_revalidateRunning)
                self->m_revalidatePending = true;
            self->m_barDirty = true;
            if (!self->m_barTimer->isActive())
                self->m_barTimer->start();
        }, Qt::QueuedConnection);
    });
}

void PreviewCache::updateBar(bool announce)
{
    if (!m_barDirty)
        return;
    m_barDirty = false;
    QVector<Segment> valid;
    {
        QMutexLocker lock(&m_mutex);
        valid = m_valid;
    }
    // The render bar: cost per interval, then green over valid previews.
    // The intervals and their costs are kept while the root's clips and
    // tracks are the same (a finished preview only moves the green), and
    // the previews are swept in order alongside the intervals (each piece
    // looked through every preview before, intervals x previews).
    struct Piece { qint64 from, to; int kind; }; // 0 rendered, 1 live, 2 heavy
    QVector<Piece> pieces;
    if (const TimelineState *state = m_scene.find(m_scene.root)) {
        // Same scene (states compare by their shared parts, so this is
        // cheap when nothing changed): the intervals and costs stand.
        if (!m_barSceneValid || m_barScene.root != m_scene.root || !(m_barScene.sequences == m_scene.sequences)) {
            m_barPoints = boundaries(*state, 0, state->duration());
            m_barLevels = costs(m_scene, m_barPoints);
            m_barScene = m_scene;
            m_barSceneValid = true;
            startSmartForecast();
        }
        const QVector<qint64> &points = m_barPoints;
        const QVector<int> &levels = m_barLevels;
        std::sort(valid.begin(), valid.end(), [](const Segment &a, const Segment &b) { return a.from < b.from; });
        auto push = [&](qint64 from, qint64 to, int kind) {
            if (to <= from)
                return;
            if (!pieces.isEmpty() && pieces.last().kind == kind && pieces.last().to == from) {
                pieces.last().to = to;
                return;
            }
            pieces.append({from, to, kind});
        };
        int at = 0; // the first preview that may still cover what's ahead
        for (int i = 0; i + 1 < points.size(); ++i) {
            qint64 from = points[i];
            const qint64 to = points[i + 1];
            const int level = levels[i];
            // Previews cut through intervals, so walk them in pieces.
            while (from < to) {
                while (at < valid.size() && valid[at].to <= from)
                    ++at;
                const Segment *covering = nullptr;
                qint64 next = to;
                for (int k = at; k < valid.size() && valid[k].from < next; ++k) {
                    if (valid[k].from <= from && valid[k].to > from) {
                        if (!covering || valid[k].to > covering->to)
                            covering = &valid[k];
                    } else if (valid[k].from > from) {
                        next = valid[k].from;
                    }
                }
                if (covering) {
                    const qint64 end = std::min(to, covering->to);
                    push(from, end, 0);
                    from = end;
                } else {
                    if (level > 0)
                        push(from, next, level == 2 ? 2 : 1);
                    from = next;
                }
            }
        }
    }
    // Stretches a preview render would copy from the source (smart
    // rendering) show as such, over live or plain media; rendered stays.
    if (!m_smart.isEmpty() && m_barSceneValid) {
        QVector<qint64> cuts;
        cuts.reserve(2 * (pieces.size() + m_smart.size()));
        for (const Piece &p : std::as_const(pieces))
            cuts << p.from << p.to;
        for (const auto &span : std::as_const(m_smart))
            cuts << span.first << span.second;
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        QVector<Piece> layered;
        layered.reserve(pieces.size() + m_smart.size());
        int pi = 0, si = 0;
        for (int i = 0; i + 1 < cuts.size(); ++i) {
            const qint64 a = cuts[i], b = cuts[i + 1];
            while (pi < pieces.size() && pieces[pi].to <= a)
                ++pi;
            while (si < m_smart.size() && m_smart[si].second <= a)
                ++si;
            const bool inPiece = pi < pieces.size() && pieces[pi].from <= a;
            const bool smart = si < m_smart.size() && m_smart[si].first <= a;
            const int kind = inPiece && pieces[pi].kind == 0 ? 0 : smart ? 3 : inPiece ? pieces[pi].kind : -1;
            if (kind < 0)
                continue;
            if (!layered.isEmpty() && layered.last().kind == kind && layered.last().to == a)
                layered.last().to = b;
            else
                layered.append({a, b, kind});
        }
        pieces = layered;
    }
    QVariantList bar;
    bar.reserve(pieces.size());
    for (const Piece &p : std::as_const(pieces))
        bar.append(QVariantMap{{"from", p.from}, {"to", p.to},
                               {"state", p.kind == 0 ? QStringLiteral("rendered") : p.kind == 2 ? QStringLiteral("heavy")
                                         : p.kind == 3 ? QStringLiteral("smart") : QStringLiteral("live")}});
    // Most edits leave the bar as it was: a new list each time re-ran every
    // segment's bindings in the ruler.
    if (bar == m_bar)
        return;
    m_bar = bar;
    if (announce)
        emit changed();
}

void PreviewCache::startSmartForecast()
{
    const quint64 generation = ++m_smartGeneration;
    const TimelineState *state = m_scene.find(m_scene.root);
    const QString preset = state ? intraPreviewPreset(state->settings) : QString();
    m_smartPool->clear(); // only the newest scene's forecast is worth running
    if (preset.isEmpty()) {
        m_smart.clear();
        return;
    }
    // Probing the media (one ffprobe per file, then cached) stays off the
    // interface thread; the bar picks the answer up when it comes.
    Exporter::Settings settings = previewSettings(state->settings);
    settings.usePreviews = false;
    const SequenceSet scene = m_scene;
    const qint64 duration = state->duration();
    QPointer<PreviewCache> self(this);
    m_smartPool->start([self, generation, scene, preset, settings, duration] {
        QVector<QPair<qint64, qint64>> spans;
        for (const QVariant &v : Exporter::smartRenderForecastFor(scene, preset, 0, duration, settings)) {
            const QVariantMap span = v.toMap();
            if (span.value("status").toString() != QLatin1String("eligible"))
                continue;
            const qint64 from = span.value("from").toLongLong(), to = span.value("to").toLongLong();
            if (!spans.isEmpty() && spans.last().second == from)
                spans.last().second = to;
            else
                spans.append({from, to});
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, generation, spans] {
            if (!self || generation != self->m_smartGeneration || spans == self->m_smart)
                return;
            self->m_smart = spans;
            self->m_barDirty = true;
            self->updateBar(true);
        }, Qt::QueuedConnection);
    });
}

QVariantList PreviewCache::renderBar() const
{
    // Asked before the timer ran: made now (quietly, this is a read).
    if (m_barDirty)
        const_cast<PreviewCache *>(this)->updateBar(false);
    return m_bar;
}

bool PreviewCache::lookup(int root, qint64 frame, QString *path, qint64 *us) const
{
    QMutexLocker lock(&m_mutex);
    if (root != m_validRoot || !m_validFresh || m_validIndex.isEmpty())
        return false;
    // O(log N) binary search + prefix maxTo walk preserving original m_valid order (#122).
    const auto up = std::upper_bound(m_validIndex.cbegin(), m_validIndex.cend(), frame,
                                     [](qint64 f, const IndexedSegment &e) { return f < e.segment.from; });
    const IndexedSegment *best = nullptr;
    for (int i = int(up - m_validIndex.cbegin()) - 1; i >= 0 && m_validIndex[i].maxTo > frame; --i) {
        const IndexedSegment &cand = m_validIndex[i];
        if (frame >= cand.segment.from && frame < cand.segment.to)
            if (!best || cand.order < best->order)
                best = &cand;
    }
    if (!best)
        return false;
    *path = best->segment.path;
    *us = (frame - best->segment.from) * 1'000'000 * m_validFpsDen / m_validFpsNum;
    return true;
}

bool PreviewCache::previewFor(const SequenceSet &scene, qint64 from, qint64 to, QString *path, double *startSeconds) const
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return false;
    Segment found;
    {
        QMutexLocker lock(&m_mutex);
        if (scene.root != m_validRoot)
            return false;
        const auto it = std::find_if(m_valid.cbegin(), m_valid.cend(), [&](const Segment &s) { return s.from <= from && to <= s.to; });
        if (it == m_valid.cend())
            return false;
        found = *it;
    }
    // Re-signed once per segment and scene: the exporter asks for every
    // stretch it renders, and each signature is a JSON + SHA-1 + a stat per
    // clip. A scene that compares equal (by its shared parts) was checked.
    bool verified = false;
    {
        QMutexLocker lock(&m_mutex);
        // Within half a minute (the signature also stats the media: a file
        // replaced on disk is noticed by the next full check).
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (const Verified &v : std::as_const(m_verified))
            if (now - v.at < 30'000 && v.path == found.path && v.signature == found.signature && v.scene.root == scene.root && v.scene.sequences == scene.sequences) {
                verified = true;
                break;
            }
    }
    if (!verified) {
        if (signature(scene, found.from, found.to) != found.signature)
            return false;
        QMutexLocker lock(&m_mutex);
        if (m_verified.size() >= 16)
            m_verified.removeFirst();
        m_verified.append({scene, found.path, found.signature, QDateTime::currentMSecsSinceEpoch()});
    }
    if (!QFileInfo::exists(found.path))
        return false;
    *path = found.path;
    *startSeconds = double(state->framesToUs(from - found.from)) / 1e6;
    return true;
}

// ---- Rendering -------------------------------------------------------------------------

void PreviewCache::render(qint64 from, qint64 to, int minCost)
{
    if (m_busy)
        return;
    flushPending();
    const TimelineState *state = m_scene.find(m_scene.root);
    if (!state)
        return;
    from = std::max<qint64>(0, from);
    to = std::min(to < 0 ? state->duration() : to, state->duration());
    // Runs of frames that need effects and have no preview yet.
    struct Run { qint64 from, to; };
    QVector<Run> runs;
    {
        QMutexLocker lock(&m_mutex);
        const QVector<qint64> points = boundaries(*state, from, to);
        const QVector<int> levels = costs(m_scene, points);
        for (int i = 0; i + 1 < points.size(); ++i) {
            const qint64 a = points[i], b = points[i + 1];
            if (levels[i] < std::max(1, minCost))
                continue;
            bool covered = false;
            for (const Segment &segment : std::as_const(m_valid))
                covered |= segment.from <= a && segment.to >= b;
            if (covered)
                continue;
            if (!runs.isEmpty() && runs.last().to == a)
                runs.last().to = b;
            else
                runs.append({a, b});
        }
    }
    if (runs.isEmpty()) {
        emit message(tr("Nothing here needs rendering."));
        return;
    }
    QDir().mkpath(directory());
    const SequenceSet scene = m_scene;
    const QString folder = directory();
    const QString audioFolder = audioDirectory();
    QDir().mkpath(audioFolder);
    // A GPU encoder first (NVIDIA, AMD, Intel, Apple); x264 when none is there or
    // it refuses (NVENC has a minimum frame size, for one).
    // Sequence Settings > Video Previews picks ProRes or DNxHR instead.
    const SequenceSettings look = state->settings;
    QStringList presets;
    const QString wanted = look.previewFormat == "prores" ? "prores" : look.previewFormat == "dnxhr" ? "dnxhr" : QString();
    for (const Exporter::Preset &p : Exporter::availablePresets())
        if (wanted.isEmpty() ? (p.id == "h264_nvenc" || p.id == "h264_amf" || p.id == "h264_qsv" || p.id == "h264_videotoolbox" || p.id == "h264_vaapi" || p.id == "h264_mf" || p.id == "h264") : p.id == wanted)
            presets.append(p.id);
    if (presets.isEmpty() && !wanted.isEmpty())
        for (const Exporter::Preset &p : Exporter::availablePresets())
            if (p.id == "h264")
                presets.append(p.id);
    // NVIDIA, AMD, Intel, Apple, then x264.
    const auto rank = [](const QString &id) {
        return id == "h264_nvenc" ? 0 : id == "h264_amf" ? 1 : id == "h264_qsv" ? 2 : id == "h264_videotoolbox" ? 3 : id == "h264_vaapi" ? 4
               : id == "h264_mf" ? 5 : 6;
    };
    std::stable_sort(presets.begin(), presets.end(), [&](const QString &a, const QString &b) { return rank(a) < rank(b); });
    if (presets.isEmpty()) {
        emit message(tr("Rendering previews needs an H.264 encoder in ffmpeg."));
        return;
    }
    qint64 total = 0;
    for (const Run &run : runs)
        total += run.to - run.from;

    m_cancel = false;
    m_busy = true;
    m_progress = 0;
    emit busyChanged();
    emit progressChanged();
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
    QPointer<PreviewCache> self(this);
    m_thread = QThread::create([self, this, scene, runs, folder, audioFolder, presets, total, look] {
        const Exporter::Settings settings = previewSettings(look);
        qint64 done = 0;
        int rendered = 0;
        QString error;
        for (const Run &run : runs) {
            const QByteArray key = signature(scene, run.from, run.to);
            const QString path = folder + "/" + QString::fromLatin1(key.left(24)) + "." + Exporter::presetById(presets.first()).extension;
            auto report = [&](double value) {
                const double overall = (done + value * (run.to - run.from)) / double(std::max<qint64>(1, total));
                QMetaObject::invokeMethod(self, [self, overall] {
                    if (self && std::abs(overall - self->m_progress) > 0.005) {
                        self->m_progress = overall;
                        emit self->progressChanged();
                    }
                }, Qt::QueuedConnection);
                return !m_cancel.load();
            };
            bool ok = QFileInfo::exists(path);
            // From the encoder that made the last preview: a GPU encoder
            // that refuses (no sessions left, a size it lacks) refused every
            // segment again before x264 got its turn.
            QStringList order = presets;
            {
                QMutexLocker lock(&g_workedLock);
                if (const qsizetype at = order.indexOf(g_worked); at > 0)
                    order.move(at, 0);
            }
            for (const QString &preset : std::as_const(order)) {
                if (ok || m_cancel)
                    break;
                error.clear();
                ok = Exporter::run(scene, run.from, run.to, path, preset, report, &error, true, {}, nullptr, settings);
                if (ok) {
                    QMutexLocker lock(&g_workedLock);
                    g_worked = Exporter::lastRunFellBack() && presets.contains("h264") ? QStringLiteral("h264") : preset;
                }
            }
            if (!ok)
                break;
            done += run.to - run.from;
            ++rendered;
            QMetaObject::invokeMethod(self, [self, run, key, path] {
                if (!self)
                    return;
                self->m_all.append({run.from, run.to, key, path});
                self->saveIndex();
                bool fresh = true;
                {
                    QMutexLocker lock(&self->m_mutex);
                    fresh = self->m_validFresh;
                }
                // Only the new preview is signed against the scene (each run
                // re-signed every preview before); an edit pending re-signs
                // everything anyway.
                if (self->m_revalidateTimer->isActive() || self->m_revalidateRunning || self->m_revalidatePending
                    || !fresh || PreviewCache::signature(self->m_scene, run.from, run.to) != key) {
                    self->flushPending();
                } else {
                    self->m_revalidateGen.fetch_add(1, std::memory_order_acq_rel);
                    {
                        QMutexLocker lock(&self->m_mutex);
                        self->m_valid.append({run.from, run.to, key, path});
                        self->rebuildValidIndexLocked();
                    }
                    self->m_barDirty = true;
                    if (!self->m_barTimer->isActive())
                        self->m_barTimer->start();
                }
            }, Qt::QueuedConnection);
            // Render audio when rendering video: the stretch's mix as well
            // (after the video is indexed, so a failed or canceled audio
            // render doesn't orphan a finished video preview).
            if (AudioPreviews::instance()->enabled()
                && !AudioPreviews::instance()->render(scene, run.from, run.to, audioFolder, [this](double) { return !m_cancel.load(); }))
                break;
        }
        QMetaObject::invokeMethod(self, [self, rendered, error] {
            if (!self)
                return;
            self->m_busy = false;
            emit self->busyChanged();
            if (!error.isEmpty() && !self->m_cancel)
                emit self->message(tr("Rendering stopped: %1").arg(error));
            else if (rendered > 0)
                emit self->message(tr("Rendered %n preview(s).", "", rendered));
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

int PreviewCache::audioPreviewCount() const
{
    return AudioPreviews::instance()->validCount();
}

void PreviewCache::renderAudio(qint64 from, qint64 to)
{
    if (m_busy)
        return;
    const TimelineState *state = m_scene.find(m_scene.root);
    if (!state)
        return;
    from = std::max<qint64>(0, from);
    to = std::min(to < 0 ? state->duration() : to, state->duration());
    if (to <= from) {
        emit message(tr("Nothing here needs rendering."));
        return;
    }
    const SequenceSet scene = m_scene;
    const QString audioFolder = audioDirectory();
    QDir().mkpath(audioFolder);
    m_cancel = false;
    m_busy = true;
    m_progress = 0;
    emit busyChanged();
    emit progressChanged();
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
    }
    QPointer<PreviewCache> self(this);
    m_thread = QThread::create([self, this, scene, from, to, audioFolder] {
        const bool ok = AudioPreviews::instance()->render(scene, from, to, audioFolder, [self, this](double value) {
            QMetaObject::invokeMethod(self, [self, value] {
                if (self && std::abs(value - self->m_progress) > 0.005) {
                    self->m_progress = value;
                    emit self->progressChanged();
                }
            }, Qt::QueuedConnection);
            return !m_cancel.load();
        });
        QMetaObject::invokeMethod(self, [self, ok] {
            if (!self)
                return;
            self->m_busy = false;
            emit self->busyChanged();
            emit self->changed();
            if (ok)
                emit self->message(tr("Rendered the audio."));
            else if (!self->m_cancel)
                emit self->message(tr("Couldn't render the audio."));
        }, Qt::QueuedConnection);
    });
    m_thread->start();
}

void PreviewCache::deleteRange(qint64 from, qint64 to)
{
    AudioPreviews::instance()->remove(from, to);
    const qsizetype before = m_all.size();
    m_all.removeIf([&](const Segment &segment) {
        const bool overlaps = segment.from < to && segment.to > from;
        if (overlaps) {
            // Other sequences may share the file only if they match exactly,
            // so it can go.
            QFile::remove(segment.path);
        }
        return overlaps;
    });
    if (m_all.size() != before) {
        saveIndex();
        revalidate();
    }
}

void PreviewCache::deleteAll()
{
    m_cancel = true;
    AudioPreviews::instance()->removeAll();
    m_all.clear();
    // The folder renamed aside at once and deleted on a worker (gigabytes
    // of render files took seconds on the GUI thread).
    const QString folder = directory();
    const QString aside = folder + QStringLiteral(".deleting-%1").arg(QDateTime::currentMSecsSinceEpoch());
    if (QFileInfo(folder).isDir() && QDir().rename(folder, aside))
        ioPool()->start([aside] { QDir(aside).removeRecursively(); });
    else
        QDir(folder).removeRecursively();
    saveIndex();
    revalidate();
    emit message(tr("Deleted the render files."));
}

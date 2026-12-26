#include "hdrsoft.h"
#include "compositor.h"
#include "clicksound.h"
#include "fx_modern.h"
#include "ofxhost.h"
#include "imageedit.h"
#include "imageload.h"
#include "interfacefont.h"
#include "shapelayer.h"
#include "textpath.h"
#include "captionanim.h"
#include "audiorack.h"
#include "apppaths.h"

#include "maskshape.h"
#include "colorlut.h"
#include <atomic>
#include <QHash>

#include "audiopreview.h"
#include "audiotap.h"
#include "fx_auto.h"
#include "generators.h"
#include "fx_reframe.h"
#include "screenfx.h"
#include "behaviors.h"
#include "motionblur.h"
#include "typewriterfx.h"
#include "parenting.h"
#include "expressions.h"
#include "previewcache.h"

#include "audiodecoder.h"
#include "audiofx.h"
#include "mediainfo.h"
#include "mediajobs.h"
#include "videodecoder.h"
#include "parallel.h"
#include "wideloop.h"
#include "pixelblur.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QImageReader>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QRawFont>
#include <QVarLengthArray>
#include <QTextLayout>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QMutex>
#include <QTextBoundaryFinder>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QtMath>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <limits>
#include <deque>
#include <functional>
#include <QMap>

namespace {

// Set on the GUI thread, read on render and decode threads: always copied
// out under its lock (a QString assigned while another thread copies it can
// tear).
QMutex &cacheDirectoryMutex()
{
    static QMutex mutex;
    return mutex;
}

QString &cacheDirectoryStorage()
{
    static QString directory = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    return directory;
}

QString cacheDirectory()
{
    QMutexLocker lock(&cacheDirectoryMutex());
    return cacheDirectoryStorage();
}

qint64 decoderKey(int sequenceId, int clipId) { return (qint64(sequenceId) << 32) | quint32(clipId); }

}

// ---- Transitions ------------------------------------------------------------------

ClipSpan clipSpan(const TimelineState &state, const Clip &clip)
{
    ClipSpan span{clip.start, clip.end()};
    const qint64 in = qMin(clip.transIn, clip.duration);
    const qint64 out = qMin(clip.transOut, clip.duration);
    if (in > 0 && state.adjacentBefore(clip))
        span.from = qMax<qint64>(0, clip.start - transitionLead(clip, true));
    if (out > 0 && state.adjacentAfter(clip))
        span.to = clip.end() + (out - transitionLead(clip, false));
    return span;
}

EdgeState edgeState(const TimelineState &state, const Clip &clip, double frame, bool audio)
{
    EdgeState s;
    const qint64 inLength = qMin(clip.transIn, clip.duration);
    const qint64 outLength = qMin(clip.transOut, clip.duration);
    auto dip = [&](const QString &type) { return type == "dipBlack" || type == "dipWhite"; };

    // The incoming side: the clip appears.
    if (inLength > 0) {
        const bool neighbor = state.adjacentBefore(clip);
        const double from = neighbor ? double(clip.start - transitionLead(clip, true)) : double(clip.start);
        if (frame >= from && frame < from + inLength) {
            const QString type = audio ? clip.transInType : transitions::drawnType(clip.transInType, clip.transInSettings);
            double t = qBound(0.0, (frame - from + 0.5) / inLength, 1.0);
            if (!audio)
                t = transitions::shapedProgress(type, clip.transInSettings, t);
            if (audio) {
                s.opacity *= transitions::audioFadeGain(type, t, true);
            } else if (transitions::twoSided(type)) {
                // Drawn from both pictures by transitions::pairLayers().
            } else if (dip(type)) {
                s.dipColor = type == "dipWhite" ? Qt::white : Qt::black;
                if (neighbor) {
                    if (t < 0.5)
                        s.opacity = 0;
                    else
                        s.dip = qMax(s.dip, 2 * (1 - t));
                } else {
                    s.dip = qMax(s.dip, 1 - t);
                }
            } else if (type == "crossZoom") {
                // Zooms out from close-up while the cut happens mid-way.
                s.zoom = 1 + 3 * (1 - t);
                s.opacity *= qBound(0.0, (t - 0.4) / 0.2, 1.0);
            } else if (type == "morphCut" && neighbor) {
                // Morph Cut: once its background render is ready, the
                // build shows motion-compensated in-betweens of the frames
                // either side of the cut, face-aligned and with the face
                // carried from one place to the other (MediaJobs). Until then
                // both sides hold their frame at the cut (the last outgoing
                // one, the first incoming one) and cross-fade with an ease
                // while both push in slightly and back out.
                s.hold = double(clip.start);
                s.opacity *= t * t * (3 - 2 * t);
                s.zoom = 1 + 0.04 * std::sin(t * M_PI);
                // Once its render is in the cache, the build shows that
                // instead (see morphCutJob()).
                s.morph = t;
            } else {
                s.opacity *= t;
            }
        }
    }
    // The outgoing side: the clip leaves.
    if (outLength > 0) {
        const bool neighbor = state.adjacentAfter(clip);
        const double from = neighbor ? double(clip.end() - transitionLead(clip, false)) : double(clip.end() - outLength);
        if (frame >= from && frame < from + outLength) {
            const QString type = audio ? clip.transOutType : transitions::drawnType(clip.transOutType, clip.transOutSettings);
            double t = qBound(0.0, (frame - from + 0.5) / outLength, 1.0);
            if (!audio)
                t = transitions::shapedProgress(type, clip.transOutSettings, t);
            if (audio) {
                s.opacity *= transitions::audioFadeGain(type, t, false);
            } else if (dip(type)) {
                s.dipColor = type == "dipWhite" ? Qt::white : Qt::black;
                if (neighbor) {
                    if (t < 0.5)
                        s.dip = qMax(s.dip, 2 * t);
                    else
                        s.opacity = 0;
                } else {
                    s.dip = qMax(s.dip, t);
                }
            } else if (transitions::twoSided(type)) {
                // Drawn from both pictures by transitions::pairLayers().
            } else if (!neighbor) {
                s.opacity *= 1 - t; // a free edge fades out
            } else if (type == "crossZoom") {
                s.zoom = 1 + 3 * t;
            } else if (type == "morphCut") {
                s.hold = double(clip.end() - 1);
                s.zoom = 1 + 0.04 * std::sin(t * M_PI);
            }
            // Other types: the incoming clip draws over this one, which stays.
        }
    }
    return s;
}

bool morphCutJob(const TimelineState &state, const Clip &clip, MediaJob *job)
{
    const Clip *before = state.adjacentBefore(clip);
    if (!before || clip.transInType != "morphCut" || clip.kind != "media" || before->kind != "media" || clip.sourceUs < 0
        || before->sourceUs < 0 || clip.path.isEmpty() || before->path.isEmpty())
        return false;
    const double frameSeconds = double(state.fpsDen) / qMax(1, state.fpsNum);
    auto seconds = [&](const Clip &c, double frame) {
        const double source = qBound(0.0, c.sourceAt(frame), double(state.sourceFrames(c) - 1));
        return source * frameSeconds * MediaInfo::interpretation(c.path);
    };
    *job = MediaJob::morphCut(before->path, seconds(*before, double(before->end() - 1)), clip.path,
                              seconds(clip, double(clip.start)), int(qMax<qint64>(1, qMin(clip.transIn, clip.duration))),
                              state.width, state.height);
    return true;
}

bool pixelBlurJob(const TimelineState &state, const Clip &clip, const QString &source, MediaJob *job)
{
    const Effect *blur = clip.effect("pixelMotionBlur");
    if (!blur || !blur->enabled || clip.kind != "media" || clip.sourceUs < 0 || clip.path.isEmpty())
        return false;
    const double angle = blur->param("useSequence", 0) >= 0.5 ? state.settings.shutterAngle : blur->param("shutterAngle", 0);
    // Interpret Footage changes how fast the source plays, so the shutter
    // spans that many more or fewer of its frames. Time remapping is
    // variable; the clip's own speed stands in for it.
    const double exposure = pixelblur::exposure(angle, MediaInfo::knownFps(clip.path) * MediaInfo::interpretation(clip.path),
                                                state.fps(), clip.speed);
    if (exposure < 0.01)
        return false;
    *job = MediaJob::pixelBlur(source, exposure, int(blur->param("samples", 0)), int(blur->param("detail", 0)));
    job->owner = kPixelBlurOwner + clip.path + "|" + QString::number(clip.id);
    return true;
}

QSet<QString> pixelBlurOwners(const SequenceSet &scene)
{
    QSet<QString> owners;
    for (const TimelineState &state : scene.sequences)
        for (const Clip &clip : state.clips)
            if (const Effect *blur = clip.effect("pixelMotionBlur"); blur && blur->enabled)
                owners.insert(kPixelBlurOwner + clip.path + "|" + QString::number(clip.id));
    return owners;
}

double clipStrength(const TimelineState &state, const Clip &clip, double frame, bool audio)
{
    return edgeState(state, clip, frame, audio).opacity;
}

// ---- Compositor -------------------------------------------------------------------

Compositor::Compositor(RenderOptions options)
    : m_options(options)
{
}

Compositor::~Compositor() = default;

namespace {
QMutex &offlineMutex() { static QMutex mutex; return mutex; }
QSet<QString> &offlineSet() { static QSet<QString> set; return set; }
}

namespace {
std::atomic<quint64> g_offlineGeneration{1};
}

void Compositor::setForcedOffline(const QSet<QString> &paths)
{
    QMutexLocker lock(&offlineMutex());
    offlineSet() = paths;
    ++g_offlineGeneration;
}

bool Compositor::forcedOffline(const QString &path)
{
    // A copy of the set per thread, taken again only after it changes: asked
    // several times per clip per frame, each a lock of the global mutex.
    thread_local QSet<QString> mine;
    thread_local quint64 seen = 0;
    if (const quint64 now = g_offlineGeneration.load(std::memory_order_acquire); now != seen) {
        QMutexLocker lock(&offlineMutex());
        mine = offlineSet();
        seen = g_offlineGeneration.load();
    }
    return !mine.isEmpty() && mine.contains(path);
}

QString Compositor::cacheDirectoryPath()
{
    return cacheDirectory();
}

void Compositor::setCacheDirectory(const QString &directory)
{
    if (!directory.isEmpty()) {
        QMutexLocker lock(&cacheDirectoryMutex());
        cacheDirectoryStorage() = directory;
    }
}

QString Compositor::proxyPathFor(const QString &path)
{
    const QFileInfo info(path);
    const QByteArray key = (path + QString::number(info.size()) + QString::number(info.lastModified().toMSecsSinceEpoch())).toUtf8();
    return cacheDirectory() + "/proxies/" + QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(20) + ".mp4";
}

namespace {
std::atomic<quint64> g_fileEpoch{1};
QMutex g_changedMutex;
QHash<QString, quint64> g_changedAt;
quint64 g_allChangedAt = 0; // every file, e.g. a color pipeline change
std::atomic<quint64> g_imageStatCount{0};
std::atomic<quint64> g_graphicRenderCount{0};
std::atomic<quint64> g_captionRenderCount{0};
std::atomic<quint64> g_fontDbQueryCount{0};
}

Compositor::CacheStats Compositor::cacheStats()
{
    return {
        g_imageStatCount.load(std::memory_order_relaxed),
        g_graphicRenderCount.load(std::memory_order_relaxed),
        g_captionRenderCount.load(std::memory_order_relaxed),
        g_fontDbQueryCount.load(std::memory_order_relaxed),
    };
}

// File freshness stamp for graphic image layers, throttled to once per
// 1,000 ms per path and bypassed immediately on Compositor::fileChanged(path)
// or Compositor::flushFrames(). Missing files are never cached so a newly
// created or relinked image appears immediately.
static Compositor::FileStamp cachedFileStamp(const QString &path)
{
    if (path.isEmpty())
        return {};
    struct Entry {
        Compositor::FileStamp stamp;
        qint64 checkedMs = 0;
        quint64 epoch = 0;
    };
    static QMutex mutex;
    static QHash<QString, Entry> known;
    static QElapsedTimer clock;

    const auto fileChangeEpoch = [&path]() {
        QMutexLocker changedLock(&g_changedMutex);
        return std::max(g_allChangedAt, g_changedAt.value(path, quint64(0)));
    };

    QMutexLocker lock(&mutex);
    if (!clock.isValid())
        clock.start();
    const qint64 now = clock.elapsed();
    const quint64 globalEpoch = g_fileEpoch.load(std::memory_order_relaxed);
    if (const auto it = known.find(path); it != known.end() && now - it->checkedMs < 1000) {
        if (it->epoch == globalEpoch)
            return it->stamp;
        const quint64 changeEp = fileChangeEpoch();
        if (changeEp <= it->stamp.changeEpoch) {
            it->epoch = globalEpoch;
            return it->stamp;
        }
    }
    const quint64 epochBefore = g_fileEpoch.load(std::memory_order_acquire);
    const quint64 changeBefore = fileChangeEpoch();
    lock.unlock();

    g_imageStatCount.fetch_add(1, std::memory_order_relaxed);
    const QFileInfo info(path);
    const bool exists = info.exists();
    Compositor::FileStamp stamp;
    stamp.exists = exists;
    stamp.changeEpoch = changeBefore;
    if (exists) {
        stamp.modifiedMs = info.lastModified().toMSecsSinceEpoch();
        stamp.size = info.size();
    }

    lock.relock();
    if (!exists) {
        known.remove(path);
        return stamp;
    }
    const qint64 checked = clock.elapsed();
    if (g_fileEpoch.load(std::memory_order_acquire) == epochBefore || fileChangeEpoch() == changeBefore) {
        if (known.size() > 4096)
            known.clear();
        known.insert(path, {stamp, checked, epochBefore});
    }
    return stamp;
}

static bool isGraphicLayerEffect(const Effect &e)
{
    return effects::isLayer(e.type) || e.type == QLatin1String("spacer");
}

static bool sameGraphicLayers(const QVector<Effect> &a, const QVector<Effect> &b)
{
    if (a.isSharedWith(b))
        return true;
    qsizetype ia = 0, ib = 0;
    while (true) {
        while (ia < a.size() && !isGraphicLayerEffect(a[ia]))
            ++ia;
        while (ib < b.size() && !isGraphicLayerEffect(b[ib]))
            ++ib;
        if (ia == a.size() || ib == b.size())
            return ia == a.size() && ib == b.size();
        if (!(a[ia] == b[ib]))
            return false;
        ++ia;
        ++ib;
    }
}

void Compositor::flushFrames()
{
    MediaInfo::forgetProbes(); // e.g. Source Settings: the file probes differently
    QMutexLocker lock(&g_changedMutex);
    g_allChangedAt = ++g_fileEpoch;
}

void Compositor::fileChanged(const QString &path)
{
    QMutexLocker lock(&g_changedMutex);
    g_changedAt.insert(path, ++g_fileEpoch);
}

// The proxy a clip plays with proxies on, or empty: asked for every media
// clip on every frame, so the answer (two stats and a SHA-1) is kept a couple
// of seconds per file, or until the file is marked changed. A proxy that
// finishes rendering shows up within that time.
static QString existingProxy(const QString &path)
{
    struct Entry {
        QString proxy; // empty: none on disk
        qint64 checkedMs = 0;
        quint64 epoch = 0;
    };
    static QMutex mutex;
    static QHash<QString, Entry> known;
    static QElapsedTimer clock;
    QMutexLocker lock(&mutex);
    if (!clock.isValid())
        clock.start();
    const qint64 now = clock.elapsed();
    if (const auto it = known.constFind(path); it != known.constEnd() && now - it->checkedMs < 2000) {
        bool changed = false;
        if (g_fileEpoch.load(std::memory_order_relaxed) != it->epoch) {
            QMutexLocker changedLock(&g_changedMutex);
            changed = g_allChangedAt > it->epoch || g_changedAt.value(path, 0) > it->epoch;
        }
        if (!changed)
            return it->proxy;
    }
    const quint64 epoch = g_fileEpoch.load();
    lock.unlock();
    QString proxy = Compositor::proxyPathFor(path);
    if (!QFileInfo::exists(proxy))
        proxy.clear();
    lock.relock();
    if (known.size() > 4096)
        known.clear();
    known.insert(path, {proxy, now, epoch});
    return proxy;
}

// A render job's output file is there: asked per clip per frame, so the
// answer is kept a second (a stat per clip per frame before).
// Set while listing what an export must render first: then every output
// is looked at on disk (an export must not trust a second-old answer).
static thread_local bool t_exactOutputs = false;

static bool outputReady(const QString &path)
{
    if (t_exactOutputs)
        return QFileInfo::exists(path);
    static QMutex mutex;
    struct Known { bool ready; qint64 at; quint64 epoch; };
    static QHash<QString, Known> known;
    static QElapsedTimer clock;
    QMutexLocker lock(&mutex);
    if (!clock.isValid())
        clock.start();
    const qint64 now = clock.elapsed();
    // A finished job marks its output changed (a new file epoch): asked again then.
    const quint64 epoch = g_fileEpoch.load(std::memory_order_relaxed);
    if (const auto it = known.constFind(path); it != known.constEnd() && now - it->at < 1000 && it->epoch == epoch)
        return it->ready;
    lock.unlock();
    const bool ready = QFileInfo::exists(path);
    lock.relock();
    if (known.size() > 4096)
        known.clear();
    // Only "there" is kept: a missing output is the job still to come (a
    // few clips), and it must be seen the moment it lands.
    if (ready)
        known.insert(path, {ready, now, epoch});
    return ready;
}

// QFontDatabase::hasFamily per text layer and caption per render took the
// font database's lock each time: the answer is kept per family (fonts
// installed while running are found after a few seconds).
bool Compositor::fontInstalled(const QString &family)
{
    static QMutex mutex;
    static QHash<QString, QPair<bool, qint64>> known;
    static QElapsedTimer clock;
    QMutexLocker lock(&mutex);
    if (!clock.isValid())
        clock.start();
    const qint64 now = clock.elapsed();
    if (const auto it = known.constFind(family); it != known.constEnd() && (it->first || now - it->second < 5000))
        return it->first;
    lock.unlock();
    g_fontDbQueryCount.fetch_add(1, std::memory_order_relaxed);
    const bool installed = QFontDatabase::hasFamily(family) || InterfaceFont::loadBundled(family);
    lock.relock();
    known.insert(family, {installed, now});
    return installed;
}

bool Compositor::stale(const QString &path, quint64 *epoch)
{
    // The common case costs one atomic read: nothing changed since.
    const quint64 now = g_fileEpoch.load(std::memory_order_relaxed);
    if (*epoch == now)
        return false;
    QMutexLocker lock(&g_changedMutex);
    const bool changed = g_allChangedAt > *epoch || g_changedAt.value(path, 0) > *epoch;
    *epoch = now;
    return changed;
}

void PrerollInbox::setGeneration(quint64 generation)
{
    if (m_generation.load(std::memory_order_relaxed) == generation)
        return;
    std::deque<Ready> dropped;
    {
        std::lock_guard lock(m_mutex);
        m_generation.store(generation, std::memory_order_relaxed);
        dropped.swap(m_ready);
        recount();
    }
    m_done.notify_all();
}

bool PrerollInbox::begin(quint64 generation, qint64 key)
{
    std::lock_guard lock(m_mutex);
    if (generation != m_generation.load(std::memory_order_relaxed))
        return false;
    m_pending[key] = generation;
    recount();
    return true;
}

void PrerollInbox::finish(quint64 generation, qint64 key, std::vector<Ready> made)
{
    std::vector<Ready> dropped; // decoders close outside the lock
    {
        std::lock_guard lock(m_mutex);
        if (auto it = m_pending.find(key); it != m_pending.end() && it->second == generation)
            m_pending.erase(it);
        if (generation == m_generation.load(std::memory_order_relaxed)) {
            for (Ready &r : made) {
                for (auto it = m_ready.begin(); it != m_ready.end();)
                    it = it->key == r.key ? (dropped.push_back(std::move(*it)), m_ready.erase(it)) : std::next(it);
                m_ready.push_back(std::move(r));
            }
            while (m_ready.size() > kMaxReady) {
                dropped.push_back(std::move(m_ready.front()));
                m_ready.pop_front();
            }
        } else {
            dropped = std::move(made);
        }
        recount();
    }
    m_done.notify_all();
}

std::unique_ptr<VideoDecoder> PrerollInbox::take(qint64 key, const QString &path, quint64 *epoch)
{
    std::unique_lock lock(m_mutex);
    m_done.wait_for(lock, std::chrono::seconds(1), [&] {
        const auto it = m_pending.find(key);
        return it == m_pending.end() || it->second != m_generation.load(std::memory_order_relaxed);
    });
    for (auto it = m_ready.begin(); it != m_ready.end(); ++it) {
        if (it->key != key || it->path != path)
            continue;
        std::unique_ptr<VideoDecoder> decoder = std::move(it->decoder);
        *epoch = it->epoch;
        m_ready.erase(it);
        recount();
        return decoder;
    }
    return nullptr;
}

void Compositor::preroll(const SequenceSet &scene, int clipId, qint64 frame, double scale, RenderOptions options,
                         PrerollInbox &inbox, quint64 generation)
{
    const qint64 key = decoderKey(scene.root, clipId);
    if (!inbox.begin(generation, key))
        return;
    std::vector<PrerollInbox::Ready> made;
    try {
        // The seek runs in the software twin (paused), far quicker to seek
        // than a hardware decoder; playing, the twin plays on from there
        // while it keeps up (VideoDecoder::setPreferSoftware). Opened
        // paused, no GPU decoder opens until playback needs one (#68).
        options.paused = true;
        options.draft = false;
        options.backgroundJobs = false;
        Compositor worker(options);
        worker.m_onlyClip = clipId;
        worker.layers(scene, frame, scale);
        for (auto &[k, entry] : worker.m_video)
            if (entry.decoder && entry.decoder->isOpen())
                made.push_back({k, entry.path, std::move(entry.decoder), entry.epoch});
    } catch (...) {
        made.clear();
    }
    inbox.finish(generation, key, std::move(made));
}

VideoDecoder *Compositor::video(qint64 key, const QString &path)
{
    if (m_preroll && !m_preroll->empty()) {
        quint64 epoch = 0;
        if (std::unique_ptr<VideoDecoder> ready = m_preroll->take(key, path, &epoch)) {
            VideoEntry entry{std::move(ready), path, m_tick, epoch};
            return m_video.insert_or_assign(key, std::move(entry)).first->second.decoder.get();
        }
    }
    auto it = m_video.find(key);
    if (it == m_video.end() || it->second.path != path || stale(path, &it->second.epoch)) {
        // Opened paused (a monitor at rest, a preroll), a GPU stream opens
        // only its software twin; the hardware decoder waits for playback.
        VideoEntry entry{std::make_unique<VideoDecoder>(path, m_options.hardwareDecode, m_options.paused), path, 0, g_fileEpoch.load()};
        it = m_video.insert_or_assign(key, std::move(entry)).first;
    }
    it->second.used = m_tick;
    return it->second.decoder.get();
}

AudioDecoder *Compositor::audio(qint64 key, const QString &path, int channels, bool raw)
{
    auto it = m_audio.find(key);
    if (it == m_audio.end() || it->second.path != path || stale(path, &it->second.epoch)
        || it->second.decoder->raw() != raw || (raw && it->second.decoder->outputChannels() != channels)) {
        // A clip that's over leaves its decoder to the next one from the same
        // file: a sequence cut from one recording opened it at every cut.
        auto idle = m_audio.end();
        for (auto other = m_audio.begin(); other != m_audio.end(); ++other) {
            const AudioEntry &entry = other->second;
            if (other->first != key && entry.used + 4 < m_tick && entry.path == path && entry.decoder->raw() == raw
                && entry.decoder->outputChannels() == (raw ? std::clamp(channels, 1, 32) : channels == 6 ? 6 : 2)
                && (idle == m_audio.end() || entry.used < idle->second.used))
                idle = other;
        }
        // Its file changed since it was opened: gone, not handed on (asking
        // marks it as told, so left here it would pass for a current one).
        if (idle != m_audio.end() && stale(path, &idle->second.epoch)) {
            m_audio.erase(idle);
            idle = m_audio.end();
        }
        if (idle != m_audio.end() && idle->second.decoder->reuse()) {
            AudioEntry entry = std::move(idle->second);
            m_audio.erase(idle);
            it = m_audio.insert_or_assign(key, std::move(entry)).first;
        } else {
            AudioEntry entry{std::make_unique<AudioDecoder>(path, m_rate, channels, raw), path, 0, g_fileEpoch.load()};
            it = m_audio.insert_or_assign(key, std::move(entry)).first;
        }
    }
    it->second.used = m_tick;
    return it->second.decoder.get();
}

void Compositor::clearDecoders()
{
    m_video.clear();
    m_audio.clear();
    m_audioFx.clear();
    m_frozen.clear();
    m_lfeState.clear();
    m_echoFrames.clear();
    m_titles.clear();
    m_videoPlans.clear();
    m_mixPlans.clear();
    m_stretchShifts.clear();
    m_stretchOnsets.clear();
    m_styled = {};
    m_captions.clear();
    m_bannerKey.clear();
    m_bannerImage = {};
}

void Compositor::trim(quint64 keepAfter)
{
    // The least recently used first, in one sorted pass (a scan per
    // eviction before), and only what wasn't used since keepAfter.
    auto prune = [keepAfter](auto &map, size_t limit) {
        if (map.size() <= limit)
            return;
        std::vector<std::pair<quint64, qint64>> idle;
        for (const auto &[key, entry] : map)
            if (entry.used < keepAfter)
                idle.push_back({entry.used, key});
        const size_t excess = std::min(idle.size(), map.size() - limit);
        std::partial_sort(idle.begin(), idle.begin() + excess, idle.end());
        for (size_t i = 0; i < excess; ++i)
            map.erase(idle[i].second);
    };
    prune(m_video, size_t(qMax(2, m_options.maxDecoders)));
    prune(m_audio, size_t(qMax(4, m_options.maxDecoders * 2)));
    // Titles too: the oldest drawn go, not whichever hashes first (a long
    // title-heavy sequence re-rendered graphics still on screen).
    prune(m_titles, 64);
    // Echo frames of clips that weren't drawn lately.
    for (auto it = m_echoFrames.begin(); it != m_echoFrames.end();)
        it = it->second.used < keepAfter ? m_echoFrames.erase(it) : std::next(it);
}

QImage Compositor::captionImage(const QString &text, QSize size)
{
    return captionImage(text, size, CaptionStyle());
}

QImage Compositor::captionImage(const QString &text, QSize size, const CaptionStyle &style, QRectF safe)
{
    QImage image(size.expandedTo(QSize(16, 9)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // Captions without a style of their own use Graphics > Closed
    // Captions' default font.
    QString family = style.font;
    if (style.id == 0 && !effects::graphicsOptions().captionFont.isEmpty())
        family = effects::graphicsOptions().captionFont;
    QFont font(fontInstalled(family) ? family : QStringLiteral("Noto Sans"));
    font.setPixelSize(std::max(6, int(image.height() * style.size / 100.0)));
    font.setWeight(style.bold ? QFont::Bold : QFont::Medium);
    font.setItalic(style.italic);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const double margin = image.height() * style.margin / 100.0;
    const bool top = style.position == "Top";
    const int halign = style.align == "Left" ? Qt::AlignLeft : style.align == "Right" ? Qt::AlignRight : Qt::AlignHCenter;
    const int flags = halign | (top ? Qt::AlignTop : Qt::AlignBottom) | Qt::TextWordWrap;
    QRectF textArea(image.width() * 0.1, top ? margin : 0, image.width() * 0.8, image.height() - margin);
    if (safe.isValid()) {
        // A broadcast standard's captions stay inside its safe area.
        const double left = std::max(textArea.left(), safe.left() * image.width());
        const double right = std::min(textArea.right(), safe.right() * image.width());
        const double upper = top ? std::max(margin, safe.top() * image.height()) : safe.top() * image.height();
        const double lower = top ? safe.bottom() * image.height() : std::min(image.height() - margin, safe.bottom() * image.height());
        textArea = QRectF(left, upper, std::max(1.0, right - left), std::max(1.0, lower - upper));
    }
    QRectF box = metrics.boundingRect(textArea, flags, text);
    const double pad = font.pixelSize() * 0.3;
    if (style.backgroundOpacity > 0) {
        QColor bg(style.background);
        bg.setAlphaF(std::clamp(style.backgroundOpacity / 100.0, 0.0, 1.0));
        painter.fillRect(box.adjusted(-pad, -pad * 0.5, pad, pad * 0.5), bg);
    }
    if (style.outline > 0) {
        // Outlined text: the lines as paths, stroked under the fill.
        QPainterPath path;
        const QStringList lines = text.split('\n');
        const double lineHeight = metrics.lineSpacing();
        double y = box.top() + metrics.ascent();
        for (const QString &line : lines) {
            const double w = metrics.horizontalAdvance(line);
            const double x = halign == Qt::AlignLeft ? box.left() : halign == Qt::AlignRight ? box.right() - w : box.center().x() - w / 2;
            path.addText(x, y, font, line);
            y += lineHeight;
        }
        QPen pen(QColor(style.outlineColor), font.pixelSize() * style.outline / 100.0 * 2);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.strokePath(path, pen);
        painter.fillPath(path, QColor(style.color));
        return image;
    }
    painter.setPen(QColor(style.color));
    painter.drawText(textArea, flags, text);
    return image;
}

// A clear picture `size` big, the same one while the size holds (so the
// GPU keeps its upload): Transparent Video's, for effects to draw on.
static QImage clearPicture(QSize size)
{
    thread_local QImage kept;
    if (kept.size() != size) {
        kept = QImage(size, QImage::Format_ARGB32_Premultiplied);
        kept.fill(Qt::transparent);
    }
    return kept;
}

// A synthetic clip's picture size in sequence pixels: its New Item width
// and height (the sequence's when unset), widened by its pixel aspect
// over the sequence's.
static QSizeF itemSize(const Clip &clip, const TimelineState &state)
{
    const double w = clip.item.value("width", state.width).toDouble(), h = clip.item.value("height", state.height).toDouble();
    const double par = clip.item.value("pixelAspect", state.settings.pixelAspect).toDouble();
    if (w < 1 || h < 1)
        return QSizeF(state.width, state.height);
    return QSizeF(w * par / std::max(0.1, state.settings.pixelAspect), h);
}

Compositor::LeaderStyle Compositor::LeaderStyle::from(const QVariantMap &item)
{
    LeaderStyle style;
    auto color = [&](const char *key, QColor &out) {
        const QColor c(item.value(key).toString());
        if (c.isValid())
            out = c;
    };
    color("wipeColor", style.wipe);
    color("backgroundColor", style.background);
    color("lineColor", style.line);
    color("targetColor", style.target);
    color("numeralColor", style.numeral);
    return style;
}

QImage Compositor::leaderImage(QSize size, double seconds, double fps, double total, const LeaderStyle &style)
{
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    const double pop = std::max(0.0, total - 2);
    const int count = 2 + int(std::ceil(pop - seconds - 1e-9));
    // After the "2" frame: black until the program starts.
    if (count < 2 || (count == 2 && seconds - pop >= 1.0 / std::max(1.0, fps)))
        return image;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF bounds(QPointF(0, 0), QSizeF(image.size()));
    const QPointF center = bounds.center();
    const double radius = std::min(bounds.width(), bounds.height()) * 0.42;
    painter.fillRect(bounds, style.background);
    const bool counting = count <= 8;
    if (counting) {
        // The sweep: the wipe color turning clockwise from twelve o'clock.
        const double turn = 1 - (pop - seconds - std::floor(pop - seconds));
        const QRectF circle(center.x() - radius * 2, center.y() - radius * 2, radius * 4, radius * 4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(style.wipe);
        painter.drawPie(circle, 90 * 16, -int((turn >= 1 ? 0 : turn) * 360 * 16));
    }
    const double line = std::max(1.0, bounds.height() / 300);
    painter.setPen(QPen(style.line, line));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(QPointF(center.x(), 0), QPointF(center.x(), bounds.height()));
    painter.drawLine(QPointF(0, center.y()), QPointF(bounds.width(), center.y()));
    painter.setPen(QPen(style.target, line));
    painter.drawEllipse(center, radius, radius);
    painter.drawEllipse(center, radius * 0.86, radius * 0.86);
    if (!counting)
        return image;
    QFont font("Noto Sans");
    font.setPixelSize(std::max(8, int(radius * 1.2)));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(style.numeral);
    painter.drawText(bounds, Qt::AlignCenter, QString::number(count));
    return image;
}

QImage Compositor::barsImage(QSize size)
{
    // SMPTE-style bars: seven 75% bars over the PLUGE strip.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    const QColor top[] = {QColor(191, 191, 191), QColor(191, 191, 0), QColor(0, 191, 191), QColor(0, 191, 0),
                          QColor(191, 0, 191), QColor(191, 0, 0), QColor(0, 0, 191)};
    const double w = image.width() / 7.0, h = image.height();
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(i * w, 0, w + 1, h * 0.67), top[i]);
    const QColor middle[] = {QColor(0, 0, 191), QColor(19, 19, 19), QColor(191, 0, 191), QColor(19, 19, 19),
                             QColor(0, 191, 191), QColor(19, 19, 19), QColor(191, 191, 191)};
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(i * w, h * 0.67, w + 1, h * 0.08), middle[i]);
    const QColor bottom[] = {QColor(0, 33, 76), QColor(255, 255, 255), QColor(50, 0, 106), QColor(19, 19, 19),
                             QColor(9, 9, 9), QColor(19, 19, 19), QColor(29, 29, 29), QColor(19, 19, 19)};
    const double bw[] = {1.25, 1.25, 1.25, 1.5, 0.33, 0.33, 0.34, 1.0};
    double x = 0;
    for (int i = 0; i < 8; ++i) {
        painter.fillRect(QRectF(x * w, h * 0.75, bw[i] * w + 1, h * 0.25), bottom[i]);
        x += bw[i];
    }
    return image;
}

QImage Compositor::hdBarsImage(QSize size)
{
    // ARIB STD-B28 / SMPTE RP 219: 40% gray sides around seven 75% bars,
    // then a 100% cyan / 75% white / blue row, a yellow / ramp / red row,
    // and the bottom row with 100% white and the PLUGE steps.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    const double W = image.width(), H = image.height();
    const double d = W / 8, c = W * 3 / 28; // side width, bar width
    const QColor gray40(104, 104, 104), gray15(41, 41, 41), black(16, 16, 16);
    // Row 1, 7/12 of the height.
    const double h1 = H * 7 / 12, h2 = H / 12, h3 = H / 12;
    painter.fillRect(QRectF(0, 0, d + 1, h1), gray40);
    const QColor bars[] = {QColor(180, 180, 180), QColor(180, 180, 16), QColor(16, 180, 180), QColor(16, 180, 16),
                           QColor(180, 16, 180), QColor(180, 16, 16), QColor(16, 16, 180)};
    for (int i = 0; i < 7; ++i)
        painter.fillRect(QRectF(d + i * c, 0, c + 1, h1), bars[i]);
    painter.fillRect(QRectF(W - d, 0, d + 1, h1), gray40);
    // Row 2: 100% cyan, 75% white, 100% blue.
    painter.fillRect(QRectF(0, h1, d + 1, h2), QColor(16, 235, 235));
    painter.fillRect(QRectF(d, h1, 7 * c + 1, h2), QColor(180, 180, 180));
    painter.fillRect(QRectF(W - d, h1, d + 1, h2), QColor(16, 16, 235));
    // Row 3: 100% yellow, a black-to-white ramp, 100% red.
    painter.fillRect(QRectF(0, h1 + h2, d + 1, h3), QColor(235, 235, 16));
    QLinearGradient ramp(d, 0, d + 7 * c, 0);
    ramp.setColorAt(0, black);
    ramp.setColorAt(1, QColor(235, 235, 235));
    painter.fillRect(QRectF(d, h1 + h2, 7 * c + 1, h3), ramp);
    painter.fillRect(QRectF(W - d, h1 + h2, d + 1, h3), QColor(235, 16, 16));
    // Row 4: 15% gray, black, 100% white, black, PLUGE (-2%, 0, +2%, 0, +4%), black, 15% gray.
    const double y4 = h1 + h2 + h3, h4 = H - y4;
    struct Step { double width; QColor color; };
    const Step steps[] = {{d, gray15}, {c * 1.5, black}, {c * 2, QColor(235, 235, 235)}, {c * 5 / 6, black},
                          {c / 3, QColor(12, 12, 12)}, {c / 3, black}, {c / 3, QColor(20, 20, 20)}, {c / 3, black},
                          {c / 3, QColor(25, 25, 25)}, {c, black}, {d, gray15}};
    double x = 0;
    for (const Step &step : steps) {
        painter.fillRect(QRectF(x, y4, step.width + 1, h4), step.color);
        x += step.width;
    }
    return image;
}

QImage Compositor::offlineImage(const QString &name, QSize size)
{
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor("#7a1f1f"));
    QPainter painter(&image);
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPixelSize(qMax(10, image.height() / 14));
    painter.setFont(font);
    painter.drawText(image.rect(), Qt::AlignCenter, QObject::tr("Media offline") + "\n" + QFileInfo(name).fileName());
    return image;
}

namespace {

// How well `reference` lines up with eight places of `window`, `stride`
// samples apart: for each, every other sample's products added up in order,
// so eight at once give what one at a time does, to the bit.
constexpr int kShiftsAtOnce = 8;
A1_WIDE_LOOP void matchShifts(const float *__restrict window, const float *__restrict reference, int compare, int stride,
                              double *__restrict sum, double *__restrict energy)
{
    double sums[kShiftsAtOnce] = {}, energies[kShiftsAtOnce];
    std::fill(energies, energies + kShiftsAtOnce, 1e-9);
    if (stride == 1) {
        for (int i = 0; i < compare; i += 2)
            for (int k = 0; k < kShiftsAtOnce; ++k) {
                const float w = window[i + k];
                sums[k] += w * reference[i];
                energies[k] += w * w;
            }
    } else {
        for (int i = 0; i < compare; i += 2)
            for (int k = 0; k < kShiftsAtOnce; ++k) {
                const float w = window[i + k * stride];
                sums[k] += w * reference[i];
                energies[k] += w * w;
            }
    }
    std::copy(sums, sums + kShiftsAtOnce, sum);
    std::copy(energies, energies + kShiftsAtOnce, energy);
}

// One step of sixteen lines blurred side by side: each running sum's rounded
// mean out, then the byte ahead in and the one behind off. The mean is a
// float's guess put right in whole numbers, so it's exact while the sums are
// under 2^24 (a window of 65793).
constexpr int kBlurLines = 16;
A1_WIDE_LOOP void boxStep(int *__restrict sum, uchar *__restrict out, const uchar *__restrict add, const uchar *__restrict drop, int window)
{
    const float inverse = 1.0f / float(window);
    const int half = window / 2;
    for (int i = 0; i < kBlurLines * 4; ++i) {
        const int n = sum[i] + half;
        int q = int(float(n) * inverse);
        q -= q * window > n ? 1 : 0;
        q += (q + 1) * window <= n ? 1 : 0;
        out[i] = uchar(q);
        sum[i] += int(add[i]) - int(drop[i]);
    }
}

// Three box blurs approximate a Gaussian; runs on premultiplied ARGB.
void boxBlur(QImage &image, int radius)
{
    if (radius < 1 || image.isNull())
        return;
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = image.width(), h = image.height();
    // Far past any picture's size; a wider window's sums wouldn't fit.
    radius = std::min(radius, 32000);
    // One detach, then raw rows: scanLine() on a shared image checks each call.
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    // Sixteen lines at a time, across or down: `block` holds them side by
    // side, step after step. Down the picture one column at a time read and
    // wrote 4 bytes of every cache line it touched.
    const auto pass = [&](bool across) {
        const int lines = across ? h : w, length = across ? w : h;
        parallelFor((lines + kBlurLines - 1) / kBlurLines, qint64(w) * h, [&](int first, int last) {
            std::vector<quint32> in(size_t(length) * kBlurLines), out(in.size());
            for (int b = first; b < last; ++b) {
                const int from = b * kBlurLines, count = std::min(lines, from + kBlurLines) - from;
                const auto copy = [&](std::vector<quint32> &block, bool back) {
                    if (across) {
                        for (int k = 0; k < count; ++k) {
                            quint32 *row = reinterpret_cast<quint32 *>(bits + (from + k) * stride);
                            for (int j = 0; j < length; ++j)
                                if (back)
                                    row[j] = block[size_t(j) * kBlurLines + k];
                                else
                                    block[size_t(j) * kBlurLines + k] = row[j];
                        }
                    } else {
                        for (int j = 0; j < length; ++j) {
                            quint32 *row = reinterpret_cast<quint32 *>(bits + j * stride) + from;
                            quint32 *step = &block[size_t(j) * kBlurLines];
                            if (back)
                                std::copy(step, step + count, row);
                            else
                                std::copy(row, row + count, step);
                        }
                    }
                };
                copy(in, false);
                const auto at = [&](int j) { return reinterpret_cast<const uchar *>(&in[size_t(qBound(0, j, length - 1)) * kBlurLines]); };
                int sum[kBlurLines * 4] = {};
                for (int j = -radius; j <= radius; ++j) {
                    const uchar *step = at(j);
                    for (int i = 0; i < kBlurLines * 4; ++i)
                        sum[i] += step[i];
                }
                for (int j = 0; j < length; ++j)
                    boxStep(sum, reinterpret_cast<uchar *>(&out[size_t(j) * kBlurLines]), at(j + radius + 1), at(j - radius), radius * 2 + 1);
                copy(out, true);
            }
        });
    };
    for (int k = 0; k < 3; ++k) {
        pass(true);
        pass(false);
    }
}

// A separable Gaussian with the given sigma in pixels, on premultiplied
// ARGB, matching the GPU's blur pass (sigma = radius / 3). Wide blurs fall
// back to three box blurs, which are close enough and much cheaper.
void gaussianBlur(QImage &image, double sigma)
{
    if (sigma < 0.2 || image.isNull())
        return;
    if (sigma > 6) {
        // Three box passes of radius r have a variance of r(r + 1).
        boxBlur(image, qMax(1, int(std::lround((-1 + std::sqrt(1 + 4 * sigma * sigma)) / 2))));
        return;
    }
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int reach = qMax(1, int(std::ceil(sigma * 3)));
    std::vector<float> kernel(size_t(reach * 2 + 1));
    float total = 0;
    for (int i = -reach; i <= reach; ++i)
        total += kernel[size_t(i + reach)] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (float &k : kernel)
        k /= total;
    const int w = image.width(), h = image.height();
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    const int taps = reach * 2 + 1;
    // Across: each row as floats once, its ends repeated reach times (the
    // GPU's clamped sampler), so the taps need no bounds and vectorize.
    parallelFor(h, qint64(w) * h * reach, [&](int first, int last) {
        std::vector<float> line(size_t(w + 2 * reach) * 4), sum(size_t(w) * 4);
        for (int y = first; y < last; ++y) {
            uchar *row = bits + y * stride;
            for (int j = -reach; j < w + reach; ++j) {
                const uchar *p = row + std::clamp(j, 0, w - 1) * 4;
                float *o = line.data() + size_t(j + reach) * 4;
                o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
            }
            // Tap by tap over the whole row (each value's taps still added
            // in order): long runs of the same multiply-add.
            std::fill(sum.begin(), sum.end(), 0.0f);
            for (int k = 0; k < taps; ++k) {
                const float weight = kernel[size_t(k)];
                const float *in = line.data() + size_t(k) * 4;
                float *s = sum.data();
                for (int i = 0; i < w * 4; ++i)
                    s[i] += weight * in[i];
            }
            for (int i = 0; i < w * 4; ++i)
                row[i] = uchar(std::clamp(int(sum[size_t(i)] + 0.5f), 0, 255));
        }
    });
    // Down: whole rows at a time from a copy (columns read one byte per
    // cache line), the same taps in the same order.
    const QImage across = image.copy();
    const uchar *src = across.constBits();
    const qsizetype srcStride = across.bytesPerLine();
    parallelFor(h, qint64(w) * h * reach, [&](int first, int last) {
        std::vector<float> sum(size_t(w) * 4);
        for (int y = first; y < last; ++y) {
            std::fill(sum.begin(), sum.end(), 0.0f);
            for (int k = 0; k < taps; ++k) {
                const uchar *in = src + std::clamp(y + k - reach, 0, h - 1) * srcStride;
                const float weight = kernel[size_t(k)];
                float *s = sum.data();
                for (int i = 0; i < w * 4; ++i)
                    s[i] += weight * float(in[i]);
            }
            uchar *row = bits + y * stride;
            for (int i = 0; i < w * 4; ++i)
                row[i] = uchar(std::clamp(int(sum[size_t(i)] + 0.5f), 0, 255));
        }
    });
}

// A text layer's font as Preferences > Graphics has it: missing families
// replaced, the emoji font behind it, ligatures on or off.
QFont graphicsFont(const QString &family)
{
    const effects::GraphicsOptions o = effects::graphicsOptions();
    const QString wanted = family.isEmpty() ? o.defaultFont : family;
    QFont font(Compositor::fontInstalled(wanted) || o.missingFont.isEmpty() ? wanted : o.missingFont);
    // #75: Prioritize vector COLRv1 emoji families before bitmap fallback so scaled emoji stay razor-sharp.
    QStringList families{font.family()};
    if (!Compositor::fontInstalled(font.family()))
        if (const QString stand = QFontInfo(font).family(); stand != o.emojiFont)
            families.append(stand);
    // Letters the chosen font lacks come from the system's text font, not
    // the first emoji font: Segoe UI Emoji (Windows) and Apple Color Emoji
    // have Latin glyphs too and would otherwise take them.
    if (const QString system = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
        !system.isEmpty() && !families.contains(system))
        families.append(system);
    const QStringList emojiChain = {o.emojiFont, QStringLiteral("Noto Color Emoji"), QStringLiteral("Twemoji Mozilla"),
                                    QStringLiteral("Segoe UI Emoji"), QStringLiteral("Apple Color Emoji")};
    for (const QString &ef : emojiChain)
        if (!ef.isEmpty() && !families.contains(ef) && Compositor::fontInstalled(ef))
            families.append(ef);
    if (families.size() > 1)
        font.setFamilies(families);
    font.setStyleStrategy(QFont::StyleStrategy(font.styleStrategy() | QFont::PreferOutline));
    if (!o.ligatures) {
        font.setFeature(QFont::Tag("liga"), 0);
        font.setFeature(QFont::Tag("clig"), 0);
    }
    return font;
}

QPen graphicsPen(const QColor &color, double width, bool text)
{
    const effects::GraphicsOptions o = effects::graphicsOptions();
    QPen pen(color, width);
    const int join = text ? o.textJoin : o.shapeJoin, cap = text ? o.textCap : o.shapeCap;
    pen.setJoinStyle(join == 0 ? Qt::MiterJoin : join == 2 ? Qt::BevelJoin : Qt::RoundJoin);
    pen.setMiterLimit(o.miterLimit);
    pen.setCapStyle(cap == 0 ? Qt::FlatCap : cap == 2 ? Qt::SquareCap : Qt::RoundCap);
    return pen;
}

// A clip layer can be a video file: it plays with the graphic, from the
// graphic's first frame. Each render thread keeps its own decoders so the
// preview and an export don't seek each other's.
bool isVideoLayerFile(const QString &path)
{
    // The suffix from the string and a set lookup (no QFileInfo per call:
    // this runs per image layer per render and in cache keys).
    static const QSet<QString> kinds{"mp4", "mov", "mkv", "webm", "avi", "m4v", "mxf", "mts", "m2ts",
                                     "mpg", "mpeg", "wmv", "flv", "ogv", "3gp"};
    const qsizetype dot = path.lastIndexOf(u'.');
    if (dot < 0 || path.indexOf(u'/', dot) >= 0)
        return false;
    return kinds.contains(path.mid(dot + 1).toLower());
}

static VideoDecoder *layerDecoder(const QString &path)
{
    // Most recently used first; the oldest goes when a ninth file comes (a
    // fifth emptied all four, so a graphic with five video layers reopened
    // every one of them every frame).
    thread_local std::vector<std::pair<QString, std::shared_ptr<VideoDecoder>>> decoders;
    thread_local QHash<QString, qint64> failedAt; // files that didn't open: retried after a second
    if (const auto failed = failedAt.constFind(path); failed != failedAt.constEnd()) {
        if (QDateTime::currentMSecsSinceEpoch() - *failed < 1000)
            return nullptr;
        failedAt.erase(failed);
    }
    auto it = std::find_if(decoders.begin(), decoders.end(), [&](const auto &d) { return d.first == path; });
    if (it == decoders.end()) {
        if (decoders.size() >= 8)
            decoders.pop_back();
        decoders.insert(decoders.begin(), {path, std::make_shared<VideoDecoder>(path, false)});
    } else if (it != decoders.begin()) {
        std::rotate(decoders.begin(), it, it + 1);
    }
    VideoDecoder *decoder = decoders.front().second.get();
    if (decoder->isOpen())
        return decoder;
    // A file that didn't open (missing, still copying, relinked later) is
    // tried again, at most once a second, instead of staying offline.
    decoders.erase(decoders.begin());
    failedAt.insert(path, QDateTime::currentMSecsSinceEpoch());
    if (failedAt.size() > 64)
        failedAt.clear();
    return nullptr;
}

QImage layerVideoFrame(const QString &path, double seconds)
{
    VideoDecoder *decoder = path.isEmpty() ? nullptr : layerDecoder(path);
    if (!decoder)
        return {};
    return decoder->frameAt(qint64(std::max(0.0, seconds) * 1e6)).convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

static QSize layerVideoSize(const QString &path)
{
    VideoDecoder *decoder = path.isEmpty() ? nullptr : layerDecoder(path);
    return decoder ? decoder->displaySize() : QSize();
}

// The outline of one layer in its own coordinates (centered on 0,0).
// An image layer's picture, read once per file and kept while it doesn't change.
// An image layer's size from its header (QImageReader), kept per path and
// modification time: outlines asked for the whole decoded picture just to
// know it.
QSize layerImageSize(const QString &file)
{
    if (file.isEmpty())
        return {};
    static QMutex mutex;
    static QHash<QString, QPair<Compositor::FileStamp, QSize>> sizes;
    const Compositor::FileStamp stamp = cachedFileStamp(file);
    if (!stamp.exists) {
        QMutexLocker lock(&mutex);
        sizes.remove(file);
        return {};
    }
    {
        QMutexLocker lock(&mutex);
        if (const auto it = sizes.constFind(file); it != sizes.constEnd() && it->first == stamp)
            return it->second;
    }
    const QSize size = imageload::probeSize(file);
    QMutexLocker lock(&mutex);
    if (sizes.size() > 512)
        sizes.clear();
    sizes.insert(file, {stamp, size});
    return size;
}

QImage layerImage(const QString &path)
{
    if (path.isEmpty())
        return {};
    struct Entry { Compositor::FileStamp stamp; QImage image; };
    static QMutex mutex;
    static QHash<QString, Entry> cache;
    const Compositor::FileStamp stamp = cachedFileStamp(path);
    if (!stamp.exists) {
        QMutexLocker lock(&mutex);
        cache.remove(path);
        return {};
    }
    {
        QMutexLocker lock(&mutex);
        if (const auto it = cache.constFind(path); it != cache.constEnd() && it->stamp == stamp)
            return it->image;
    }
    // Decoded outside the lock, so other threads' layers don't wait for it.
    QImage image = imageload::loadAny(path);
    if (!image.isNull())
        image = image.convertToFormat(image.depth() > 32 ? QImage::Format_RGBA64_Premultiplied : QImage::Format_ARGB32_Premultiplied);
    QMutexLocker lock(&mutex);
    if (cache.size() > 32)
        cache.clear();
    cache.insert(path, {stamp, image});
    return image;
}

// Color fonts (OpenType COLR, SVG, Apple sbix, Google CBDT: emoji and
// color type): a filled path can't carry their colors, so while the frame
// renderer builds a text layer's path, the glyphs from such fonts are kept
// out of the path and listed here, then drawn in their own colors over it.
// Off (null) for the other path users (bounds, hit tests, masks).
struct ColorGlyphs {
    QPointF origin; // the run's line origin in layer coordinates
    QGlyphRun run;
};
thread_local QVector<ColorGlyphs> *t_colorGlyphs = nullptr;
// The frame rate a graphic is drawn at (renderGraphic sets it), for the
// Shape layer's operators that run in seconds; layer boxes asked for
// without one take 30.
thread_local double t_graphicFps = 30;

bool isColorFont(const QRawFont &font)
{
    // Per thread, no lock: asked for every glyph run of emoji text.
    thread_local QHash<QString, bool> known; // family + style: a handful of fonts
    const QString key = font.familyName() + '\n' + font.styleName();
    const auto it = known.constFind(key);
    if (it != known.cend())
        return *it;
    const bool color = !font.fontTable("COLR").isEmpty() || !font.fontTable("CBDT").isEmpty()
                       || !font.fontTable("sbix").isEmpty() || !font.fontTable("SVG ").isEmpty();
    if (known.size() > 256)
        known.clear();
    known.insert(key, color);
    return color;
}

bool hasOutlines(const QRawFont &font)
{
    return !font.fontTable("glyf").isEmpty() || !font.fontTable("CFF ").isEmpty() || !font.fontTable("CFF2").isEmpty();
}

// Text that may draw from a color font: anything outside the Basic
// Multilingual Plane (most emoji), the BMP's symbol and dingbat blocks,
// and the emoji presentation selector. Plain text skips the glyph runs.
bool mayBeColorChar(QChar c)
{
    const ushort u = c.unicode();
    return c.isSurrogate() || (u >= 0x2190 && u <= 0x2BFF) || u == 0xFE0F || u == 0x00A9 || u == 0x00AE || u == 0x203C
           || u == 0x2049 || u == 0x2122 || u == 0x2139 || (u >= 0x3030 && u <= 0x303D) || u == 0x3297 || u == 0x3299;
}

bool mayHaveColorGlyphs(const QString &text)
{
    for (const QChar c : text)
        if (mayBeColorChar(c))
            return true;
    return false;
}

// path.addText, but with color glyphs set aside when the renderer asks.
void addLayerText(QPainterPath &path, double x, double baseline, const QFont &font, const QString &text)
{
    if (!t_colorGlyphs || !mayHaveColorGlyphs(text)) {
        path.addText(x, baseline, font, text);
        return;
    }
    QTextLayout layout(text, font);
    QTextOption option(Qt::AlignLeft | Qt::AlignAbsolute);
    option.setWrapMode(QTextOption::NoWrap);
    layout.setTextOption(option);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    if (!line.isValid()) {
        layout.endLayout();
        return;
    }
    line.setLineWidth(1e6);
    line.setPosition(QPointF(0, 0));
    layout.endLayout();
    const QPointF origin(x, baseline - line.ascent());
    // Decided per character, not per font: Segoe UI Emoji and Apple Color
    // Emoji carry Latin letters too, and a letter one of them supplies (no
    // text font in the chain has it) still fills in the layer's color.
    // Joiners, variation selectors and keycap marks stay with their emoji,
    // and so does a digit a keycap or emoji selector follows.
    const int n = text.size();
    QVarLengthArray<bool, 64> color(n);
    for (int i = 0; i < n; ++i) {
        const ushort u = text.at(i).unicode();
        const ushort next = i + 1 < n ? text.at(i + 1).unicode() : 0;
        color[i] = mayBeColorChar(text.at(i)) || u == 0x200D || u == 0x20E3 || (u >= 0xFE00 && u <= 0xFE0F)
                   || next == 0xFE0F || next == 0x20E3;
    }
    for (int start = 0; start < n;) {
        int end = start + 1;
        while (end < n && color[end] == color[start])
            ++end;
        for (const QGlyphRun &run : line.glyphRuns(start, end - start)) {
            const QRawFont raw = run.rawFont();
            // Plain letters from a bitmap color font (CBDT, sbix) have no
            // outline to fill and keep drawing as glyphs (in the text color).
            const bool colorFont = isColorFont(raw);
            if (colorFont && (color[start] || !hasOutlines(raw))) {
                t_colorGlyphs->append({origin, run});
                continue;
            }
            const QVector<quint32> glyphs = run.glyphIndexes();
            const QVector<QPointF> positions = run.positions();
            if (!colorFont) {
                for (int i = 0; i < glyphs.size() && i < positions.size(); ++i)
                    path.addPath(raw.pathForGlyph(glyphs[i]).translated(origin + positions[i]));
                continue;
            }
            // Some font engines (Core Text) give no outline for any glyph of
            // a color font: those letters draw as glyphs too, not vanish.
            QPainterPath letters;
            bool outlined = true;
            for (int i = 0; i < glyphs.size() && i < positions.size() && outlined; ++i) {
                const QPainterPath glyph = raw.pathForGlyph(glyphs[i]);
                outlined = !glyph.isEmpty() || raw.boundingRect(glyphs[i]).isEmpty();
                letters.addPath(glyph.translated(origin + positions[i]));
            }
            if (outlined)
                path.addPath(letters);
            else
                t_colorGlyphs->append({origin, run});
        }
        start = end;
    }
}

// `lineBoxes` gets each text line's box, for per-line backgrounds. `parts`
// (when given) gets the layer cut by opacity and fill for drawing: one part,
// the whole outline, unless a text animator splits it.
QPainterPath layerOutline(const Effect &e, double time, QRectF *background, QVector<QRectF> *lineBoxes,
                          QVector<textpath::Part> *parts, bool *split);

// Paragraph text: each line broken at spaces to fit `maxWidth`, a word wider
// than that broken between characters. Word widths are summed, so a line
// costs one measure per word.
static QStringList wrapLines(const QStringList &lines, const QFontMetricsF &metrics, double maxWidth)
{
    QStringList out;
    const double space = metrics.horizontalAdvance(QChar(' '));
    for (const QString &line : lines) {
        if (metrics.horizontalAdvance(line) <= maxWidth) {
            out.append(line);
            continue;
        }
        QString current;
        double currentWidth = 0;
        bool started = false;
        for (const QString &word : line.split(' ')) {
            const double w = metrics.horizontalAdvance(word);
            if (started && currentWidth + space + w <= maxWidth) {
                current += ' ' + word;
                currentWidth += space + w;
                continue;
            }
            if (started)
                out.append(current);
            QString piece = word;
            while (piece.size() > 1 && metrics.horizontalAdvance(piece) > maxWidth) {
                // The most characters that fit, by halving.
                int lo = 1, hi = piece.size() - 1;
                while (lo < hi) {
                    const int mid = (lo + hi + 1) / 2;
                    if (metrics.horizontalAdvance(piece.left(mid)) <= maxWidth)
                        lo = mid;
                    else
                        hi = mid - 1;
                }
                out.append(piece.left(lo));
                piece = piece.mid(lo);
            }
            current = piece;
            currentWidth = metrics.horizontalAdvance(piece);
            started = true;
        }
        out.append(current);
    }
    return out;
}

QPainterPath layerPath(const Effect &e, double time, QRectF *background, QVector<QRectF> *lineBoxes = nullptr,
                       QVector<textpath::Part> *parts = nullptr)
{
    bool split = false;
    const QPainterPath path = layerOutline(e, time, background, lineBoxes, parts, &split);
    if (parts && !split)
        *parts = {textpath::Part{path, 1, QColor()}};
    return path;
}

QPainterPath layerOutline(const Effect &e, double time, QRectF *background, QVector<QRectF> *lineBoxes,
                          QVector<textpath::Part> *parts, bool *split)
{
    QPainterPath path;
    if (e.type == "image") {
        // Missing files keep a placeholder's size so the layer can be found.
        const QString file = e.strings.value("path").toString();
        const QSize found = isVideoLayerFile(file) ? layerVideoSize(file) : layerImageSize(file);
        const QSizeF size = found.isEmpty() ? QSizeF(320, 180) : QSizeF(found);
        path.addRect(QRectF(QPointF(-size.width() / 2, -size.height() / 2), size));
        return path;
    }
    if (e.type == "shape") {
        const double w = e.param("width", time), h = e.param("height", time);
        const QRectF box(-w / 2, -h / 2, w, h);
        const QString kind = e.strings.value("shape").toString();
        if (kind == "Ellipse") {
            path.addEllipse(box);
        } else if (kind == "Path") {
            // The Pen tool's outline: corner points join straight, a point
            // with a handle bends both sides of it (mirrored).
            struct Point { QPointF at, out; };
            QVector<Point> points;
            for (const QString &item : e.strings.value("path").toString().split(';', Qt::SkipEmptyParts)) {
                const QStringList v = item.split(',');
                if (v.size() < 2)
                    continue;
                const QPointF at(v[0].toDouble() * w, v[1].toDouble() * h);
                const QPointF out = v.size() >= 4 ? QPointF(v[2].toDouble() * w, v[3].toDouble() * h) : QPointF();
                points.append({at, out});
            }
            if (points.size() >= 2) {
                const bool open = e.param("pathOpen", time) >= 0.5;
                path.moveTo(points[0].at);
                for (int i = 1; i <= points.size() - (open ? 1 : 0); ++i) {
                    const Point &a = points[i - 1], &b = points[i % points.size()];
                    if (a.out.isNull() && b.out.isNull())
                        path.lineTo(b.at);
                    else
                        path.cubicTo(a.at + a.out, b.at - b.out, b.at);
                }
                if (!open)
                    path.closeSubpath();
            } else {
                path.addRect(box);
            }
        } else if (kind == "Polygon" || kind == "Star") {
            // A regular polygon or star inscribed in the box, a point at the top.
            path = shapelayer::regular(e, time, w, h, kind == "Star");
        } else {
            const double r = e.param("corner", time) / 100.0 * qMin(w, h) / 2;
            path.addRoundedRect(box, r, r);
        }
        // Offset, Wiggle and Trim Paths and the Repeater (shapelayer.h).
        return shapelayer::operators(path, e, time, t_graphicFps);
    }
    QString content = effects::shapeText(e.strings.value("text").toString());
    const QString caps = e.strings.value("caps").toString();
    if (caps == "All Caps")
        content = content.toUpper();
    const double pixels = qMax(1.0, e.param("size", time));
    QFont font = graphicsFont(e.strings.value("font").toString());
    const QString weight = e.strings.value("weight", "Bold").toString();
    font.setWeight(weight == "Black" ? QFont::Black : weight == "Bold" ? QFont::Bold : weight == "Medium" ? QFont::Medium : QFont::Normal);
    font.setItalic(e.strings.value("style").toString() == "Italic");
    if (caps == "Small Caps")
        font.setCapitalization(QFont::SmallCaps);
    font.setKerning(e.strings.value("kerning", "Metrics").toString() != "None");
    // Superscript and subscript: smaller, raised or lowered.
    const QString script = e.strings.value("script", "Normal").toString();
    const double scriptScale = script == "Normal" ? 1.0 : 0.6;
    const double glyphPixels = pixels * scriptScale;
    font.setPixelSize(qMax(1, int(std::lround(glyphPixels))));
    // Tracking in thousandths of an em; Tsume takes space from around each
    // character, up to a tenth of an em at 100%.
    const double spacing = e.param("tracking", time) * pixels / 1000.0 - e.param("tsume", time) / 100.0 * pixels * 0.1;
    font.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    const QFontMetricsF metrics(font);
    // Lines keep the full size's spacing so a superscript sits in it.
    QFont full = font;
    full.setPixelSize(qMax(1, int(std::lround(pixels))));
    const QFontMetricsF fullMetrics(full);
    const double shift = -e.param("baselineShift", time) + (script == "Superscript" ? -pixels * 0.33 : script == "Subscript" ? pixels * 0.14 : 0);
    QStringList lines = content.split('\n');
    // Tabs jump to the next multiple of Tab Width, made of spaces so every
    // path below lays them out alike.
    const double tabWidth = qMax(1.0, e.param("tabWidth", time));
    const double spaceWidth = qMax(0.5, metrics.horizontalAdvance(QChar(' ')));
    for (QString &line : lines) {
        if (!line.contains('\t'))
            continue;
        QString out;
        for (const QChar ch : std::as_const(line)) {
            if (ch != '\t') {
                out += ch;
                continue;
            }
            const double x = metrics.horizontalAdvance(out);
            const double next = (std::floor(x / tabWidth + 1e-6) + 1) * tabWidth;
            out += QString(qMax(1, int(std::lround((next - x) / spaceWidth))), QChar(' '));
        }
        line = out;
    }
    // Paragraph text: each line wraps at the box's width, at spaces, as a
    // text box in Premiere; a word wider than the box breaks between
    // characters. Lines past the box's height (when it has one) stay hidden.
    const double boxWidth = e.param("boxWidth", time);
    const bool paragraph = boxWidth > 0 && e.strings.value("orientation").toString() != "Vertical";
    const double boxHeight = paragraph ? e.param("boxHeight", time) : 0;
    if (paragraph)
        lines = wrapLines(lines, metrics, boxWidth);
    const double lineHeight = fullMetrics.lineSpacing() + e.param("leading", time);
    if (boxHeight > 0)
        lines = lines.mid(0, qMax(0, int(std::floor((boxHeight + 1e-6) / qMax(1.0, lineHeight)))));
    const QString align = e.strings.value("align", "Center").toString();
    const bool vertical = e.strings.value("orientation").toString() == "Vertical";
    // Text on a path: the built-in guide, or the Shape layer's outline that
    // pinLayers() put in "_guide" (already in this layer's space).
    if (const QString along = e.strings.value("textPath", "None").toString(); along != "None") {
        const QPainterPath guide = along == "Shape Layer" ? e.strings.value("_guide").value<QPainterPath>()
                                                           : textpath::guide(along, e.param("pathWidth", time), e.param("pathHeight", time));
        if (!guide.isEmpty()) {
            textpath::Options options;
            options.align = align;
            options.offset = e.param("pathOffset", time) / 100;
            options.flip = e.param("pathFlip", time) >= 0.5;
            options.perpendicular = e.param("pathPerpendicular", time) >= 0.5;
            options.shift = e.param("pathShift", time) - shift;
            options.lineHeight = lineHeight;
            options.fauxItalic = e.param("fauxItalic", time) >= 0.5;
            const textpath::Animator animator = textpath::Animator::read(e, time);
            path = textpath::compose(textpath::onPath(guide, lines, font, options), animator, options.fauxItalic,
                                     QColor(e.strings.value("color", "#ffffff").toString()), parts);
            *split = parts != nullptr;
            const QRectF box = path.boundingRect();
            const double pad = pixels * e.param("bgPadding", time) / 100.0;
            if (background)
                *background = box.isEmpty() ? QRectF(-0.5, -0.5, 1, 1) : box.adjusted(-pad, -pad * 0.6, pad, pad * 0.6);
            return path;
        }
    }
    const bool rtl = effects::graphicsOptions().rightToLeft;
    const double pad = pixels * e.param("bgPadding", time) / 100.0;
    double width = 1, height = 1;
    if (vertical) {
        // Vertical text: a column per line, characters stacked, the first
        // column on the right.
        const double columnWidth = lineHeight;
        const double charHeight = fullMetrics.height() + spacing;
        // Stacked by grapheme cluster: an emoji, a non-BMP character or a
        // letter with combining marks is one row, never split into halves.
        QVector<QStringList> columns;
        int longest = 1;
        for (const QString &line : lines) {
            QStringList glyphs;
            QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, line);
            for (qsizetype at = 0, next; at < line.size(); at = next) {
                next = finder.toNextBoundary();
                if (next <= at)
                    next = line.size();
                glyphs.append(line.mid(at, next - at));
            }
            longest = qMax(longest, int(glyphs.size()));
            columns.append(glyphs);
        }
        width = columnWidth * lines.size();
        height = charHeight * longest;
        // Under a text animator each stacked character is a glyph of its
        // own, numbered by character, word and line (column) as horizontal
        // text is, so the same animator reveals it.
        const textpath::Animator animator = textpath::Animator::read(e, time);
        QVector<textpath::Glyph> stacked;
        int lineStart = 0, word = -1;
        for (int c = 0; c < columns.size(); ++c) {
            const QStringList &glyphs = columns[c];
            const double cx = width / 2 - columnWidth * (c + 0.5);
            const double top = -height / 2 + (align == "Left" ? 0 : align == "Right" ? height - charHeight * glyphs.size()
                                                                                     : (height - charHeight * glyphs.size()) / 2);
            int at = lineStart;
            bool inWord = false;
            for (int i = 0; i < glyphs.size(); ++i) {
                const double x = cx - metrics.horizontalAdvance(glyphs[i]) / 2, baseline = top + i * charHeight + fullMetrics.ascent();
                if (!animator.on) {
                    addLayerText(path, x, baseline, font, glyphs[i]);
                    continue;
                }
                textpath::Glyph g;
                g.outline.addText(0, 0, font, glyphs[i]);
                g.advance = metrics.horizontalAdvance(glyphs[i]);
                g.place = QTransform::fromTranslate(x, baseline);
                g.space = glyphs[i].trimmed().isEmpty();
                if (!g.space && !inWord)
                    ++word;
                inWord = !g.space;
                g.character = at;
                g.word = std::max(0, word);
                g.line = c;
                stacked.append(g);
                at += int(glyphs[i].size());
            }
            lineStart += int(lines[c].size()) + 1;
        }
        if (animator.on) {
            path = textpath::compose(stacked, animator, false, QColor(e.strings.value("color", "#ffffff").toString()), parts);
            *split = parts != nullptr;
            if (parts && e.param("fauxItalic", time) >= 0.5)
                for (textpath::Part &part : *parts)
                    part.path = QTransform().shear(-0.21, 0).map(part.path);
        }
    } else if (const textpath::Animator animator = textpath::Animator::read(e, time); animator.on) {
        // Animated: glyph by glyph, laid out as below, the block's faux
        // italic applied after as below.
        for (const QString &line : lines)
            width = qMax(width, metrics.horizontalAdvance(line));
        height = lineHeight * lines.size();
        QVector<textpath::Glyph> glyphs =
            textpath::straight(lines, font, align, width, lineHeight, -height / 2 + fullMetrics.ascent() + shift);
        // Underline: each letter carries its piece of the line, out to the
        // next letter (spaces and a justified gap go with the letter before,
        // leading spaces with the first), so the animator moves and fades
        // it with its letter.
        if (e.param("underline", time) >= 0.5) {
            const double y = metrics.underlinePos(), thickness = qMax(1.0, metrics.lineWidth());
            for (int from = 0; from < glyphs.size();) {
                int to = from;
                double left = glyphs[from].place.dx(), right = left;
                while (to < glyphs.size() && glyphs[to].line == glyphs[from].line) {
                    left = std::min(left, glyphs[to].place.dx());
                    right = std::max(right, glyphs[to].place.dx() + glyphs[to].advance);
                    ++to;
                }
                QVector<int> letters;
                for (int i = from; i < to; ++i)
                    if (!glyphs[i].space)
                        letters.append(i);
                std::sort(letters.begin(), letters.end(), [&](int a, int b) { return glyphs[a].place.dx() < glyphs[b].place.dx(); });
                for (int k = 0; k < letters.size(); ++k) {
                    textpath::Glyph &g = glyphs[letters[k]];
                    const double x = g.place.dx();
                    const double start = k == 0 ? left : x;
                    const double end = k + 1 < letters.size() ? glyphs[letters[k + 1]].place.dx() : right;
                    if (end > start)
                        g.outline.addRect(start - x, y, end - start, thickness);
                }
                from = to;
            }
        }
        path = textpath::compose(glyphs, animator, false, QColor(e.strings.value("color", "#ffffff").toString()), parts);
        *split = parts != nullptr;
        if (parts && e.param("fauxItalic", time) >= 0.5)
            for (textpath::Part &part : *parts)
                part.path = QTransform().shear(-0.21, 0).map(part.path);
        if (lineBoxes)
            for (int i = 0; i < lines.size(); ++i)
                if (!lines[i].isEmpty()) {
                    const double lineWidth = metrics.horizontalAdvance(lines[i]);
                    const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                                            : align.startsWith("Justify") ? "Left" : align;
                    const double x = -width / 2 + (lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
                    lineBoxes->append(QRectF(x - pad, -height / 2 + i * lineHeight - pad * 0.3, lineWidth + 2 * pad, lineHeight + pad * 0.6));
                }
    } else {
        for (const QString &line : lines)
            width = qMax(width, metrics.horizontalAdvance(line));
        // A text box aligns its lines across the box, not the longest line.
        if (paragraph)
            width = qMax(width, boxWidth);
        height = boxHeight > 0 ? boxHeight : lineHeight * lines.size();
        const bool justify = align.startsWith("Justify");
        for (int i = 0; i < lines.size(); ++i) {
            const QString &line = lines[i];
            const double lineWidth = metrics.horizontalAdvance(line);
            const double baseline = -height / 2 + i * lineHeight + fullMetrics.ascent() + shift;
            const bool lastLine = i == lines.size() - 1;
            const QStringList words = line.split(' ');
            // Justified lines spread their words to the block's width; the
            // last line follows its own alignment unless Justify All.
            if (justify && words.size() > 1 && (!lastLine || align == "Justify All")) {
                double wordsWidth = 0;
                for (const QString &word : words)
                    wordsWidth += metrics.horizontalAdvance(word);
                const double gap = (width - wordsWidth) / (words.size() - 1);
                double x = -width / 2;
                for (const QString &word : words) {
                    addLayerText(path, x, baseline, font, word);
                    x += metrics.horizontalAdvance(word) + gap;
                }
            } else {
                const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                                        : align == "Justify Left" || align == "Justify All" ? "Left" : align;
                const double x = -width / 2 + (lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
                // A right-to-left mark sets the paragraph direction for the bidi run.
                addLayerText(path, x, baseline, font, rtl ? QChar(0x200F) + line : line);
                if (e.param("underline", time) >= 0.5 && lineWidth > 0)
                    path.addRect(x, baseline + metrics.underlinePos(), lineWidth, qMax(1.0, metrics.lineWidth()));
            }
            if (justify && e.param("underline", time) >= 0.5 && words.size() > 1 && (!lastLine || align == "Justify All"))
                path.addRect(-width / 2, baseline + metrics.underlinePos(), width, qMax(1.0, metrics.lineWidth()));
            if (lineBoxes && !line.isEmpty()) {
                const bool spread = justify && words.size() > 1 && (!lastLine || align == "Justify All");
                const QString lastAlign = align == "Justify Center" ? "Center" : align == "Justify Right" ? "Right"
                                        : align.startsWith("Justify") ? "Left" : align;
                const double boxWidth = spread ? width : lineWidth;
                const double x = spread ? -width / 2
                                        : -width / 2 + (lastAlign == "Left" ? 0 : lastAlign == "Right" ? width - lineWidth : (width - lineWidth) / 2);
                lineBoxes->append(QRectF(x - pad, -height / 2 + i * lineHeight - pad * 0.3, boxWidth + 2 * pad, lineHeight + pad * 0.6));
            }
        }
    }
    // Faux Italic slants upright letters about the block's middle.
    if (e.param("fauxItalic", time) >= 0.5)
        path = QTransform().shear(-0.21, 0).map(path);
    if (background)
        *background = QRectF(-width / 2 - pad, -height / 2 - pad * 0.6, width + 2 * pad, height + 1.2 * pad);
    return path;
}

}

// The roll's start and end offsets along its direction; false without one.
static bool rollSpan(const Clip &clip, double time, QSizeF frame, double *fromOut, double *toOut);

static bool rollSpan(const Clip &clip, double time, QSizeF frame, double *fromOut, double *toOut)
{
    const Effect *roll = clip.effect("roll");
    if (!roll || !roll->enabled)
        return false;
    // The graphic's extent in the frame: every layer's box, transformed.
    QRectF content;
    for (const Effect &e : Compositor::pinLayers(clip.effects, time, frame)) {
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        QTransform t;
        t.translate(frame.width() / 2 + e.param("x", time), frame.height() / 2 + e.param("y", time));
        t.rotate(e.param("rotation", time));
        t.scale(e.param("scale", time) / 100.0, e.param("scale", time) / 100.0);
        content = content.united(t.mapRect(Compositor::layerBox(e, time)));
    }
    if (content.isEmpty())
        return false;
    const int mode = int(roll->param("mode", 0));
    const bool startOff = roll->param("startOff", 0) >= 0.5, endOff = roll->param("endOff", 0) >= 0.5;
    double from = 0, to = 0;
    if (mode == 0) { // up the screen
        from = startOff ? frame.height() - content.top() : 0;
        to = endOff ? -content.bottom() : std::min(0.0, frame.height() - content.bottom());
    } else if (mode == 1) { // to the left
        from = startOff ? frame.width() - content.left() : 0;
        to = endOff ? -content.right() : std::min(0.0, frame.width() - content.right());
    } else { // to the right
        from = startOff ? -content.right() : 0;
        to = endOff ? frame.width() - content.left() : std::max(0.0, -content.left());
    }
    *fromOut = from;
    *toOut = to;
    return true;
}

double Compositor::rollDistance(const Clip &clip, double time, QSizeF frame)
{
    double from = 0, to = 0;
    return rollSpan(clip, time, frame, &from, &to) ? std::abs(to - from) : 0;
}

QPointF Compositor::rollOffset(const Clip &clip, double framesIn, double time, QSizeF frame)
{
    const Effect *roll = clip.effect("roll");
    double from = 0, to = 0;
    if (!roll || !roll->enabled || !rollSpan(clip, time, frame, &from, &to))
        return {};
    const int mode = int(roll->param("mode", 0));
    const double preroll = roll->param("preroll", 0), postroll = roll->param("postroll", 0);
    const double travel = std::max(1.0, clip.duration - preroll - postroll);
    double u = std::clamp((framesIn - preroll) / travel, 0.0, 1.0);
    // Ease in and out over the given frames, joining a constant speed.
    const double easeIn = std::clamp(roll->param("easeIn", 0) / travel, 0.0, 0.5);
    const double easeOut = std::clamp(roll->param("easeOut", 0) / travel, 0.0, 0.5);
    if (easeIn > 0 || easeOut > 0) {
        const double speed = 1.0 / (1.0 - easeIn / 2 - easeOut / 2);
        if (u < easeIn)
            u = speed * u * u / (2 * easeIn);
        else if (u > 1 - easeOut)
            u = 1 - speed * (1 - u) * (1 - u) / (2 * easeOut);
        else
            u = speed * (u - easeIn / 2);
    }
    const double offset = from + (to - from) * u;
    return mode == 0 ? QPointF(0, offset) : QPointF(offset, 0);
}

QRectF Compositor::layerFrameRect(const Effect &layer, double time)
{
    QTransform t;
    t.translate(layer.param("x", time), layer.param("y", time));
    t.rotate(layer.param("rotation", time));
    t.scale(layer.param("scale", time) / 100.0, layer.param("scale", time) / 100.0);
    return t.mapRect(layerBox(layer, time));
}

// Spacer: the graphic's unpinned layers, in their order, one after the
// other down (or across) with Spacing between their boxes; the group
// keeps its center, and each layer sits at the group's start, center or
// end across. The last enabled Spacer counts.
static void spaceLayers(QVector<Effect> &out, double time)
{
    const Effect *spacer = nullptr;
    for (const Effect &e : out)
        if (e.enabled && e.type == "spacer")
            spacer = &e;
    if (!spacer)
        return;
    const bool across = spacer->param("direction", time) >= 0.5;
    const double gap = spacer->param("gap", time);
    const int align = std::clamp(int(spacer->param("align", time)), 0, 2);
    QVector<int> index;
    QVector<QRectF> rects;
    QRectF group;
    for (int i = 0; i < out.size(); ++i) {
        const Effect &e = out[i];
        if (!e.enabled || !effects::isLayer(e.type) || !e.strings.value("pinTo").toString().isEmpty())
            continue;
        const QRectF r = Compositor::layerFrameRect(e, time);
        index.append(i);
        rects.append(r);
        group = group.isNull() ? r : group.united(r);
    }
    if (index.size() < 2)
        return;
    double total = gap * (index.size() - 1);
    for (const QRectF &r : rects)
        total += across ? r.width() : r.height();
    double at = (across ? group.center().x() : group.center().y()) - total / 2;
    for (int k = 0; k < index.size(); ++k) {
        const QRectF &r = rects[k];
        const double along = at - (across ? r.left() : r.top());
        const double lo = across ? group.top() - r.top() : group.left() - r.left();
        const double hi = across ? group.bottom() - r.bottom() : group.right() - r.right();
        const double cross = align == 0 ? lo : align == 2 ? hi : (lo + hi) / 2;
        Effect &e = out[index[k]];
        const QPointF shift = across ? QPointF(along, cross) : QPointF(cross, along);
        // Moves keyframes and all, so an animated layer keeps its moves.
        for (const char *key : {"x", "y"}) {
            const double by = key[0] == 'x' ? shift.x() : shift.y();
            if (std::abs(by) < 1e-9)
                continue;
            Param p = e.params.value(key);
            p.value += by;
            for (auto &k : p.keys)
                k.value += by;
            e.params.insert(key, p);
        }
        at += (across ? r.width() : r.height()) + gap;
    }
}

QRectF Compositor::graphicBounds(const QVector<Effect> &layers, double time, QSizeF frame)
{
    QRectF box;
    for (const Effect &e : pinLayers(layers, time, frame))
        if (e.enabled && effects::isLayer(e.type) && e.param("opacity", time) > 0.001) {
            const QRectF r = layerFrameRect(e, time);
            box = box.isNull() ? r : box.united(r);
        }
    return box;
}

QVector<Effect> Compositor::pinLayers(const QVector<Effect> &layers, double time, QSizeF frame)
{
    QVector<Effect> out = layers;
    spaceLayers(out, time);
    // 0 not looked at, 1 being resolved (a loop: stays put), 2 done.
    QVector<int> state(layers.size(), 0);
    // Pin parents by uid, found once (each pinned layer scanned every layer,
    // converting each one's uid, before). The last layer with a uid wins,
    // as the scan did.
    QHash<QString, int> byUid;
    for (int j = 0; j < out.size(); ++j)
        if (effects::isLayer(out[j].type))
            if (const QString uid = out[j].strings.value("uid").toString(); !uid.isEmpty())
                byUid.insert(uid, j);
    const auto still = [time](Effect &e, const QString &key, double value) {
        Param p = e.params.value(key);
        p.keys.clear();
        p.value = value;
        e.params.insert(key, p);
    };
    std::function<void(int)> resolve = [&](int i) {
        if (state[i] != 0)
            return;
        state[i] = 1;
        Effect &e = out[i];
        const QString to = e.strings.value("pinTo").toString();
        const QString edges = e.strings.value("pinEdges").toString();
        const QStringList ref = e.strings.value("pinRef").toString().split(',');
        if (!effects::isLayer(e.type) || to.isEmpty() || edges.isEmpty() || ref.size() != 4) {
            state[i] = 2;
            return;
        }
        QRectF parent;
        if (to == "frame") {
            parent = QRectF(-frame.width() / 2, -frame.height() / 2, frame.width(), frame.height());
        } else {
            int p = byUid.value(to, -1);
            if (p == i)
                p = -1;
            if (p < 0 || state[p] == 1) {
                state[i] = 2;
                return;
            }
            resolve(p);
            if (!out[p].enabled) {
                state[i] = 2;
                return;
            }
            parent = layerFrameRect(out[p], time);
        }
        const QRectF was(QPointF(ref[0].toDouble(), ref[1].toDouble()), QPointF(ref[2].toDouble(), ref[3].toDouble()));
        const double dl = parent.left() - was.left(), dr = parent.right() - was.right();
        const double dt = parent.top() - was.top(), db = parent.bottom() - was.bottom();
        const bool l = edges.contains('l'), r = edges.contains('r'), t = edges.contains('t'), b = edges.contains('b');
        // Both edges pinned: a shape stretches between them, anything else
        // keeps its size and stays centred between the two.
        const bool stretch = e.type == "shape";
        const double scale = std::max(0.01, e.param("scale", time) / 100.0);
        double x = e.param("x", time), y = e.param("y", time);
        if (l && r) {
            x += (dl + dr) / 2;
            if (stretch)
                still(e, "width", std::max(1.0, e.param("width", time) + (dr - dl) / scale));
        } else if (l || r) {
            x += l ? dl : dr;
        }
        if (t && b) {
            y += (dt + db) / 2;
            if (stretch)
                still(e, "height", std::max(1.0, e.param("height", time) + (db - dt) / scale));
        } else if (t || b) {
            y += t ? dt : db;
        }
        still(e, "x", x);
        still(e, "y", y);
        state[i] = 2;
    };
    for (int i = 0; i < out.size(); ++i)
        resolve(i);
    // Text on a Shape layer's path: that layer's outline, where it shows,
    // carried into the text layer's own space (so moving, turning or
    // scaling either keeps the text on the line).
    const auto placed = [time](const Effect &e) {
        QTransform t;
        t.translate(e.param("x", time), e.param("y", time));
        t.rotate(e.param("rotation", time));
        const double s = e.param("scale", time) / 100.0;
        t.scale(s, s);
        return t;
    };
    for (Effect &e : out) {
        if (e.type != "text" || e.strings.value("textPath").toString() != "Shape Layer")
            continue;
        const QString uid = e.strings.value("textPathLayer").toString();
        const auto host = std::find_if(out.cbegin(), out.cend(), [&](const Effect &o) {
            return o.type == "shape" && !uid.isEmpty() && o.strings.value("uid").toString() == uid;
        });
        QPainterPath guide;
        if (host != out.cend()) {
            bool invertible = false;
            const QTransform back = placed(e).inverted(&invertible);
            if (invertible)
                guide = (placed(*host) * back).map(layerPath(*host, time, nullptr));
        }
        e.strings.insert("_guide", QVariant::fromValue(guide));
    }
    return out;
}

QRectF Compositor::layerBox(const Effect &layer, double time)
{
    QRectF background;
    const QPainterPath path = layerPath(layer, time, &background);
    if (layer.type == "shape" || layer.type == "image")
        return path.boundingRect();
    // The text's own block: the background box less the padding it was
    // given (Background Size, as layerPath pads it), never inside out.
    const double pad = qMax(1.0, layer.param("size", time)) * layer.param("bgPadding", time) / 100.0;
    const QRectF box = background.adjusted(pad, pad * 0.6, -pad, -pad * 0.6);
    return box.isValid() ? box : QRectF(background.center(), QSizeF(0, 0));
}

QImage Compositor::renderGraphic(const QVector<Effect> &unpinned, double time, double scale, QSize frame, double fps)
{
    const double outerFps = t_graphicFps;
    t_graphicFps = fps > 0 ? fps : 30;
    const auto restoreFps = qScopeGuard([outerFps] { t_graphicFps = outerFps; });
    const QVector<Effect> effectList = pinLayers(unpinned, time, QSizeF(frame));
    QImage image((QSizeF(frame) * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const Effect &e : effectList) {
        if (!e.enabled || !effects::isLayer(e.type))
            continue;
        const double layerOpacity = e.param("opacity", time) / 100.0;
        if (layerOpacity <= 0.001)
            continue;
        QRectF background;
        QVector<QRectF> lineBoxes;
        // The layer in parts that share an opacity and fill (a text
        // animator's fading or recolored characters); usually one.
        QVector<textpath::Part> parts;
        // Color glyphs (emoji, color fonts), drawn over the face in their
        // own colors; only plain (unanimated) text sets them aside.
        QVector<ColorGlyphs> colorGlyphs;
        if (e.type == "text")
            t_colorGlyphs = &colorGlyphs;
        const QPainterPath whole = layerPath(e, time, &background, &lineBoxes, &parts);
        t_colorGlyphs = nullptr;
        const QTransform italic = e.type == "text" && e.param("fauxItalic", time) >= 0.5 ? QTransform().shear(-0.21, 0) : QTransform();
        QRectF colorBox;
        for (const ColorGlyphs &g : std::as_const(colorGlyphs))
            colorBox = colorBox.united(italic.mapRect(g.run.boundingRect().translated(g.origin)));
        const auto drawColorGlyphs = [&](QPainter &p) {
            const QTransform base = p.transform();
            const QPen pen = p.pen();
            // Glyphs without colors of their own (a letter an emoji font
            // sets, a COLR layer in the foreground color) take the text's.
            p.setPen(QColor(e.strings.value("color", "#ffffff").toString()));
            p.setTransform(italic * base);
            for (const ColorGlyphs &g : std::as_const(colorGlyphs))
                p.drawGlyphRun(g.origin, g.run);
            p.setTransform(base);
            p.setPen(pen);
        };
        QTransform transform;
        transform.scale(scale, scale);
        transform.translate(frame.width() / 2.0 + e.param("x", time), frame.height() / 2.0 + e.param("y", time));
        transform.rotate(e.param("rotation", time));
        const double layerScale = e.param("scale", time) / 100.0;
        transform.scale(layerScale, layerScale);

        const bool stroke = e.param("strokeOn", time) >= 0.5 && e.param("outline", time) > 0;
        const double strokeWidth = e.param("outline", time);
        const bool stroke2 = e.param("stroke2On", time) >= 0.5 && e.param("outline2", time) > 0;
        const double stroke2Width = e.param("outline2", time);
        const QColor fill(e.strings.value("color", "#ffffff").toString());
        const QColor strokeColor(e.strings.value("outlineColor", "#000000").toString());

        // The drop shadows: the layer's silhouette, offset and blurred; the
        // second (when on) under the first. Each part casts its own, as
        // faint as it is.
        // The parameter names made once (each a string built per part per
        // shadow per render before), and each part's stroked silhouette
        // united once for both shadows (the union is slow for text).
        struct ShadowKeys { QString on, color, opacity, angle, distance, size; };
        static const ShadowKeys shadowKeys[2] = {
            {"shadow2On", "shadow2Color", "shadow2Opacity", "shadow2Angle", "shadow2Distance", "shadow2Size"},
            {"shadowOn", "shadowColor", "shadowOpacity", "shadowAngle", "shadowDistance", "shadowSize"}};
        for (const textpath::Part &part : std::as_const(parts)) {
        QPainterPath silhouette;
        bool silhouetteMade = false;
        for (const ShadowKeys &key : shadowKeys) {
            const QPainterPath &path = part.path;
            const double opacity = layerOpacity * part.opacity;
            if (e.param(key.on, time) < 0.5)
                continue;
            QColor shadow(e.strings.value(key.color, "#000000").toString());
            shadow.setAlphaF(qBound(0.0, e.param(key.opacity, time) / 100.0, 1.0));
            const double angle = qDegreesToRadians(e.param(key.angle, time));
            const double distance = e.param(key.distance, time);
            if (!silhouetteMade) {
                silhouetteMade = true;
                silhouette = path;
                if (stroke || stroke2) {
                    QPainterPathStroker stroker;
                    stroker.setWidth((stroke ? strokeWidth : 0) * 2 + (stroke2 ? stroke2Width : 0) * 2);
                    const QPen pen = graphicsPen(Qt::black, strokeWidth * 2, e.type == "text");
                    stroker.setJoinStyle(pen.joinStyle());
                    stroker.setCapStyle(pen.capStyle());
                    stroker.setMiterLimit(pen.miterLimit());
                    silhouette = silhouette.united(stroker.createStroke(path));
                }
            }
            const QPainterPath device = transform.map(silhouette);
            const int blur = qMax(0, int(e.param(key.size, time) * scale * layerScale / 2));
            const QRectF shape = colorGlyphs.isEmpty() ? device.boundingRect() : device.boundingRect().united(transform.mapRect(colorBox));
            // Only the part that can land in the frame (with the blur's
            // reach): a big scale or a far shadow never allocates gigabytes.
            const QPointF offset = QPointF(std::sin(angle), -std::cos(angle)) * distance * scale * layerScale;
            const double reach = blur * 3 + 2;
            const QRectF visible = QRectF(image.rect()).translated(-offset).adjusted(-reach, -reach, reach, reach);
            const QRectF bounds = shape.adjusted(-reach, -reach, reach, reach).intersected(visible).toAlignedRect();
            if (bounds.isEmpty())
                continue;
            QImage shadowImage(bounds.size().toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
            if (shadowImage.isNull())
                continue;
            shadowImage.fill(Qt::transparent);
            {
                QPainter sp(&shadowImage);
                sp.setRenderHint(QPainter::Antialiasing);
                sp.translate(-bounds.topLeft());
                // Solid first when color glyphs join it, so the tint below
                // applies the shadow's opacity once.
                sp.fillPath(device, colorGlyphs.isEmpty() ? shadow : QColor(shadow.red(), shadow.green(), shadow.blue()));
                if (!colorGlyphs.isEmpty()) {
                    // Color glyphs cast the shadow's color too.
                    sp.setTransform(transform * QTransform::fromTranslate(-bounds.left(), -bounds.top()));
                    drawColorGlyphs(sp);
                    sp.resetTransform();
                    sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    sp.fillRect(shadowImage.rect(), shadow);
                }
            }
            boxBlur(shadowImage, blur);
            painter.save();
            painter.setOpacity(opacity);
            painter.drawImage(bounds.topLeft() + offset, shadowImage);
            painter.restore();
        }
        }

        painter.save();
        painter.setOpacity(layerOpacity);
        painter.setTransform(transform);
        if (e.type == "image") {
            const QPainterPath &path = whole;
            const QString file = e.strings.value("path").toString();
            const QImage picture = isVideoLayerFile(file) ? layerVideoFrame(file, time / (fps > 0 ? fps : 30)) : layerImage(file);
            if (picture.isNull()) {
                // Offline: a hatched box where the picture was.
                painter.fillPath(path, QBrush(QColor(200, 60, 60, 160), Qt::BDiagPattern));
                painter.strokePath(path, QPen(QColor(200, 60, 60), 2));
            } else {
                painter.drawImage(path.boundingRect(), picture);
            }
            painter.restore();
            continue;
        }
        if (e.type == "text" && e.param("bgOpacity", time) > 0) {
            QColor bg(e.strings.value("bgColor", "#000000").toString());
            bg.setAlphaF(qBound(0.0, e.param("bgOpacity", time) / 100.0, 1.0));
            // Graphics > Background fill: one box, or a box per line.
            const double radius = e.param("bgRadius", time);
            auto fillBox = [&](const QRectF &box) {
                if (radius <= 0) {
                    painter.fillRect(box, bg);
                    return;
                }
                QPainterPath rounded;
                const double r = qMin(radius, qMin(box.width(), box.height()) / 2);
                rounded.addRoundedRect(box, r, r);
                painter.fillPath(rounded, bg);
            };
            if (e.param("bgPerLine", time) >= 0.5 || effects::graphicsOptions().backgroundPerLine)
                for (const QRectF &box : std::as_const(lineBoxes))
                    fillBox(box);
            else
                fillBox(background);
        }
        // Mask with Text (and Mask with Shape): the layer cuts its outline
        // out of the layers under it (or, inverted, keeps only that),
        // showing the video below.
        if ((e.type == "text" && e.param("maskWithText", time) >= 0.5) || (e.type == "shape" && e.param("maskWithShape", time) >= 0.5)) {
            // Inverted keeps only the outline: everything outside it is cut
            // (a composition mode only touches what's drawn, so the outside
            // is drawn as a shape of its own).
            painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            if (e.param("maskInvert", time) >= 0.5) {
                QPainterPath outside;
                outside.addRect(painter.worldTransform().inverted().mapRect(QRectF(QPointF(0, 0), QSizeF(painter.device()->width(), painter.device()->height()))));
                painter.fillPath(outside.subtracted(whole), Qt::black);
            } else {
                painter.fillPath(whole, Qt::black);
            }
            painter.restore();
            continue;
        }
        struct BlurLevel {
            QVector<std::function<void(QPainter &)>> faces;
            QVector<double> opacities;
            QRectF box;
        };
        QMap<double, BlurLevel> blurLevels;
        for (const textpath::Part &part : std::as_const(parts)) {
        const QPainterPath &path = part.path;
        // A part's face: depth, strokes and fill, drawn by `painter` (the
        // frame's, or a blurred part's own image).
        // `path` and `part` by value: blurred faces are drawn after the loop.
        const auto drawFace = [&, path, part](QPainter &painter) {
        // Depth: the layer's silhouette (strokes included) stacked back
        // along the angle, nearest copy last, solid under the face.
        if (e.param("depthOn", time) >= 0.5 && e.param("depthSize", time) > 0) {
            QPainterPath silhouette = path;
            if (stroke || stroke2) {
                QPainterPathStroker stroker;
                stroker.setWidth((stroke ? strokeWidth : 0) * 2 + (stroke2 ? stroke2Width : 0) * 2);
                const QPen outline = graphicsPen(Qt::black, strokeWidth * 2, e.type == "text");
                stroker.setJoinStyle(outline.joinStyle());
                stroker.setCapStyle(outline.capStyle());
                stroker.setMiterLimit(outline.miterLimit());
                silhouette = silhouette.united(stroker.createStroke(path));
            }
            const double depth = e.param("depthSize", time);
            const double angle = qDegreesToRadians(e.param("depthAngle", time));
            const QPointF step(std::sin(angle), -std::cos(angle));
            const QColor depthColor(e.strings.value("depthColor", "#404040").toString());
            // A copy every device pixel or so, at most 96: smooth edges
            // without hundreds of fills on a deep extrusion.
            const int copies = qBound(1, int(std::ceil(depth * scale * layerScale)), 96);
            for (int i = copies; i >= 1; --i)
                painter.fillPath(silhouette.translated(step * (depth * i / copies)), depthColor);
        }
        // Stroke position: Outer (Premiere's default) under the fill,
        // Center on the outline, Inner clipped inside it.
        const int strokePosition = int(e.param("strokePosition", time));
        const bool fillOn = e.param("fillOn", time) >= 0.5;
        // Joins, caps and miter limit follow Preferences > Graphics.
        QPen pen = graphicsPen(strokeColor, strokeWidth * (strokePosition == 1 ? 1 : 2), e.type == "text");
        styleStroke(pen, e, time);
        // The second stroke rings the first from outside.
        if (stroke2) {
            const double inner = stroke && strokePosition == 0 ? strokeWidth : stroke && strokePosition == 1 ? strokeWidth / 2 : 0;
            painter.strokePath(path, graphicsPen(QColor(e.strings.value("outlineColor2", "#ffffff").toString()),
                                                 (inner + stroke2Width) * 2, e.type == "text"));
        }
        if (stroke && strokePosition == 0)
            painter.strokePath(path, pen);
        // Fill: a color, or a linear or radial gradient across the layer.
        QBrush fillBrush(part.fill.isValid() ? part.fill : fill);
        const QString fillType = e.strings.value("fillType", "Solid").toString();
        if (fillType != "Solid" && !part.fill.isValid()) {
            const QRectF box = whole.boundingRect(); // one gradient across every part
            const QColor end(e.strings.value("color2", "#000000").toString());
            const QGradientStops stops = gradientStops(e.strings.value("gradientStops").toString(), fill, end);
            if (fillType == "Radial Gradient") {
                QRadialGradient gradient(box.center(), qMax(1.0, qMax(box.width(), box.height()) / 2));
                gradient.setStops(stops);
                fillBrush = QBrush(gradient);
            } else {
                const double a = qDegreesToRadians(e.param("gradientAngle", time) - 90);
                const QPointF dir(std::cos(a), std::sin(a));
                const double half = (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) / 2;
                QLinearGradient gradient(box.center() - dir * half, box.center() + dir * half);
                gradient.setStops(stops);
                fillBrush = QBrush(gradient);
            }
        }
        if (fillOn) {
            painter.fillPath(path, fillBrush);
            // Faux Bold thickens the letters with a stroke of their own color.
            if (e.type == "text" && e.param("fauxBold", time) >= 0.5) {
                QPen bold(fillBrush, qMax(0.5, e.param("size", time) * 0.035));
                bold.setJoinStyle(Qt::RoundJoin);
                painter.strokePath(path, bold);
            }
        }
        if (stroke && strokePosition == 1) {
            painter.strokePath(path, pen);
        } else if (stroke && strokePosition == 2) {
            painter.save();
            painter.setClipPath(path);
            painter.strokePath(path, pen);
            painter.restore();
        }
        };
        if (part.blur <= 0) {
            painter.setOpacity(layerOpacity * part.opacity);
            drawFace(painter);
            if (!colorGlyphs.isEmpty() && e.param("fillOn", time) >= 0.5)
                drawColorGlyphs(painter);
            continue;
        }
        // Blurred (a text animator's Blur): every part at one blur level
        // shares an image, each drawn in it at its own opacity, and the
        // image is blurred once (blur is linear, so that is the same as
        // blurring each) and laid on the frame.
        BlurLevel &level = blurLevels[part.blur];
        level.faces.append(drawFace);
        level.opacities.append(part.opacity);
        level.box = level.box.united(path.boundingRect());
        }
        for (auto it = blurLevels.cbegin(); it != blurLevels.cend(); ++it) {
            const double blur = it.key();
            const BlurLevel &level = it.value();
            // Three box passes of radius r spread 3r: r is half the blur.
            const double reach = (stroke ? strokeWidth * 2 : 0) + (stroke2 ? stroke2Width * 2 : 0)
                                 + (e.param("depthOn", time) >= 0.5 ? e.param("depthSize", time) : 0) + blur * 1.5 + 2;
            const QRect bounds = transform.mapRect(level.box.adjusted(-reach, -reach, reach, reach)).toAlignedRect().intersected(image.rect());
            if (bounds.isEmpty())
                continue;
            QImage face(bounds.size(), QImage::Format_ARGB32_Premultiplied);
            face.fill(Qt::transparent);
            {
                QPainter fp(&face);
                fp.setRenderHint(QPainter::Antialiasing);
                fp.setTransform(transform * QTransform::fromTranslate(-bounds.left(), -bounds.top()));
                for (int k = 0; k < level.faces.size(); ++k) {
                    fp.setOpacity(level.opacities[k]);
                    level.faces[k](fp);
                }
            }
            boxBlur(face, qMax(1, int(std::lround(blur * scale * layerScale / 2))));
            painter.save();
            painter.resetTransform();
            painter.setOpacity(layerOpacity);
            painter.drawImage(bounds.topLeft(), face);
            painter.restore();
        }
        painter.restore();
    }
    return image;
}

QImage Compositor::renderTitle(const Effect &text, double time, double scale, QSizeF *size)
{
    const QString content = effects::shapeText(text.strings.value("text").toString());
    const double pixels = qMax(1.0, text.param("size", time) * scale);
    QFont font = graphicsFont(text.strings.value("font").toString());
    font.setPixelSize(qMax(1, int(std::lround(pixels))));
    const QString weight = text.strings.value("weight", "Bold").toString();
    font.setWeight(weight == "Black" ? QFont::Black : weight == "Bold" ? QFont::Bold : weight == "Medium" ? QFont::Medium : QFont::Normal);
    font.setLetterSpacing(QFont::AbsoluteSpacing, text.param("tracking", time) * pixels / 1000.0);
    const QFontMetricsF metrics(font);
    const QStringList lines = content.split('\n');
    double width = 1;
    for (const QString &line : lines)
        width = qMax(width, metrics.horizontalAdvance(line));
    const double lineHeight = metrics.lineSpacing();
    const double height = qMax(1.0, lineHeight * lines.size());
    const double stroke = text.param("outline", time) * scale;
    const double bgOpacity = text.param("bgOpacity", time) / 100.0;
    // Room for the background and for a wide outline, whichever is more.
    const double pad = bgOpacity > 0 ? qMax(pixels * 0.3, stroke + 2) : stroke + 2;

    QImage image(qMax(1, int(std::ceil(width + 2 * pad))), qMax(1, int(std::ceil(height + 2 * pad))),
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    if (bgOpacity > 0) {
        QColor bg(text.strings.value("bgColor", "#000000").toString());
        bg.setAlphaF(qBound(0.0, bgOpacity, 1.0));
        painter.fillRect(image.rect(), bg);
    }
    const QString align = text.strings.value("align", "Center").toString();
    QPainterPath path;
    for (int i = 0; i < lines.size(); ++i) {
        const double lineWidth = metrics.horizontalAdvance(lines[i]);
        const double x = pad + (align == "Left" ? 0 : align == "Right" ? width - lineWidth : (width - lineWidth) / 2);
        path.addText(x, pad + i * lineHeight + metrics.ascent(), font, lines[i]);
    }
    if (stroke > 0) {
        painter.strokePath(path, graphicsPen(QColor(text.strings.value("outlineColor", "#000000").toString()), stroke * 2, true));
    }
    painter.fillPath(path, QColor(text.strings.value("color", "#ffffff").toString()));
    painter.end();
    if (size)
        *size = QSizeF(image.width() / scale, image.height() / scale);
    return image;
}

Compositor::MediaSource Compositor::mediaSource(const TimelineState &state, const Clip &clip, QVector<MediaJob> *missing)
{
    MediaSource source;
    source.path = clip.path;
    // A still edited in the Image editor shows as its rendered recipe.
    if (clip.kind == "media" && clip.sourceUs < 0 && !clip.path.isEmpty() && !forcedOffline(clip.path))
        if (const QString edited = imageedit::renderedFor(clip.path); !edited.isEmpty()) {
            source.path = edited;
            return source;
        }
    if (clip.kind != "media" || clip.sourceUs < 0 || clip.path.isEmpty() || forcedOffline(clip.path))
        return source;
    const Effect *warp = clip.effect("warpStabilizer");
    if (warp && warp->enabled) {
        const MediaJob job = MediaJob::stabilize(clip.path, *warp);
        if (!outputReady(job.output)) {
            // Optical Flow waits for the stabilized file it would read.
            source.stabilizing = job.output;
            if (missing)
                missing->append(job);
            return source;
        }
        source.path = job.output;
    }
    // Pixel Motion Blur reads the stabilized file when there is one, and
    // Optical Flow then retimes the blurred one.
    if (MediaJob blur; pixelBlurJob(state, clip, source.path, &blur)) {
        if (!outputReady(blur.output)) {
            source.blurring = blur.output;
            if (missing)
                missing->append(blur);
            return source;
        }
        source.path = blur.output;
        source.blurred = true;
    }
    if (clip.interpolation == 2 && std::abs(clip.speed - 1) > 1e-6) {
        const double factor = clip.speed * MediaInfo::interpretation(clip.path);
        const MediaJob job = MediaJob::opticalFlow(source.path, factor, state.fpsNum, state.fpsDen);
        if (outputReady(job.output)) {
            source.path = job.output;
            source.flowFactor = factor;
        } else if (missing) {
            missing->append(job);
        }
    }
    return source;
}

QVector<MediaJob> Compositor::missingJobs(const SequenceSet &scene, qint64 from, qint64 to)
{
    QVector<MediaJob> jobs;
    QSet<QString> queued;
    t_exactOutputs = true;
    const auto exact = qScopeGuard([] { t_exactOutputs = false; });
    for (auto it = scene.sequences.begin(); it != scene.sequences.end(); ++it) {
        const TimelineState &state = it.value();
        for (const Clip &clip : state.clips) {
            if (!clip.enabled || !state.validTrack(clip.track) || !state.tracks[clip.track].video)
                continue;
            // Nested sequences may show any of their clips; the root only
            // what the range covers.
            const ClipSpan span = clipSpan(state, clip);
            if (it.key() == scene.root && (span.to <= from || span.from >= to))
                continue;
            QVector<MediaJob> wanted;
            mediaSource(state, clip, &wanted);
            if (MediaJob morph; morphCutJob(state, clip, &morph) && !outputReady(morph.output))
                wanted.append(morph);
            for (const MediaJob &job : wanted)
                if (!queued.contains(job.output)) { // a set, not a search of the list per job
                    queued.insert(job.output);
                    jobs.append(job);
                }
        }
    }
    // An Optical Flow render of a stabilized clip is named after the
    // stabilized file, so it shows up here only once that exists: callers
    // ask again after running these.
    return jobs;
}

QImage Compositor::banner(const QString &text, QSize size)
{
    const QString key = text + QString::number(size.width()) + "x" + QString::number(size.height());
    if (key == m_bannerKey)
        return m_bannerImage;
    // Premiere's blue strip across the middle of the clip in the monitor.
    QImage image(size.expandedTo(QSize(64, 36)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const double band = std::max(14.0, image.height() * 0.09);
    const QRectF strip(0, (image.height() - band) / 2, image.width(), band);
    painter.fillRect(strip, QColor(35, 110, 200, 220));
    QFont font("Noto Sans");
    font.setPixelSize(std::max(8, int(band * 0.42)));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(strip, Qt::AlignCenter, text);
    painter.end();
    m_bannerKey = key;
    m_bannerImage = image;
    return image;
}

hdr::ToneMap Compositor::toneMapFor(const TimelineState &state) const
{
    if (m_options.toneMap)
        return *m_options.toneMap;
    hdr::ToneMap map;
    const QString &method = state.settings.toneMapMethod;
    map.method = !state.settings.autoToneMap ? int(hdr::ToneMap::Clip) : hdr::toneMapMethod(method);
    return map;
}

FrameLayers Compositor::layers(const TimelineState &state, qint64 frame, double scale)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    return layers(set, frame, scale);
}

FrameLayers Compositor::layers(const SequenceSet &set, qint64 frame, double scale)
{
    ++m_tick;
    FrameLayers result;
    result.frame = frame;
    // An HDR sequence composites in its working space (Rec. 2100 PQ or
    // HLG) on the GPU; the monitors see it tone-mapped by the root's
    // settings.
    if (const TimelineState *root = set.find(set.root)) {
        result.working = hdr::workingTransfer(root->settings.workingColorSpace);
        result.toneMap = toneMapFor(*root);
        result.toneMap.inverseGraphics = root->settings.inverseGraphics && root->settings.toneMappedOutput;
        if (result.working && !m_options.toneMap)
            result.toneMap.method = hdr::toneMapMethod(root->settings.outputCurve());
        // Only the final conversion, never individual inputs or nested layers.
        if (result.working && root->settings.outputGamutCompression)
            result.toneMap.gamutCompress = true;
    }
    // Captions go over everything, previews included.
    auto addCaption = [&](FrameLayers &into) {
        const TimelineState *state = set.find(set.root);
        if (!state || !state->showCaptions)
            return;
        const QVector<const Caption *> shown = state->captionsShownAt(frame);
        if (m_captions.size() < shown.size())
            m_captions.resize(shown.size());
        // Each caption below the last's top, so languages stack rather than overlap.
        double ceiling = -1; // in sequence pixels
        const int graphicsGen = effects::graphicsGeneration();
        const double fps = state->fps();
        const QSize pixels = (QSizeF(state->width, state->height) * qBound(0.05, scale, 1.0)).toSize();
        for (int slot = 0; slot < shown.size(); ++slot) {
            const Caption *caption = shown[slot];
            CaptionCache &cache = m_captions[slot];
            const qint64 offset = frame - caption->start;
            const bool unchanged = !cache.image.isNull()
                                   && cache.id == caption->id
                                   && cache.width == pixels.width() && cache.height == pixels.height()
                                   && cache.graphicsGen == graphicsGen
                                   && cache.captions.isSharedWith(state->captions)
                                   && cache.styles.isSharedWith(state->captionStyles)
                                   && cache.tracks.isSharedWith(state->captionTracks)
                                   && (!cache.moving || (cache.offset == offset && cache.fps == fps));
            if (!unchanged) {
                const CaptionStyle &style = state->captionStyleFor(*caption);
                const QString standard = caption->track >= 0 && caption->track < state->captionTracks.size()
                                             ? state->captionTracks[caption->track].format : QString();
                const QRectF safe = captionSafeArea(standard, QSizeF(state->width, state->height));
                // Animated captions change every frame: when `offset` advances,
                // miss immediately without serializing caption/style JSON.
                const bool moving = captionanim::animated(*caption, style);
                const bool sameRendered = !cache.image.isNull()
                                          && cache.moving == moving
                                          && (!moving || (cache.offset == offset && cache.fps == fps))
                                          && cache.width == pixels.width() && cache.height == pixels.height()
                                          && cache.graphicsGen == graphicsGen
                                          && cache.standard == standard && cache.safe == safe
                                          && (moving ? cache.caption == *caption : cache.caption.text == caption->text)
                                          && cache.style == style;
                if (!sameRendered) {
                    g_captionRenderCount.fetch_add(1, std::memory_order_relaxed);
                    cache.image = moving ? captionanim::render(*caption, style, offset, fps, pixels, safe)
                                         : captionImage(caption->text, pixels, style, safe);
                    cache.top = cache.bottom = -1;
                    cache.style = style;
                    cache.caption = *caption;
                    cache.standard = standard;
                    cache.safe = safe;
                }
                cache.captions = state->captions;
                cache.styles = state->captionStyles;
                cache.tracks = state->captionTracks;
                cache.id = caption->id;
                cache.width = pixels.width();
                cache.height = pixels.height();
                cache.fps = fps;
                cache.graphicsGen = graphicsGen;
                cache.moving = moving;
                cache.offset = offset;
            }
            Layer layer;
            layer.kind = Layer::Image;
            layer.image = cache.image;
            layer.size = QSizeF(state->width, state->height);
            layer.center = QPointF(state->width / 2.0, state->height / 2.0);
            if (shown.size() > 1) {
                // The painted rows, scanned once per new image (alpha only).
                if (cache.top < 0) {
                    const QImage img = cache.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    cache.top = img.height();
                    cache.bottom = 0;
                    for (int y = 0; y < img.height(); ++y) {
                        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
                        for (int x = 0; x < img.width(); ++x)
                            if (qAlpha(row[x])) {
                                cache.top = std::min(cache.top, y);
                                cache.bottom = y + 1;
                                break;
                            }
                    }
                }
                const double toSeq = double(state->height) / std::max(1, cache.image.height());
                const double top = cache.top * toSeq, bottom = cache.bottom * toSeq;
                if (cache.bottom > cache.top) {
                    double shift = 0;
                    const double gap = state->height * 0.01;
                    if (ceiling >= 0 && bottom + gap > ceiling)
                        shift = ceiling - gap - bottom;
                    layer.center.ry() += shift;
                    ceiling = top + shift;
                }
            }
            into.layers.append(layer);
        }
    };
    // A current render preview stands in for the whole stack of layers.
    if (m_options.usePreviews) {
        QString path;
        qint64 us = 0;
        const TimelineState *state = set.find(set.root);
        if (state && PreviewCache::instance()->lookup(set.root, frame, &path, &us)) {
            VideoDecoder *decoder = video(qint64(qHash(path)) | (qint64(1) << 62), path);
            if (const VideoFramePtr picture = decoder->isOpen() ? (decoder->setDraft(m_options.draft), decoder->setPreferSoftware(m_options.paused), decoder->frame(us)) : nullptr) {
                Layer layer;
                layer.kind = Layer::Frame;
                layer.frame = picture;
                layer.size = QSizeF(state->width, state->height);
                layer.center = QPointF(state->width / 2.0, state->height / 2.0);
                result.width = state->width;
                result.height = state->height;
                result.layers.append(layer);
                addCaption(result);
                trim(m_tick > 4 ? m_tick - 4 : 0);
                return result;
            }
        }
    }
    build(set, set.root, frame, qBound(0.05, scale, 1.0), 0, &result);
    if (const TimelineState *root = set.find(set.root))
        result.linear = root->settings.compositeLinear;
    addCaption(result);
    trim(m_tick > 4 ? m_tick - 4 : 0);
    return result;
}

static void refineKey(Layer &layer);
static void applyOpenFx(Layer &layer, const Clip &clip, double time, double fps);

// The Effects panel's badges, kept next to the switch in build() they
// describe (keep them in step). Accelerated: drawn by the GPU renderer
// (a source-pass value, a layer property, a stylize or layer pass); the
// generators drawn on the CPU and OpenFX aren't. 32-bit: worked out in
// floating point in the layer's source pass, straight from the decoded
// frame (10 and 12-bit sources keep their precision through it). YUV:
// a per-pixel color change made in the very shader that turns the
// decoded YUV into RGB, so no pass or conversion of its own.
int Compositor::effectBadges(const QString &type)
{
    static const QSet<QString> source{"sharpen", "colorMode", "mosaic", "flipH", "flipV", "ultraKey", "mirror", "noise",
                                      "lensDistortion", "unsharpMask", "vignette"};
    static const QSet<QString> geometry{"transform", "crop", "autoReframe", "roll", "smartZoom"};
    // Shadows are the layer's silhouette, Echo and Ghosting nested layers of
    // past frames, Track Matte a matte layer: all drawn by the GPU.
    static const QSet<QString> passes{"blur", "fastBlur", "directionalBlur", "paintBucket", "dropShadow", "radialShadow",
                                      "echo", "ghosting", "trackMatte", "webcamBubble"};
    static const QSet<QString> cpuDrawn{"lightning", "particles"};
    const bool grade = effects::gradesColor(type) || autofx::handles(type);
    const bool float32 = grade || source.contains(type) || geometry.contains(type) || behaviors::handles(type);
    // The modern effects (Premiere 25.5 to 27) are one GPU pass each, in 8 bits.
    const bool accelerated = float32 || passes.contains(type) || stylize::handles(type) || modernfx::handles(type)
                             || (layerfx::handles(type) && !generators::handles(type) && !cpuDrawn.contains(type));
    return (accelerated ? BadgeAccelerated : 0) | (float32 ? Badge32 : 0) | (grade ? BadgeYuv : 0);
}

Compositor::VideoPlan Compositor::videoPlan(const TimelineState &state, int sequenceId)
{
    if (m_videoPlans.size() >= 32 && !m_videoPlans.contains(sequenceId))
        m_videoPlans.clear();
    VideoPlan &plan = m_videoPlans[sequenceId];
    if (plan.clips.isSharedWith(state.clips) && plan.tracks.isSharedWith(state.tracks))
        return plan;
    plan.clips = state.clips;
    plan.tracks = state.tracks;
    plan.rows.clear();
    plan.rows.resize(state.tracks.size());
    for (int i = 0; i < state.clips.size(); ++i) {
        const Clip &clip = state.clips[i];
        if (!state.validTrack(clip.track) || !state.tracks[clip.track].video)
            continue;
        const ClipSpan span = clipSpan(state, clip);
        plan.rows[clip.track].append({i, span.from, span.to, span.to, span.from});
    }
    for (auto &row : plan.rows) {
        // Match clipsOnTrack's order, including equal starts.
        std::sort(row.begin(), row.end(), [&](const auto &a, const auto &b) {
            return state.clips[a.index].start < state.clips[b.index].start;
        });
        for (int i = 1; i < row.size(); ++i)
            row[i].latestEnd = qMax(row[i].to, row[i - 1].latestEnd);
        for (int i = int(row.size()) - 2; i >= 0; --i)
            row[i].earliestStart = qMin(row[i].from, row[i + 1].earliestStart);
    }
    return plan;
}

namespace {

bool fxPassPreservesOpaque(const layerfx::Pass &pass)
{
    return pass.kind == layerfx::kColorAdjustKind && !pass.input;
}

bool styleOpPreservesOpaque(const StyleOp &op)
{
    if (op.map)
        return false;
    switch (op.kind) {
    case StyleOp::Grain:
    case StyleOp::Sharpen:
    case StyleOp::Unsharp:
    case StyleOp::Noise:
    case StyleOp::Vignette:
    case StyleOp::DirectionalBlur:
        return true;
    default:
        return false;
    }
}

// Strict safety predicate for an adjustment layer (including Sequence Style):
// true ONLY when the adjustment layer is guaranteed to replace 100% of the
// full frame opaquely without alpha-punching, geometry warps, masks, crops,
// partial opacity, non-Normal blend modes, shadows, or track transitions.
bool adjustmentReplacesBelow(const Layer &layer, const Clip &clip, const EdgeState &edge, double W, double H,
                             bool trackHasTransition, bool shadowOnly, int layersBeforeClip, int layersNow)
{
    auto near = [](double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; };
    if (trackHasTransition || shadowOnly || layersNow != layersBeforeClip)
        return false;
    if (layer.kind != Layer::Nested || !layer.nested)
        return false;
    if (layer.opacity < 0.999 || edge.opacity < 0.999 || !near(edge.zoom, 1.0, 1e-6) || edge.dip > 0.001)
        return false;
    if (layer.blend != effects::Normal || layer.maskShape != 0 || !layer.crop.isNull())
        return false;
    if (!near(layer.rotation, 0.0, 1e-6) || !near(layer.anchor.x(), 0.0, 1e-6) || !near(layer.anchor.y(), 0.0, 1e-6))
        return false;
    if (!near(layer.size.width(), W) || !near(layer.size.height(), H)
        || !near(layer.center.x(), W / 2.0) || !near(layer.center.y(), H / 2.0))
        return false;
    if (layer.matte || !layer.motionSamples.isEmpty() || layer.pad > 0.0 || layer.silhouette)
        return false;
    if (layer.source.key || layer.source.lens != 0.0f || layer.source.mirror)
        return false;
    for (const layerfx::Pass &pass : layer.fx)
        if (!fxPassPreservesOpaque(pass))
            return false;
    for (const StyleOp &op : layer.styles)
        if (!styleOpPreservesOpaque(op))
            return false;
    for (const Effect &e : clip.effects) {
        if (!e.enabled)
            continue;
        if (ofx::isPlugin(e.type) || screenfx::handles(e.type) || behaviors::handles(e.type) || typewriterfx::handles(e.type)
            || e.type == QLatin1String("transform") || e.type == QLatin1String("crop")
            || e.type == QLatin1String("autoReframe") || e.type == QLatin1String("autoAlign")
            || e.type == QLatin1String("motionTile") || e.type == QLatin1String("dropShadow")
            || e.type == QLatin1String("radialShadow") || e.type == QLatin1String("trackMatte")
            || e.type == QLatin1String("mirror") || e.type == QLatin1String("lensDistortion")
            || e.type == QLatin1String("ultraKey"))
            return false;
    }
    return true;
}

// Conservative opaque full-frame occlusion whitelist for skipping lower-track
// decodes and shading. Returns true ONLY when the clip is guaranteed to cover
// [0, W] x [0, H] at 100% opacity with no alpha, mask, crop, rotation, blur,
// transition, parenting, or alpha/geometry-modifying effects.
bool clipFullyCoversOpaque(const TimelineState &state, const Clip &stored, qint64 frame, const RenderOptions &options,
                           double (*posterizeFn)(const TimelineState &, const Clip &, double))
{
    if (!stored.enabled || stored.transIn > 0 || stored.transOut > 0)
        return false;
    if (stored.kind != QLatin1String("media") && stored.kind != QLatin1String("black") && stored.kind != QLatin1String("matte"))
        return false;
    if (stored.item.value("adjustmentLayer").toBool())
        return false;
    if (stored.item.value(parenting::parentKey()).toInt() > 0)
        return false;
    if (motionblur::switchedOn(stored))
        return false;
    if (stored.kind == QLatin1String("media")) {
        if (stored.path.isEmpty() || Compositor::forcedOffline(stored.path))
            return false;
        if (stored.fieldMode > 0)
            return false;
        if (stored.interpolation == 3 || (stored.interpolation >= 1 && std::abs(stored.speed - 1.0) > 1e-6))
            return false;
        if (!MediaInfo::knownOpaque(stored.path))
            return false;
        const QSize native = MediaInfo::knownDisplaySize(stored.path);
        if (!native.isValid() || native.width() <= 0 || native.height() <= 0)
            return false;
    }

    Clip masterScratch, colorScratch;
    const Clip &mastered = state.withMasterEffects(stored, masterScratch);
    const Clip &clip = [&]() -> const Clip & {
        if (!std::any_of(mastered.effects.cbegin(), mastered.effects.cend(), [](const Effect &e) { return e.hasColorKeys(); }))
            return mastered;
        colorScratch = mastered;
        const double at = colorScratch.sourceAt(double(frame));
        for (Effect &e : colorScratch.effects)
            e.resolveColors(at);
        return colorScratch;
    }();

    expressions::Scope expressionScope(&state, &clip);
    const EdgeState edge = edgeState(state, clip, double(frame), false);
    if (edge.opacity < 0.999 || edge.zoom < 0.999 || edge.dip > 0.001 || edge.morph >= 0 || edge.hold >= 0)
        return false;

    const double shownFrame = posterizeFn(state, clip, double(frame));
    if (parenting::delta(state, clip, shownFrame).active)
        return false;

    double time = clip.sourceAt(shownFrame);
    if (clip.sourceUs >= 0)
        time = qBound(0.0, time, double(state.sourceFrames(clip) - 1));
    if (clip.holdAt >= 0 && clip.holdFilters)
        time = clip.sourceUs >= 0 ? qBound(0.0, clip.holdAt, double(state.sourceFrames(clip) - 1)) : clip.holdAt;

    const double opacity = clip.param("opacity", "opacity", time, 100) / 100.0 * edge.opacity;
    if (opacity < 0.999)
        return false;
    if (int(clip.param("opacity", "blend", time, 0)) != effects::Normal)
        return false;
    if (const Effect *op = clip.effect("opacity"); op && op->enabled && effects::hasMask(*op, time))
        return false;
    if (clip.param("motion", "antiFlicker", time, 0) > 0.0)
        return false;

    bool hasColorMask = false;
    for (const Effect &e : clip.effects)
        if (e.enabled && e.type == QLatin1String("colorMask")) {
            hasColorMask = true;
            break;
        }
    for (const Effect &e : clip.effects) {
        if (!e.enabled)
            continue;
        const QString &t = e.type;
        if (t == QLatin1String("motion") || t == QLatin1String("opacity") || t == QLatin1String("timeRemap")
            || t == QLatin1String("posterizeTime"))
            continue;
        if (t == QLatin1String("matte") && clip.kind == QLatin1String("matte"))
            continue;
        if (t == QLatin1String("colorMode") || t == QLatin1String("colorStyle")) {
            if (hasColorMask || effects::hasMask(e, time))
                return false;
            continue;
        }
        const bool pureColor =
            lumetri::isColorEffect(t) || t == QLatin1String("brightness") || t == QLatin1String("gamma")
            || t == QLatin1String("bw") || t == QLatin1String("invert") || t == QLatin1String("tint")
            || t == QLatin1String("vignette");
        if (pureColor && !effects::hasMask(e, time)) {
            if (t == QLatin1String("lumetri") && e.param("hslOn", time) >= 0.5
                && (e.param("hslDenoise", time) > 0 || e.param("hslBlur", time) > 0))
                return false;
            continue;
        }
        return false;
    }

    if (clip.kind == QLatin1String("media")) {
        const Compositor::MediaSource resolved = Compositor::mediaSource(state, clip, nullptr);
        if (resolved.path != clip.path || !resolved.stabilizing.isEmpty() || !resolved.blurring.isEmpty() || resolved.flowFactor > 0)
            return false;
    } else if (clip.kind == QLatin1String("matte")) {
        const QColor color = clip.effect("matte")
                                 ? QColor(clip.effect("matte")->strings.value("color").toString())
                                 : QColor("#3a6ea5");
        if (!color.isValid() || color.alpha() != 255)
            return false;
    }

    const double W = state.width, H = state.height;
    const double rotation = clip.param("motion", "rotation", time, 0);
    if (std::abs(rotation) > 1e-6)
        return false;
    const double motionScale = clip.param("motion", "scale", time, 100) / 100.0;
    if (motionScale <= 0.0)
        return false;
    const double widthScale = clip.param("motion", "uniform", time, 1) >= 0.5
                                  ? 1.0
                                  : clip.param("motion", "scaleWidth", time, 100) / 100.0 / qMax(1e-6, motionScale);
    if (widthScale <= 0.0)
        return false;

    QSizeF baseSize;
    if (clip.kind == QLatin1String("media")) {
        const QSize native = MediaInfo::knownDisplaySize(clip.path);
        const bool fitClip = clip.fit < 0 ? options.fitToFrame : clip.fit == 1;
        const double fit = fitClip ? qMin(W / native.width(), H / native.height()) : 1.0;
        baseSize = QSizeF(native) * fit;
    } else {
        baseSize = itemSize(clip, state);
    }
    QSizeF size = baseSize * motionScale;
    size.setWidth(size.width() * widthScale);
    size *= edge.zoom;
    if (size.width() <= 0.0 || size.height() <= 0.0)
        return false;

    const QPointF center(W / 2.0 + clip.param("motion", "x", time, 0), H / 2.0 + clip.param("motion", "y", time, 0));
    constexpr double kEps = 1e-3;
    const double left = center.x() - size.width() / 2.0;
    const double right = center.x() + size.width() / 2.0;
    const double top = center.y() - size.height() / 2.0;
    const double bottom = center.y() + size.height() / 2.0;
    return left <= kEps && top <= kEps && right >= W - kEps && bottom >= H - kEps;
}

} // namespace

void Compositor::build(const SequenceSet &set, int sequenceId, qint64 frame, double scale, int depth, FrameLayers *out,
                       int onlyTrack, bool matteSource)
{
    const TimelineState *state = set.find(sequenceId);
    if (!state || depth > 6)
        return;
    // Sequence Style: an adjustment clip on a track of its own over all the
    // others (TimelineState::styled()); not on a track drawn as a matte.
    if (onlyTrack < 0 && !matteSource && state->hasStyle()) {
        if (m_styled.sequenceId != sequenceId || !m_styled.original.sequences.isSharedWith(set.sequences) || m_styled.original.root != set.root) {
            m_styled.sequenceId = sequenceId;
            m_styled.original = set;
            m_styled.styled = set;
            m_styled.styled.sequences[sequenceId] = state->styled();
        }
        // A copy of the cached set (shared, no detach) so a nested build
        // that refreshes the cache can't pull it from under this one.
        const SequenceSet styled = m_styled.styled;
        build(styled, sequenceId, frame, scale, depth, out, onlyTrack, matteSource);
        return;
    }
    out->width = state->width;
    out->height = state->height;
    out->frame = frame;
    const double W = state->width, H = state->height;

    // Track Matte Key: "Video N" counted from the bottom, -1 when there's none.
    auto matteTrackOf = [&](const Clip &clip, double time) {
        const Effect *key = clip.effect("trackMatte");
        const int number = key && key->enabled ? int(key->param("matte", time)) : 0;
        for (int i = 0, seen = 0; number > 0 && i < state->tracks.size(); ++i)
            if (state->tracks[i].video && ++seen == number)
                return i == clip.track ? -1 : i;
        return -1;
    };
    // A track serving as a matte at this frame doesn't show itself, as in
    // Premiere since 2022.
    // Hold a shared snapshot: nested builds can insert or evict plans.
    const VideoPlan plan = videoPlan(*state, sequenceId);
    auto firstPossible = [frame](const auto &row) {
        return std::upper_bound(row.cbegin(), row.cend(), frame,
                                [](qint64 f, const auto &entry) { return f < entry.latestEnd; });
    };
    QSet<int> matteTracks;
    if (onlyTrack < 0) {
        for (const auto &row : plan.rows) {
            for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
                const Clip &clip = state->clips[it->index];
                if (clip.enabled && it->from <= frame && frame < it->to)
                    if (const int matte = matteTrackOf(clip, clip.sourceAt(frame)); matte >= 0)
                        matteTracks.insert(matte);
            }
        }
    }

    // Top-down conservative opaque occlusion pre-scan: skip decoding and
    // shading lower tracks that are completely covered by an upper opaque
    // full-frame clip with no transition and no Track Matte dependency from
    // tracks above.
    int startTrack = 0;
    if (onlyTrack < 0 && !matteSource && m_onlyClip < 0 && !m_options.layoutOnly) {
        QSet<int> aboveMatteTargets;
        for (int track = int(state->tracks.size()) - 1; track >= 0; --track) {
            const Track &t = state->tracks[track];
            if (!t.video || t.hidden)
                continue;
            const auto &row = plan.rows[track];
            bool rowHasTransition = false;
            for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
                const Clip &stored = state->clips[it->index];
                if (stored.enabled && (stored.transIn > 0 || stored.transOut > 0)) {
                    rowHasTransition = true;
                    break;
                }
            }
            const bool lowerMatteNeeded = std::any_of(aboveMatteTargets.cbegin(), aboveMatteTargets.cend(),
                                                      [track](int m) { return m <= track; });
            if (!matteTracks.contains(track) && !rowHasTransition && !lowerMatteNeeded) {
                bool covers = false;
                for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
                    const Clip &stored = state->clips[it->index];
                    if (stored.enabled && it->from <= frame && frame < it->to
                        && clipFullyCoversOpaque(*state, stored, frame, m_options, &Compositor::posterizeTime)) {
                        covers = true;
                        break;
                    }
                }
                if (covers) {
                    startTrack = track;
                    break;
                }
            }
            for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
                const Clip &stored = state->clips[it->index];
                if (stored.enabled && it->from <= frame && frame < it->to) {
                    if (const int matte = matteTrackOf(stored, stored.sourceAt(double(frame))); matte >= 0)
                        aboveMatteTargets.insert(matte);
                }
            }
        }
    }

    for (int track = startTrack; track < state->tracks.size(); ++track) {
        const Track &t = state->tracks[track];
        if (!t.video || (t.hidden && !(matteSource && track == onlyTrack)) || (onlyTrack >= 0 && track != onlyTrack)
            || matteTracks.contains(track))
            continue;
        // Where each clip's layers start, for transitions::pairLayers().
        QVector<QPair<int, int>> starts;
        const auto &row = plan.rows[track];
        bool hasTransition = false;
        for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
            const Clip &stored = state->clips[it->index];
            if (stored.enabled && (stored.transIn > 0 || stored.transOut > 0)) {
                hasTransition = true;
                break;
            }
        }
        for (auto it = firstPossible(row); it != row.cend() && it->earliestStart <= frame; ++it) {
            const int index = it->index;
            const Clip &stored = state->clips[index];
            // Off this frame: no copies of master or group effects (the
            // span doesn't depend on effects).
            if (!stored.enabled || frame < it->from || frame >= it->to
                || (m_onlyClip >= 0 && sequenceId == set.root && depth == 0 && stored.id != m_onlyClip)) {
                starts.append({index, int(out->layers.size())});
                continue;
            }
            Clip masterScratch, colorScratch;
            const Clip &mastered = state->withMasterEffects(state->clips[index], masterScratch);
            // Keyframed colors (Effect::resolveColors): this frame's color in
            // each animated string, so every effect reads it as it reads a
            // fixed one. Only a clip that has some is copied.
            const Clip &clip = [&]() -> const Clip & {
                if (!std::any_of(mastered.effects.cbegin(), mastered.effects.cend(), [](const Effect &e) { return e.hasColorKeys(); }))
                    return mastered;
                colorScratch = mastered;
                const double at = colorScratch.sourceAt(double(frame));
                for (Effect &e : colorScratch.effects)
                    e.resolveColors(at);
                return colorScratch;
            }();
            // Expressions on this clip see it as thisLayer (expressions.cpp).
            expressions::Scope expressionScope(state, &clip);
            starts.append({index, int(out->layers.size())});
            // (enabled and in its span: checked above on the stored clip,
            // which master effects and resolved colors don't change)
            EdgeState edge = edgeState(*state, clip, frame, false);
            // Morph Cut: the motion-compensated in-betweens, once rendered,
            // replace both held pictures; until then they cross-fade.
            QString morphPath, morphWaiting;
            if (edge.morph >= 0) {
                MediaJob job;
                if (!forcedOffline(clip.path) && morphCutJob(*state, clip, &job)) {
                    if (outputReady(job.output)) {
                        morphPath = job.output;
                        edge.opacity = 1;
                        edge.zoom = 1;
                    } else if (m_options.backgroundJobs) {
                        MediaJobs::instance()->request(job);
                        morphWaiting = job.output;
                    }
                }
            }
            const double shownFrame = posterizeTime(*state, clip, double(frame));
            double time = clip.sourceAt(edge.hold >= 0 ? edge.hold : shownFrame);
            if (clip.sourceUs >= 0)
                time = qBound(0.0, time, double(state->sourceFrames(clip) - 1));
            // Frame Hold: the picture stays on one source frame; with Hold
            // Filters the effects stop there too.
            double pictureTime = time;
            if (clip.holdAt >= 0) {
                pictureTime = clip.sourceUs >= 0 ? qBound(0.0, clip.holdAt, double(state->sourceFrames(clip) - 1)) : clip.holdAt;
                if (clip.holdFilters)
                    time = pictureTime;
            }
            // A graphic's Responsive Design - Time keeps its intro and outro
            // timed from their own ends of the clip, its fades included.
            if (clip.kind == "title" && clip.holdAt < 0 && !clip.reverse && edge.hold < 0
                && (clip.item.contains("introFrames") || clip.item.contains("outroFrames")))
                time = clip.item.value("responsiveIn", clip.in).toDouble() + clip.responsiveFrames(shownFrame - clip.start) * clip.speed;
            const double opacity = clip.param("opacity", "opacity", time, 100) / 100.0 * edge.opacity;

            Layer layer;
            layer.opacity = qBound(0.0, opacity, 1.0);
            layer.blend = int(clip.param("opacity", "blend", time, 0));
            const double motionScale = clip.param("motion", "scale", time, 100) / 100.0;
            // Without Uniform Scale, Scale sets the height and Scale Width
            // the width.
            const double widthScale = clip.param("motion", "uniform", time, 1) >= 0.5
                                      ? 1.0 : clip.param("motion", "scaleWidth", time, 100) / 100.0 / qMax(1e-6, motionScale);
            layer.rotation = clip.param("motion", "rotation", time, 0);
            layer.center = QPointF(W / 2 + clip.param("motion", "x", time, 0), H / 2 + clip.param("motion", "y", time, 0));
            layer.anchor = QPointF(clip.param("motion", "anchorX", time, 0), clip.param("motion", "anchorY", time, 0));

            bool ok = true;
            bool clearLayer = false; // Transparent Video given a picture for its effects
            // A graphic's own cache entry, for Auto Align's box.
            TitleCache *graphic = nullptr;
            QString stabilizing, blurring, mediaPath = clip.path;
            bool blurred = false;
            double flowFactor = 0;
            // Shutter Emulation: the decoder and time of the picture shown, for
            // the frames after it inside the shutter.
            VideoDecoder *shownDecoder = nullptr;
            double shownUs = -1;
            // Clip > Adjustment Layer on a synthetic item makes it one.
            const bool adjusts = clip.kind == "adjustment"
                                 || (clip.kind != "media" && clip.kind != "sequence" && clip.item.value("adjustmentLayer").toBool());
            if (adjusts) {
                // An adjustment layer re-renders everything below it with
                // its own effects on top, at its opacity.
                auto below = std::make_shared<FrameLayers>();
                // Clear, not black: the copy of what's below is drawn over the
                // frame, and an alpha export keeps its transparency.
                below->transparent = true;
                below->layers = out->layers;
                below->width = state->width;
                below->height = state->height;
                layer.kind = Layer::Nested;
                layer.nested = below;
                layer.size = QSizeF(W, H) * motionScale;
            } else if (clip.kind == "transparent") {
                // Transparent Video: nothing to draw, unless an effect on it
                // can make pixels (Particles, a gradient, a stylize pass):
                // those get a clear picture to work on.
                const bool makes = std::any_of(clip.effects.cbegin(), clip.effects.cend(), [](const Effect &e) {
                    return e.enabled && (layerfx::handles(e.type) || stylize::handles(e.type));
                });
                if (!makes)
                    continue;
                clearLayer = true;
                layer.kind = Layer::Image;
                const QSizeF item = itemSize(clip, *state);
                layer.image = clearPicture((item * scale).toSize().expandedTo(QSize(1, 1)));
                layer.size = item * motionScale;
            } else if (clip.kind == "matte" || clip.kind == "black") {
                layer.kind = Layer::Solid;
                layer.solid = clip.kind == "black" ? QColor(Qt::black) : QColor(clip.effect("matte") ? clip.effect("matte")->strings.value("color").toString() : "#3a6ea5");
                layer.size = itemSize(clip, *state) * motionScale;
            } else if (clip.kind == "bars" || clip.kind == "hdBars") {
                layer.kind = Layer::Image;
                const QSizeF item = itemSize(clip, *state);
                layer.image = clip.kind == "hdBars" ? hdBarsImage((item * scale).toSize()) : barsImage((item * scale).toSize());
                layer.size = item * motionScale;
            } else if (clip.kind == "leader") {
                layer.kind = Layer::Image;
                const QSizeF item = itemSize(clip, *state);
                layer.image = leaderImage((item * scale).toSize(), (clip.in + frame - clip.start) / state->fps(), state->fps(),
                                          (clip.in + clip.duration) / state->fps(), LeaderStyle::from(clip.item));
                layer.size = item * motionScale;
            } else if (clip.kind == "title") {
                // A graphic: every layer drawn into one frame-sized image,
                // re-rendered only when a layer or its keyframed values change.
                const qint64 key = decoderKey(sequenceId, clip.id);
                // Keyframed layers and video clip layers depend on time; still ones don't.
                // Collect throttled image file stamps in the same pass.
                bool timed = false;
                QVarLengthArray<FileStamp, 4> imageStamps;
                for (const Effect &e : clip.effects) {
                    if (!isGraphicLayerEffect(e))
                        continue;
                    if (e.type == QLatin1String("image")) {
                        if (const QString file = e.strings.value(QStringLiteral("path")).toString(); !file.isEmpty()) {
                            imageStamps.append(cachedFileStamp(file));
                            if (!timed && isVideoLayerFile(file))
                                timed = true;
                        }
                    }
                    if (!timed) {
                        for (const Param &p : e.params)
                            if (p.animated()) {
                                timed = true;
                                break;
                            }
                        // Wiggle Paths drifts with no keys at all.
                        if (!timed && shapelayer::movesOverTime(e))
                            timed = true;
                        // Wiggle, loop and expressions live in the strings
                        // ("@wiggle.<param>", "@expr.<param>"...) with no keys,
                        // and change every frame.
                        for (auto it = e.strings.cbegin(); !timed && it != e.strings.cend(); ++it)
                            timed = it.key().startsWith(u'@') && !it.value().toString().isEmpty();
                    }
                }
                // Image layers' files (edited on disk), Preferences > Graphics,
                // frame size (pinned layers) and fps all affect the picture.
                const int graphicsGen = effects::graphicsGeneration();
                const QSize frameSize(state->width, state->height);
                const double fps = state->fps();
                auto cached = m_titles.find(key);
                // Fast metadata check first: an animated graphic advancing to
                // a new `time` misses immediately without comparing layers or
                // serializing JSON. When paused on the same frame with detached
                // `clip.effects` (e.g. Motion/Opacity drag), compare only layer
                // effects directly so the graphic cache still hits.
                const bool sameMeta = cached != m_titles.end()
                                      && cached->second.timed == timed
                                      && (!timed || cached->second.time == time)
                                      && cached->second.scale == scale
                                      && cached->second.fps == fps
                                      && cached->second.frameSize == frameSize
                                      && cached->second.graphicsGen == graphicsGen
                                      && cached->second.imageStamps == imageStamps;
                if (sameMeta && (cached->second.effects.isSharedWith(clip.effects)
                                 || sameGraphicLayers(cached->second.effects, clip.effects))) {
                    layer.image = cached->second.image;
                    if (!cached->second.effects.isSharedWith(clip.effects))
                        cached->second.effects = clip.effects;
                    graphic = &cached->second;
                } else {
                    g_graphicRenderCount.fetch_add(1, std::memory_order_relaxed);
                    layer.image = renderGraphic(clip.effects, time, scale, frameSize, fps);
                    TitleCache &entry = m_titles[key];
                    entry.image = layer.image;
                    entry.size = QSizeF(W, H);
                    entry.box = {};
                    entry.boxed = false;
                    entry.effects = clip.effects;
                    entry.scale = scale;
                    entry.time = timed ? time : 0.0;
                    entry.fps = fps;
                    entry.frameSize = frameSize;
                    entry.graphicsGen = graphicsGen;
                    entry.timed = timed;
                    entry.imageStamps = imageStamps;
                    graphic = &entry;
                }
                graphic->used = m_tick;
                layer.kind = Layer::Image;
                layer.size = QSizeF(W, H) * motionScale;
                layer.center += rollOffset(clip, frame - clip.start, time, QSizeF(W, H)) * motionScale;
            } else if (clip.kind == "sequence") {
                const TimelineState *inner = set.find(clip.sequenceId);
                if (!inner || clip.sequenceId == sequenceId) {
                    ok = false;
                } else {
                    auto nested = std::make_shared<FrameLayers>();
                    // Empty parts of a nest show what's under it (a nested
                    // lower third over the shot), as the frame's own
                    // background is added once, at the top.
                    nested->transparent = true;
                    const qint64 innerFrame = inner->usToFrames(state->framesToUs(qint64(std::floor(pictureTime))));
                    // A multicam source shows only the clip's angle: its Nth video track.
                    int onlyTrack = -1;
                    if (inner->multicam && clip.angle >= 0) { // Clip > Multi-Camera > Enable off shows every track
                        int seen = 0;
                        for (int t = 0; t < inner->tracks.size(); ++t)
                            if (inner->tracks[t].video && seen++ == clip.angle)
                                onlyTrack = t;
                        if (onlyTrack < 0)
                            onlyTrack = 0;
                    }
                    build(set, clip.sequenceId, innerFrame, scale, depth + 1, nested.get(), onlyTrack);
                    layer.kind = Layer::Nested;
                    layer.nested = nested;
                    const double fit = qMin(W / inner->width, H / inner->height);
                    layer.size = QSizeF(inner->width, inner->height) * fit * motionScale;
                }
            } else {
                // Warp Stabilizer and Optical Flow renders stand in for the
                // media once they're in the cache.
                QVector<MediaJob> missing;
                const MediaSource resolved = mediaSource(*state, clip, m_options.backgroundJobs ? &missing : nullptr);
                for (const MediaJob &job : missing)
                    MediaJobs::instance()->request(job);
                stabilizing = resolved.stabilizing;
                blurring = resolved.blurring;
                blurred = resolved.blurred;
                QString path = resolved.path;
                mediaPath = path;
                flowFactor = resolved.flowFactor;
                // The display size I know from probing (after pixel aspect and
                // rotation) wins over the decoded picture's, so interpreted
                // pixel aspect and proxies both fit like the original.
                QSize native = MediaInfo::knownDisplaySize(clip.path);
                if (QSize edited; path != clip.path && !imageedit::renderedFor(clip.path, &edited).isEmpty())
                    native = edited;
                if (m_options.useProxies && path == clip.path) {
                    if (const QString proxy = existingProxy(clip.path); !proxy.isEmpty())
                        path = proxy;
                }
                const bool placeOnly = m_options.layoutOnly && native.isValid() && morphPath.isEmpty() && flowFactor <= 0;
                VideoDecoder *decoder = forcedOffline(clip.path) || placeOnly ? nullptr : video(decoderKey(sequenceId, clip.id), path);
                double us = pictureTime * 1e6 * state->fpsDen / state->fpsNum * MediaInfo::interpretation(clip.path);
                if (!morphPath.isEmpty()) {
                    // Its k-th of N + 1 pictures sits at k / N seconds and
                    // fills the frame.
                    const int steps = int(qMax<qint64>(1, qMin(clip.transIn, clip.duration)));
                    decoder = video(decoderKey(sequenceId, clip.id) | (qint64(1) << 60), morphPath);
                    us = (std::round(qBound(0.0, edge.morph, 1.0) * steps) + 0.25) * 1e6 / steps;
                    native = QSize(state->width, state->height);
                    flowFactor = 0;
                    mediaPath = morphPath;
                }
                // An Optical Flow file runs at the sequence rate with the speed
                // change baked in; aim half a frame late so the nearest of its
                // frames is the one shown.
                if (flowFactor > 0)
                    us = us / flowFactor + 0.5e6 * state->fpsDen / state->fpsNum;
                const VideoFramePtr picture = decoder && decoder->isOpen() ? (decoder->setDraft(m_options.draft), decoder->setPreferSoftware(m_options.paused), decoder->frame(std::llround(us))) : nullptr;
                if (picture && flowFactor <= 0 && morphPath.isEmpty()) {
                    shownDecoder = decoder;
                    shownUs = us;
                }
                if (placeOnly) {
                    // Sized as the decoded frame would be (below), no pixels.
                    layer.kind = Layer::Image;
                    const bool fitClip = clip.fit < 0 ? m_options.fitToFrame : clip.fit == 1;
                    const double fit = fitClip ? qMin(W / native.width(), H / native.height()) : 1.0;
                    layer.size = QSizeF(native) * fit * motionScale;
                } else if (!picture) {
                    layer.kind = Layer::Image;
                    layer.size = QSizeF(W, H) * motionScale;
                    layer.image = offlineImage(clip.path, (layer.size * scale).toSize());
                } else {
                    layer.kind = Layer::Frame;
                    layer.frame = picture;
                    layer.toneMap = toneMapFor(*state);
                    if (!clip.colorClip.isEmpty()) {
                        // Color Management > Sequence Clip overrides.
                        const QVariantMap &cc = clip.colorClip;
                        layer.toneMap.gamutCompress = cc.value("gamutCompress", layer.toneMap.gamutCompress).toBool();
                        layer.toneMap.gain *= float(std::exp2(cc.value("exposure", 0.0).toDouble()));
                        layer.toneMap.highlightSat = float(cc.value("highlightSat", layer.toneMap.highlightSat).toDouble());
                        layer.toneMap.knee = float(cc.value("knee", layer.toneMap.knee).toDouble());
                    }
                    const QSizeF size = native.isValid() ? QSizeF(native) : QSizeF(picture->display);
                    const bool fitClip = clip.fit < 0 ? m_options.fitToFrame : clip.fit == 1;
                    const double fit = fitClip ? qMin(W / size.width(), H / size.height()) : 1.0;
                    layer.size = size * fit * motionScale;
                }
            }
            if (!ok)
                continue;
            if (clip.kind == "media" && clip.holdAt < 0 && !m_options.layoutOnly)
                echo(*state, sequenceId, clip, mediaPath, shownFrame, &layer);
            layer.size.setWidth(layer.size.width() * widthScale);

            if (clip.fieldMode > 0 && layer.kind == Layer::Frame) {
                // Field Options: which field leads comes from the file (upper
                // when it doesn't say), swapped by Reverse Field Dominance.
                const bool lower = (MediaInfo::knownFieldOrder(clip.path) == "lower") != clip.reverseFields;
                layer.source.fields = clip.fieldMode == 2 ? 3 : lower ? 2 : 1;
            }
            // Appends an effect's pass over the layer, with `masked`'s mask;
            // points and sizes are in the clip's frame before Motion's
            // scale. Returns where its passes start.
            QString fxNotice; // an effect still analyzing, or missing its model
            const auto addLayerPass = [&](const Effect &effect, const Effect &masked) {
                layerfx::Context context;
                context.time = time;
                context.seconds = (frame - clip.start) / state->fps();
                context.frame = QSizeF(layer.size.width() / qMax(1e-6, motionScale * widthScale),
                                       layer.size.height() / qMax(1e-6, motionScale));
                context.scale = scale;
                context.motionScale = motionScale;
                context.clip = &clip;
                context.fps = state->fps();
                context.background = m_options.backgroundJobs;
                context.layer = &layer;
                context.notice = &fxNotice;
                const int before = layer.fx.size();
                layerfx::add(layer.fx, effect, context);
                if (effects::hasMask(masked, time)) {
                    layerfx::Pass::Mask mask;
                    layerfx::readMask(masked, time, layer.size, &mask);
                    for (int i = before; i < layer.fx.size(); ++i)
                        layer.fx[i].mask = mask;
                }
                return before;
            };
            // The layer's blur runs where the first blur stands among its
            // passes (later blurs add to it).
            const auto blurHere = [&] {
                if (layer.blur <= 0)
                    layer.blurAfter = int(layer.fx.size());
            };
            QVector<const Effect *> colorStack; // baked into one table after the loop
            std::deque<Effect> measured;        // the auto corrections' curves (fx_auto.cpp)
            std::deque<Effect> sectioned;       // Lumetri with its turned-off sections neutral
            // Color Mode Adjustments with masks of their own (colorMask
            // effects after them) grade as layer passes, each kept to its
            // masks; every Adjustment after the first of those does too, so
            // they stay in order.
            QVector<bool> adjustPass(clip.effects.size(), false);
            for (int i = 0, routed = 0; i < clip.effects.size(); ++i)
                if ((clip.effects[i].type == "colorMode" || clip.effects[i].type == "colorStyle") && clip.effects[i].enabled) {
                    if (!routed)
                        for (const int m : effects::adjustmentMasks(clip.effects, i))
                            routed |= clip.effects[m].enabled;
                    adjustPass[i] = routed;
                }
            for (const Effect &stored : clip.effects) {
                if (!stored.enabled || stored.type == "colorMask")
                    continue;
                if (const int at = int(&stored - clip.effects.constData()); adjustPass.value(at)) {
                    QVector<const Effect *> masks;
                    for (const int m : effects::adjustmentMasks(clip.effects, at))
                        masks.append(&clip.effects[m]);
                    layerfx::addColorAdjust(layer.fx, stored, masks, time, layer.size);
                    continue;
                }
                const Effect &effect = stored.type == "lumetri" ? sectioned.emplace_back(lumetri::withSections(stored)) : stored;
                ColorParams &c = layer.color;
                SourceParams &src = layer.source;
                if (lumetri::isColorEffect(effect.type)) {
                    colorStack.append(&effect);
                    c.active = true;
                }
                if (effect.type == "lumetri") {
                    c.active = true;
                    c.exposure += effect.param("exposure", time);
                    c.contrast += effect.param("contrast", time);
                    c.highlights += effect.param("highlights", time);
                    c.shadows += effect.param("shadows", time);
                    c.whites += effect.param("whites", time);
                    c.blacks += effect.param("blacks", time);
                    c.temperature += effect.param("temperature", time);
                    c.tint += effect.param("tint", time);
                    c.saturation = c.saturation * effect.param("saturation", time) / 100;
                    c.vibrance += effect.param("vibrance", time);
                    c.hdrWhite = float(effect.param("hdrWhite", time));
                    c.hdrSpecular += float(effect.param("hdrSpecular", time));
                    if (const double range = effect.param("hdrPeak", time); range < 9999.5)
                        c.hdrPeak = c.hdrPeak > 0 ? std::min(c.hdrPeak, float(range)) : float(range);
                    src.sharpen += effect.param("creativeSharpen", time) / 100;
                    if (const double amount = effect.param("vignetteAmount", time); amount != 0) {
                        c.vignette = float(amount / 3);
                        c.vignetteMid = float(effect.param("vignetteMidpoint", time) / 100);
                        c.vignetteFeather = float(effect.param("vignetteFeather", time) / 100);
                        c.vignetteRound = float(effect.param("vignetteRoundness", time) / 100);
                    }
                } else if (effect.type == "brightness") {
                    c.active = true;
                    c.brightness += effect.param("brightness", time) / 100;
                    c.contrast += effect.param("contrast", time);
                } else if (effect.type == "gamma") {
                    c.active = true;
                    c.gamma *= effect.param("gamma", time) / 10;
                } else if (effects::masksAsStyle(effect.type) && effects::hasMask(effect, time)) {
                    // A masked Sharpen, Unsharp Mask, Mosaic, Noise, Vignette,
                    // Directional Blur or Mirror runs as a pass of its own,
                    // so it changes the picture only inside its mask.
                    StyleOp op;
                    const QString &t = effect.type;
                    if (t == "sharpen") {
                        op.kind = StyleOp::Sharpen;
                        op.p[0] = float(effect.param("amount", time) / 100);
                    } else if (t == "unsharpMask") {
                        op.kind = StyleOp::Unsharp;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = float(effect.param("radius", time));
                        op.p[2] = float(effect.param("threshold", time) / 255);
                    } else if (t == "mosaic") {
                        op.kind = StyleOp::Mosaic;
                        op.p[0] = float(effect.param("horizontal", time));
                        op.p[1] = float(effect.param("vertical", time));
                    } else if (t == "noise") {
                        op.kind = StyleOp::Noise;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = effect.param("color", time) >= 0.5 ? 1 : 0;
                        op.p[2] = float(frame % 997);
                    } else if (t == "vignette") {
                        op.kind = StyleOp::Vignette;
                        op.p[0] = float(effect.param("amount", time) / 100);
                        op.p[1] = float(effect.param("midpoint", time) / 100);
                        op.p[2] = float(effect.param("feather", time) / 100);
                    } else if (t == "directionalBlur") {
                        op.kind = StyleOp::DirectionalBlur;
                        const double length = effect.param("length", time);
                        op.p[0] = float(length / qMax(1.0, layer.size.width()));
                        op.p[1] = float(length / qMax(1.0, layer.size.height()));
                        op.p[2] = float(qDegreesToRadians(effect.param("direction", time)));
                    } else {
                        op.kind = StyleOp::Mirror;
                        op.p[0] = float(0.5 + effect.param("x", time) / W);
                        op.p[1] = float(0.5 + effect.param("y", time) / H);
                        op.p[2] = float(qDegreesToRadians(effect.param("angle", time)));
                    }
                    layerfx::readMask(effect, time, layer.size, &op.mask);
                    layer.styles += op;
                } else if (effect.type == "vignette") {
                    c.active = true;
                    c.vignette = effect.param("amount", time) / 100;
                    c.vignetteMid = effect.param("midpoint", time) / 100;
                    c.vignetteFeather = effect.param("feather", time) / 100;
                } else if (effect.type == "bw") {
                    c.active = true;
                    c.bw = qMax(c.bw, float(effect.param("amount", time) / 100));
                } else if (effect.type == "invert") {
                    c.active = true;
                    c.invert = qMax(c.invert, float(effect.param("amount", time) / 100));
                } else if (effect.type == "tint") {
                    c.active = true;
                    c.tintAmount = float(effect.param("amount", time) / 100);
                    c.tintBlack = QColor(effect.strings.value("black").toString());
                    c.tintWhite = QColor(effect.strings.value("white").toString());
                } else if (effect.type == "sharpen") {
                    src.sharpen += effect.param("amount", time) / 100;
                } else if (effect.type == "colorMode" && effect.param("detailOn", time) >= 0.5) {
                    // Color Mode's Detail: Sharpness is the fine edges (a
                    // negative value softens them), Texture the mid-size
                    // detail through a wide unsharp mask, each with its
                    // Advanced Radius and Threshold.
                    const double sharpness = effect.param("sharpness", time);
                    const double sharpThreshold = effect.param("sharpThreshold", time);
                    if (sharpness != 0 && (sharpThreshold > 0 || std::abs(effect.param("sharpRadius", time) - 1) > 1e-6)
                        && src.unsharpAmount == 0 && sharpness > 0) {
                        src.unsharpAmount = float(sharpness * 1.5);
                        src.unsharpRadius = float(effect.param("sharpRadius", time));
                        src.unsharpThreshold = float(sharpThreshold * 0.25);
                    } else {
                        src.sharpen += float(sharpness > 0 ? sharpness * 0.6 : sharpness * 0.2);
                    }
                    if (const double texture = effect.param("texture", time); texture != 0 && src.unsharpAmount == 0) {
                        src.unsharpAmount = float(texture > 0 ? texture * 1.2 : texture * 0.8);
                        src.unsharpRadius = float(effect.param("textureRadius", time));
                        src.unsharpThreshold = float(effect.param("textureThreshold", time) * 0.25);
                    }
                } else if (effect.type == "colorStyle") {
                    const QStringList modules = effect.strings.value("modules").toString().split(',', Qt::SkipEmptyParts);
                    const auto on = [&](const char *m) { return modules.contains(QLatin1String(m)) && effect.param(QLatin1String(m) + "Mute", time) < 0.5; };
                    if (on("detail")) {
                        // Detail: Sharpness on the fine edges, Texture wider,
                        // both by Radius and Threshold.
                        const double sharpness = effect.param("dtSharpness", time), texture = effect.param("dtTexture", time);
                        const double radius = effect.param("dtRadius", time), threshold = effect.param("dtThreshold", time);
                        if (sharpness < 0)
                            src.sharpen += float(sharpness * 0.2);
                        else if (sharpness > 0 && src.unsharpAmount == 0) {
                            src.unsharpAmount = float(sharpness * 1.5);
                            src.unsharpRadius = float(radius);
                            src.unsharpThreshold = float(threshold * 0.25);
                        }
                        if (texture != 0 && src.unsharpAmount == 0) {
                            src.unsharpAmount = float(texture > 0 ? texture * 1.2 : texture * 0.8);
                            src.unsharpRadius = float(radius * 4);
                            src.unsharpThreshold = float(threshold * 0.25);
                        }
                    }
                    if (on("vig") && effect.param("vigAmount", time) != 0) {
                        c.active = true;
                        c.styleVig = float(effect.param("vigAmount", time));
                        c.styleVigX = float(effect.param("vigX", time) / 100);
                        c.styleVigY = float(effect.param("vigY", time) / 100);
                        c.styleVigAngle = float(qDegreesToRadians(effect.param("vigAngle", time)));
                        c.styleVigAspect = float(effect.param("vigAspect", time));
                        c.styleVigSize = float(effect.param("vigSize", time));
                        c.styleVigFeather = float(effect.param("vigFeather", time));
                        c.styleVigRound = float(effect.param("vigRoundness", time));
                        c.styleVigColor = float(effect.param("vigColor", time));
                        c.styleVigSoftness = float(effect.param("vigSoftness", time));
                        c.styleVigOpacity = float(effect.param("vigOpacity", time) / 100);
                    }
                } else if (effect.type == "mosaic") {
                    src.mosaicX = effect.param("horizontal", time);
                    src.mosaicY = effect.param("vertical", time);
                } else if (effect.type == "flipH") {
                    src.flipH = !src.flipH;
                } else if (effect.type == "flipV") {
                    src.flipV = !src.flipV;
                } else if (effect.type == "ultraKey") {
                    src.key = true;
                    src.keyColor = QColor(effect.strings.value("color", "#00b140").toString());
                    src.keyTolerance = effect.param("tolerance", time) / 100;
                    src.keySoftness = effect.param("softness", time) / 100;
                    src.keySpill = effect.param("spill", time) / 100;
                } else if (effect.type == "transform") {
                    // Turned about its Anchor Point: the center moves by the
                    // anchor less the anchor turned (as the monitor's box).
                    const double turn = qDegreesToRadians(effect.param("rotation", time));
                    const QPointF a(effect.param("anchorX", time), effect.param("anchorY", time));
                    const QPointF turned(std::cos(turn) * a.x() - std::sin(turn) * a.y(), std::sin(turn) * a.x() + std::cos(turn) * a.y());
                    layer.center += QPointF(effect.param("x", time), effect.param("y", time)) + a - turned;
                    layer.size *= effect.param("scale", time) / 100;
                    layer.rotation += effect.param("rotation", time);
                    layer.opacity *= effect.param("opacity", time) / 100;
                } else if (behaviors::handles(effect.type)) {
                    // Behaviors (behaviors.cpp): keyframe-free animation.
                    const behaviors::Change change = behaviors::evaluate(effect, (shownFrame - clip.start) / state->fps(),
                                                                         clip.duration / state->fps());
                    layer.center += change.offset;
                    layer.size *= change.scale;
                    layer.rotation += change.rotation;
                    layer.opacity *= change.opacity;
                } else if (typewriterfx::handles(effect.type)) {
                    // Typewriter: the picture's characters, found by alpha,
                    // shown one at a time.
                    if (layer.kind == Layer::Image && !layer.image.isNull())
                        layer.image = typewriterfx::reveal(layer.image, effect, time, (shownFrame - clip.start) / state->fps(),
                                                           clip.duration / state->fps());
                } else if (effect.type == "autoAlign") {
                    // Auto Align: the content's box (a graphic's layers, or
                    // the cropped picture), as it stands after the effects
                    // above, moved to a corner, an edge or the middle of
                    // the frame, the margins in. Turns are left out.
                    QRectF box;
                    if (graphic) {
                        if (!graphic->boxed) {
                            graphic->box = graphicBounds(clip.effects, time, QSizeF(W, H));
                            graphic->boxed = true;
                        }
                        const double k = layer.size.height() / qMax(1.0, H);
                        if (!graphic->box.isNull())
                            box = QRectF(layer.center + graphic->box.topLeft() * k, graphic->box.size() * k);
                    } else if (!layer.size.isEmpty()) {
                        box = QRectF(layer.center - QPointF(layer.size.width(), layer.size.height()) / 2, layer.size);
                        box.adjust(layer.crop.left() * layer.size.width(), layer.crop.top() * layer.size.height(),
                                   -layer.crop.right() * layer.size.width(), -layer.crop.bottom() * layer.size.height());
                    }
                    if (!box.isEmpty()) {
                        const int at = std::clamp(int(effect.param("position", time)), 0, 8), axis = int(effect.param("axis", time));
                        const double mx = W * effect.param("marginX", time) / 100, my = H * effect.param("marginY", time) / 100;
                        const double x = at % 3 == 0 ? mx : at % 3 == 2 ? W - mx - box.width() : (W - box.width()) / 2;
                        const double y = at / 3 == 0 ? my : at / 3 == 2 ? H - my - box.height() : (H - box.height()) / 2;
                        layer.center += QPointF(axis == 2 ? 0 : x - box.left(), axis == 1 ? 0 : y - box.top());
                    }
                } else if (effect.type == "crop") {
                    layer.crop = QMarginsF(effect.param("left", time) / 100, effect.param("top", time) / 100,
                                           effect.param("right", time) / 100, effect.param("bottom", time) / 100);
                } else if ((effect.type == "blur" || effect.type == "fastBlur") && effects::hasMask(effect, time)) {
                    // A masked blur runs as a lens-blur pass of its own, so it
                    // blurs only inside its mask: a disk as wide as the
                    // Gaussian's spread (sigma is a third of Blurriness).
                    Effect lens = effects::make("cameraBlur");
                    const double frameHeight = layer.size.height() / qMax(1e-6, motionScale);
                    lens.params["percent"] = Param{2 * effect.param("blurriness", time) / 3 / qMax(1.0, 0.05 * frameHeight) * 100, {}};
                    addLayerPass(lens, effect);
                } else if (effect.type == "blur") {
                    blurHere();
                    layer.blur += effect.param("blurriness", time);
                    // One way only: across, down or along an angle.
                    if (const int dimensions = int(effect.param("dimensions", time)); dimensions > 0)
                        layer.blurAngle = dimensions == 1 ? 0
                                          : dimensions == 2 ? 90
                                                            : std::fmod(std::fmod(effect.param("angle", time), 180.0) + 180.0, 180.0);
                } else if (effect.type == "directionalBlur") {
                    blurHere();
                    layer.blur += effect.param("length", time);
                    layer.blurAngle = std::fmod(effect.param("direction", time) + 360.0, 180.0);
                } else if (effect.type == "mirror") {
                    src.mirror = true;
                    src.mirrorX = float(0.5 + effect.param("x", time) / W);
                    src.mirrorY = float(0.5 + effect.param("y", time) / H);
                    src.mirrorAngle = float(qDegreesToRadians(effect.param("angle", time)));
                } else if (effect.type == "noise") {
                    src.noise = float(effect.param("amount", time) / 100);
                    src.noiseColor = effect.param("color", time) >= 0.5;
                    src.noiseSeed = float(frame % 997);
                } else if (stylize::handles(effect.type)) {
                    // Stylize, Transition and older effects: passes over the
                    // picture after its grade (fx_stylize.cpp). A few read
                    // another track's picture, built here like a track matte.
                    int mapTrack = 0;
                    QVector<StyleOp> ops = stylize::make(effect, time, frame, state->fps(),
                                                         layer.size / qMax(1e-6, motionScale), &mapTrack);
                    if (mapTrack > 0 && !ops.isEmpty()) {
                        for (int i = 0, seen = 0; i < state->tracks.size(); ++i)
                            if (state->tracks[i].video && ++seen == mapTrack && i != clip.track) {
                                auto map = std::make_shared<FrameLayers>();
                                map->transparent = true;
                                build(set, sequenceId, frame, scale, depth + 1, map.get(), i, true);
                                ops.first().map = map;
                            }
                        if (!ops.first().map) {
                            if (ops.first().kind == StyleOp::GradientWipe)
                                ops.first().p[3] = 0; // its own picture, then
                            else
                                ops.clear();
                        }
                    }
                    if (effects::hasMask(effect, time)) {
                        layerfx::Pass::Mask mask;
                        layerfx::readMask(effect, time, layer.size, &mask);
                        for (StyleOp &op : ops)
                            op.mask = mask;
                    }
                    layer.styles += ops;
                } else if (autofx::handles(effect.type)) {
                    // Auto Color, Contrast and Levels, Equalize and
                    // Shadow/Highlight read this picture, then grade it with
                    // curves in the color table.
                    Effect curves;
                    if (autofx::curves(effect, time, layer, &curves)) {
                        measured.push_back(curves);
                        colorStack.append(&measured.back());
                        c.active = true;
                    }
                } else if (effect.type == "paintBucket") {
                    // A flood fill of this picture (fx_auto.cpp), painted on
                    // as a stylize pass.
                    if (StyleOp fill; autofx::paintBucket(effect, time, layer, layer.size / qMax(1e-6, motionScale), &fill))
                        layer.styles.append(fill);
                } else if (effect.type == "autoReframe") {
                    // Fill the frame and follow the action (fx_reframe.cpp).
                    reframe::apply(effect, time, state->fps(), clip.kind == "media" ? mediaPath : QString(), QSizeF(W, H),
                                   m_options.backgroundJobs, &layer);
                } else if (effect.type == "fastBlur") {
                    // Fast Blur is Gaussian Blur with a choice of direction.
                    blurHere();
                    layer.blur += effect.param("blurriness", time);
                    if (const int dimensions = int(effect.param("dimensions", time)); dimensions > 0)
                        layer.blurAngle = dimensions == 1 ? 0 : 90;
                } else if (effect.type == "lensDistortion") {
                    src.lens = float(effect.param("curvature", time) / 100);
                } else if (effect.type == "unsharpMask") {
                    src.unsharpAmount = float(effect.param("amount", time) / 100);
                    src.unsharpRadius = float(effect.param("radius", time));
                    src.unsharpThreshold = float(effect.param("threshold", time) / 255);
                } else if (layerfx::handles(effect.type)) {
                    // Effects with a pass of their own over the layer.
                    const int before = addLayerPass(effect, effect);
                    if (const int number = layerfx::inputTrack(effect, time); number > 0 && layer.fx.size() > before)
                        for (int i = 0, seen = 0; i < state->tracks.size(); ++i)
                            if (state->tracks[i].video && ++seen == number) {
                                auto input = std::make_shared<FrameLayers>();
                                input->transparent = true;
                                build(set, sequenceId, frame, scale, depth + 1, input.get(), i, true);
                                layer.fx.last().input = input;
                                break;
                            }
                }
            }
            // Motion's Anti-flicker Filter: a slight vertical blur, as
            // Premiere softens thin lines that flicker on interlaced
            // displays; only where no other blur is on the layer.
            if (const double flicker = clip.param("motion", "antiFlicker", time, 0); flicker > 0 && layer.blur <= 0.5) {
                layer.blur = 0.6 + 1.4 * flicker;
                layer.blurAngle = 90;
            }
            // The numbers and the stack's table, with the input LUT folded in.
            const auto finishColor = [&](ColorParams c, const QVector<const Effect *> &stack) {
            if (auto lut = lumetri::bakeStack(stack, time))
                c.lut = lut;
            // Input LUT: Lumetri's Basic Correction one, or the source
            // clip's from Color Management. It runs first, so the numbers
            // the shader would apply ahead of the table go into it too.
            {
                QString inputLut;
                for (const Effect &effect : clip.effects)
                    if (effect.type == "lumetri" && effect.enabled && !effect.strings.value("inputLut").toString().isEmpty()
                        && effect.param("basicOn", time) >= 0.5) {
                        inputLut = effect.strings.value("inputLut").toString();
                        break;
                    }
                if (inputLut.isEmpty() && clip.kind == "media")
                    inputLut = colorpipe::inputLut(mediaPath);
                if (!inputLut.isEmpty()) {
                    const ColorParams numbers = c;
                    const QString key = QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14,%15,%16,%17,%18,%19")
                                            .arg(numbers.exposure).arg(numbers.contrast).arg(numbers.highlights).arg(numbers.shadows)
                                            .arg(numbers.whites).arg(numbers.blacks).arg(numbers.temperature).arg(numbers.tint)
                                            .arg(numbers.saturation).arg(numbers.vibrance).arg(numbers.bw).arg(numbers.invert)
                                            .arg(numbers.tintAmount).arg(numbers.tintBlack.name()).arg(numbers.tintWhite.name())
                                            .arg(numbers.brightness).arg(numbers.gamma).arg(numbers.active)
                                            // Color Space Aware Effects changes the exposure math.
                                            .arg(colorpipe::options().linearEffects.load() ? "linear" : "display");
                    auto combined = lumetri::bakeWithInput(inputLut, [numbers](float &r, float &g, float &b) {
                        if (numbers.active)
                            gradeColor(r, g, b, numbers);
                    }, key, numbers.lut);
                    if (combined && combined != numbers.lut) {
                        ColorParams neutral;
                        neutral.active = true;
                        neutral.vignette = numbers.vignette;
                        neutral.vignetteMid = numbers.vignetteMid;
                        neutral.vignetteFeather = numbers.vignetteFeather;
                        neutral.vignetteRound = numbers.vignetteRound;
                        neutral.lut = combined;
                        c = neutral;
                    }
                }
            }
            return c;
            };
            const ColorParams numbers = layer.color;
            layer.color = finishColor(numbers, colorStack);
            // HSL Secondary > Refine (Denoise, Blur) works on the key as a
            // picture: the grade without the secondary and the key alone,
            // so the layer can be mixed by a smoothed matte (refineKey()).
            layer.keyRefine = {};
            for (int i = 0; i < colorStack.size(); ++i) {
                const Effect &e = *colorStack[i];
                if (e.type != "lumetri" || e.param("hslOn", time) < 0.5)
                    continue;
                const float denoise = float(e.param("hslDenoise", time)), blurAmount = float(e.param("hslBlur", time));
                if (denoise <= 0 && blurAmount <= 0)
                    break;
                Effect &without = sectioned.emplace_back(e), &inside = sectioned.emplace_back(e), &keyOnly = sectioned.emplace_back(e);
                without.params["hslOn"] = Param{0, {}};
                inside.params["hslForceKey"] = Param{1, {}};
                inside.params["hslPreview"] = Param{0, {}};
                keyOnly.params["hslPreview"] = Param{3, {}};
                QVector<const Effect *> withoutStack = colorStack, insideStack = colorStack, keyStack = colorStack.mid(0, i + 1);
                withoutStack[i] = &without;
                insideStack[i] = &inside;
                keyStack[i] = &keyOnly;
                ColorParams keyNumbers = numbers;
                keyNumbers.vignette = 0;
                layer.keyRefine.active = true;
                layer.keyRefine.without = finishColor(numbers, withoutStack);
                layer.keyRefine.inside = finishColor(numbers, insideStack);
                layer.keyRefine.preview = int(std::lround(e.param("hslPreview", time)));
                layer.keyRefine.key = finishColor(keyNumbers, keyStack);
                layer.keyRefine.denoise = std::clamp(denoise / 100, 0.0f, 1.0f);
                layer.keyRefine.blur = std::clamp(blurAmount / 100, 0.0f, 1.0f);
                break;
            }
            // A masked Lumetri or color effect keeps the grade to its mask
            // (the first one masked: the stack is graded as one). Adjustments
            // drawn as passes keep to their own masks.
            for (const Effect &effect : clip.effects)
                if (effects::gradesColor(effect.type) && effect.enabled && effects::hasMask(effect, time)
                    && !adjustPass.value(int(&effect - clip.effects.constData()))) {
                    layerfx::readMask(effect, time, layer.size, &layer.colorMask);
                    break;
                }
            applyOpenFx(layer, clip, time, state->fps());
            if (layer.keyRefine.active)
                refineKey(layer);
            if (const Effect *op = clip.effect("opacity"); op && op->enabled && effects::hasMask(*op, time)) {
                layerfx::Pass::Mask mask;
                layerfx::readMask(*op, time, layer.size, &mask);
                layer.maskShape = mask.shape;
                layer.maskRect = mask.rect;
                layer.maskFeather = mask.feather;
                layer.maskExpansion = mask.expansion;
                layer.maskInvert = mask.invert;
                layer.maskOpacity = std::clamp(mask.opacity, 0.0, 1.0);
                layer.maskRotation = mask.rotation;
                layer.maskRoundness = mask.roundness;
                layer.maskPoints = mask.points;
                layer.maskHandles = mask.handles;
                layer.maskMore = std::move(mask.more);
            }
            // Roll Soften: a feathered box over the frame (not the moving
            // graphic), so the roll fades at the edges it crosses.
            if (const Effect *roll = clip.kind == "title" ? clip.effect("roll") : nullptr;
                roll && roll->enabled && layer.maskShape == 0 && roll->param("soften", time) > 0) {
                const QPointF off = rollOffset(clip, frame - clip.start, time, QSizeF(W, H));
                const bool vertical = int(roll->param("mode", 0)) == 0;
                const double span = vertical ? H : W;
                const double soft = std::clamp(roll->param("soften", time) / 100, 0.0, 0.5) * span;
                const QPointF center(0.5 - off.x() / W, 0.5 - off.y() / H);
                const QSizeF size = vertical ? QSizeF(4, (H - soft) / H) : QSizeF((W - soft) / W, 4);
                layer.maskShape = 2;
                layer.maskRect = QRectF(center.x() - size.width() / 2, center.y() - size.height() / 2, size.width(), size.height());
                layer.maskFeather = soft * layer.size.height() / H;
            }
            layer.size *= edge.zoom;
            if (const int matteTrack = matteTrackOf(clip, time); matteTrack >= 0) {
                const Effect *key = clip.effect("trackMatte");
                auto matte = std::make_shared<FrameLayers>();
                matte->transparent = true;
                build(set, sequenceId, frame, scale, depth + 1, matte.get(), matteTrack, true);
                layer.matte = matte;
                layer.matteLuma = key->param("composite", time) >= 0.5;
                layer.matteInvert = key->param("reverse", time) >= 0.5;
            }
            // Motion blur (motionblur.cpp): where the layer stands across the
            // shutter, so its shadow and the layer blur alike.
            parenting::apply(parenting::delta(*state, clip, shownFrame), &layer);
            // Transparent Video whose effects drew nothing stays cheap.
            if (clearLayer && layer.fx.isEmpty() && layer.styles.isEmpty())
                continue;
            // A color matte with a stylize or layer pass (Grain, Particles...)
            // needs pixels for the pass to work on.
            if (layer.kind == Layer::Solid && (!layer.styles.isEmpty() || !layer.fx.isEmpty())) {
                QImage fill((layer.size * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
                fill.fill(layer.solid);
                layer.kind = Layer::Image;
                layer.image = fill;
            }
            motionblur::apply(*state, clip, shownFrame, time, scale, m_options.motionBlurCap, &layer);
            // Screen recording effects (screenfx.cpp): the canvas and bubble
            // shape the layer here; the cursor, zoom and keystrokes follow below.
            const int screenFirst = int(out->layers.size());
            screenfx::beforeLayer(*state, clip, time, frame, QSizeF(W, H), scale, m_options.backgroundJobs, layer, &out->layers);
            // Motion Tile's Copies (Clone To Transform): the layer again,
            // each copy where Motion, Transform and the Behaviors had it
            // Copy Delay frames earlier than the one in front of it, moved
            // by the offset and fading, behind the layer.
            if (const Effect *tile = clip.effect("motionTile"); tile && tile->enabled && layer.opacity > 0.001) {
                const int copies = std::clamp(int(tile->param("copies", time)), 0, 16);
                const double delay = tile->param("copyDelay", time);
                const QPointF step(tile->param("copyX", time), tile->param("copyY", time));
                const double keep = 1 - std::clamp(tile->param("copyFade", time) / 100, 0.0, 1.0);
                if (copies > 0)
                    layer.samePicture = clip.id;
                for (int i = copies; i >= 1; --i) {
                    Layer copy = layer;
                    const Layer::Sample change = motionblur::poseChange(*state, clip, shownFrame, time, -i * delay);
                    copy.center += change.offset + step * i * motionScale;
                    copy.size = QSizeF(layer.size.width() * change.scaleX, layer.size.height() * change.scaleY);
                    copy.rotation += change.rotation;
                    copy.anchor += change.anchorOffset;
                    copy.opacity *= std::pow(keep, i);
                    copy.motionSamples.clear();
                    if (copy.opacity > 0.001 && !copy.size.isEmpty())
                        out->layers.append(copy);
                }
            }
            bool shadowOnly = false;
            if (const Effect *shadow = clip.effect("dropShadow"); shadow && shadow->enabled && layer.opacity > 0.001
                && layer.kind != Layer::Solid) {
                // Drop Shadow: the layer's shape in the shadow color, moved
                // along the direction (0 is up, clockwise) and softened, under
                // the layer. Distance and softness scale with Motion's Scale.
                Layer silhouette = layer;
                const double angle = qDegreesToRadians(shadow->param("direction", time));
                const double distance = shadow->param("distance", time) * motionScale;
                const double softness = shadow->param("softness", time) * motionScale;
                silhouette.silhouette = true;
                silhouette.silhouetteColor = QColor(shadow->strings.value("color", "#000000").toString());
                silhouette.opacity = layer.opacity * shadow->param("opacity", time) / 100;
                silhouette.center += QPointF(std::sin(angle), -std::cos(angle)) * distance;
                silhouette.blur = layer.blur + softness;
                silhouette.blurAngle = -1;
                silhouette.pad = silhouette.blur;
                silhouette.color = ColorParams();
                if (silhouette.opacity > 0.001)
                    out->layers.append(silhouette);
                shadowOnly = shadow->param("shadowOnly", time) >= 0.5;
            }
            shadowOnly = radialShadow(clip, time, motionScale, layer, QSizeF(W, H), &out->layers) || shadowOnly;
            if (layer.opacity > 0.001 && !shadowOnly) {
                // Full-frame opaque adjustment layers (including Sequence Style)
                // already encapsulate everything below in `layer.nested`; clear
                // `out->layers` so lower layers are not rendered twice (2^K).
                if (adjusts && adjustmentReplacesBelow(layer, clip, edge, W, H, hasTransition, shadowOnly, screenFirst, int(out->layers.size())))
                    out->layers.clear();
                out->layers.append(layer);
                // Frame Blending: a speed change lands between source
                // frames; lay the next one over at the fraction it's due.
                // Optical Flow blends too until its render is ready.
                // Shutter Emulation: source frames come faster than the
                // sequence's (120 fps in 24, or a speed-up); the ones the
                // shutter would have stayed open for are averaged, each laid
                // over at 1/k so all count the same, as a camera at that
                // shutter angle would have caught the motion.
                // A Pixel Motion Blur render has the shutter in it already.
                const int shutterFrames = clip.interpolation == 3 && clip.holdAt < 0 && shownDecoder && shownUs >= 0 && !blurred
                                              && layer.kind == Layer::Frame && layer.frame
                                              // Interpret Footage (120 played as 24) slows it: count by the rate it plays at.
                                              ? shutterSamples(MediaInfo::knownFps(clip.path) * MediaInfo::interpretation(clip.path),
                                                               state->fps(), std::abs(clip.speed), state->settings.shutterAngle)
                                              : 1;
                // The copies go "over" one another, so each one's opacity is
                // chosen to make every sample count a/n and the background
                // 1 - a (a layer at 50% stays 50%, not 62.5%).
                const qsizetype baseIndex = out->layers.size() - 1;
                if (shutterFrames > 1) {
                    const double step = 1e6 / MediaInfo::knownFps(clip.path) * (clip.reverse ? -1 : 1);
                    QVector<VideoFramePtr> pictures;
                    for (int k = 1; k < shutterFrames; ++k) {
                        const qint64 at = std::llround(shownUs + k * step);
                        if (at < 0)
                            break;
                        const VideoFramePtr picture = shownDecoder->frame(at);
                        if (!picture)
                            break;
                        pictures.append(picture);
                    }
                    const int n = int(pictures.size()) + 1;
                    const double a = layer.opacity, share = a / n;
                    auto alphaFor = [&](int i) { return share / qMax(1e-9, 1 - (n - 1 - i) * share); };
                    out->layers[baseIndex].opacity = alphaFor(0);
                    for (int i = 1; i < n; ++i) {
                        Layer sample = layer;
                        sample.frame = pictures[i - 1];
                        sample.opacity = alphaFor(i);
                        out->layers.append(sample);
                    }
                } else if (clip.interpolation >= 1 && clip.holdAt < 0 && flowFactor <= 0 && clip.kind == "media" && layer.kind == Layer::Frame
                    && layer.frame && std::abs(clip.speed - 1) > 1e-6) {
                    const double whole = std::floor(time), fraction = time - whole;
                    if (fraction > 0.02 && fraction < 0.98) {
                        VideoDecoder *second = video(decoderKey(sequenceId, clip.id) | (qint64(1) << 61), mediaPath);
                        // The picture shown is floor(time) either way (the decoder
                        // gives the last frame not after it); the source position
                        // lies `fraction` of the way to the frame after, whichever
                        // way the clip plays (reversed picked the shown frame itself).
                        const double next = whole + 1;
                        const qint64 us = std::llround(next * 1e6 * state->fpsDen / state->fpsNum * MediaInfo::interpretation(clip.path));
                        if (const VideoFramePtr picture = second->isOpen() ? (second->setDraft(m_options.draft), second->setPreferSoftware(m_options.paused), second->frame(us)) : nullptr) {
                            const double a = layer.opacity;
                            Layer blended = layer;
                            blended.frame = picture;
                            blended.opacity = a * fraction;
                            out->layers[baseIndex].opacity = a * (1 - fraction) / qMax(1e-9, 1 - a * fraction);
                            out->layers.append(blended);
                        }
                    }
                }
            }
            if (layer.opacity > 0.001)
                burnIns(*state, clip, shownFrame, time, scale, layer, &out->layers);
            screenfx::afterLayer(*state, clip, time, frame, QSizeF(W, H), scale, m_options.backgroundJobs, layer, screenFirst, &out->layers);
            if (!morphWaiting.isEmpty() && stabilizing.isEmpty()) {
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(QObject::tr("Analyzing in background"), (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (!fxNotice.isEmpty() && morphWaiting.isEmpty() && stabilizing.isEmpty() && m_options.backgroundJobs) {
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(fxNotice, (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (!blurring.isEmpty() && stabilizing.isEmpty() && m_options.backgroundJobs) {
                // The clip plays sharp until its blurred render is ready;
                // the Progress panel and Effect Controls show how far it is.
                const int step = MediaJobs::instance()->state(blurring);
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(step >= 1 ? QObject::tr("Pixel Motion Blur: rendering in background")
                                              : QObject::tr("Pixel Motion Blur: waiting to render"),
                                    (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (!stabilizing.isEmpty() && m_options.backgroundJobs) {
                // Premiere's banner over a clip Warp Stabilizer is still working on.
                const int step = MediaJobs::instance()->state(stabilizing);
                Layer note;
                note.kind = Layer::Image;
                note.image = banner(step >= 2 ? QObject::tr("Stabilizing (step 2 of 2)")
                                              : QObject::tr("Analyzing in background (step 1 of 2)"),
                                    (QSizeF(W, H) * scale).toSize());
                note.size = QSizeF(W, H);
                note.center = QPointF(W / 2, H / 2);
                out->layers.append(note);
            }
            if (edge.dip > 0.001) {
                Layer dip;
                dip.kind = Layer::Solid;
                dip.solid = edge.dipColor;
                dip.opacity = qBound(0.0, edge.dip, 1.0);
                dip.size = QSizeF(W, H);
                dip.center = QPointF(W / 2, H / 2);
                out->layers.append(dip);
            }
        }
        if (hasTransition)
            transitions::pairLayers(*state, double(frame), starts, out);
    }
}

// ---- Audio ------------------------------------------------------------------------

namespace {
// What a Time Remapping curve is, for caching what depends on it.
quint64 remapKey(const Param &speed)
{
    quint64 key = qHash(speed.value);
    for (const Keyframe &k : speed.keys)
        key = key * 1099511628211ull ^ qHash(k.time) ^ (qHash(k.value) << 1) ^ (quint64(k.interpolation) << 3);
    return key;
}
}

void Compositor::mixAudio(const TimelineState &state, qint64 startSample, int frames, float *out)
{
    SequenceSet set;
    set.root = 0;
    set.sequences.insert(0, state);
    mixAudio(set, startSample, frames, out);
}

int Compositor::mixChannels(const SequenceSettings &settings)
{
    if (settings.audioMix == QLatin1String("5.1"))
        return 6;
    if (settings.audioMix == QLatin1String("multichannel"))
        return std::clamp(settings.audioChannels, 2, 32);
    return 2;
}

void Compositor::mixAudio(const SequenceSet &set, qint64 startSample, int frames, float *out, QVector<float> *trackPeaks, int channels)
{
    const TimelineState *root = set.find(set.root);
    const int mixCh = root ? mixChannels(root->settings) : 2;
    if (const int rate = root ? root->sampleRate() : TimelineState::defaultSampleRate; rate != m_rate) {
        m_rate = rate;
        m_audio.clear();
        m_audioFx.clear();
        m_frozen.clear();
        m_lfeState.clear();
    }
    channels = std::clamp(channels, 1, 32);
    m_masterChannels = mixCh;
    m_masterPeaks.fill(0.0f);
    // Rendered audio previews play where they're current (Preferences >
    // Audio > Render audio when rendering video); they hold the stereo mix.
    if (mixCh == 2 && channels == 2 && m_options.usePreviews
        && AudioPreviews::instance()->read(set.root, startSample, frames, out, trackPeaks))
        return;
    ++m_tick;
    const auto notePeaks = [&](const float *mixed) {
        const int n = std::min(mixCh, int(m_masterPeaks.size()));
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < n; ++c)
                m_masterPeaks[size_t(c)] = std::max(m_masterPeaks[size_t(c)], std::abs(mixed[size_t(i) * mixCh + c]));
    };
    if (mixCh == channels) {
        mix(set, set.root, startSample, frames, out, trackPeaks, 0, mixCh);
        if (mixCh > 2)
            notePeaks(out);
    } else {
        std::vector<float> wide(size_t(frames) * mixCh);
        mix(set, set.root, startSample, frames, wide.data(), trackPeaks, 0, mixCh);
        notePeaks(wide.data());
        std::fill(out, out + size_t(frames) * channels, 0.0f);
        constexpr float k = 0.70710678f;
        for (int i = 0; i < frames; ++i) {
            const float *in = wide.data() + size_t(i) * mixCh;
            float l = in[0], r = mixCh > 1 ? in[1] : in[0];
            if (mixCh == 6) {
                // ITU-R BS.775 fold-down: center and surrounds at -3 dB, no LFE.
                l += k * (in[2] + in[4]);
                r += k * (in[2] + in[5]);
            } else {
                for (int c = 2; c < mixCh; ++c)
                    (c % 2 ? r : l) += k * in[c];
            }
            float *o = out + size_t(i) * channels;
            if (channels == 1) {
                o[0] = 0.5f * (l + r);
            } else if (mixCh == 2) {
                // A stereo mix asked for more channels: on the first two.
                o[0] = l;
                o[1] = r;
            } else if (channels == 2) {
                o[0] = l;
                o[1] = r;
            } else {
                for (int c = 0; c < std::min(channels, mixCh); ++c)
                    o[c] = in[c];
            }
        }
    }
    for (int i = 0; i < frames * channels; ++i)
        out[i] = std::clamp(out[i], -1.0f, 1.0f);
    trim(m_tick > 4 ? m_tick - 4 : 0);
}

void Compositor::readClipAudio(const SequenceSet &set, int sequenceId, const TimelineState &state, const Clip &clip,
                               double sourceSample, int frames, float *out, int depth)
{
    std::fill(out, out + size_t(frames) * 2, 0.0f);
    if (clip.kind == "sequence") {
        if (clip.sequenceId != sequenceId)
            mix(set, clip.sequenceId, std::llround(sourceSample), frames, out, nullptr, depth + 1);
        return;
    }
    if (clip.kind == "leader") {
        // Cue blips, a frame of 1 kHz each: the 2-pop two seconds before
        // the end, and as the leader's settings ask, one on its last frame
        // and one at the start of every counted second.
        const double rate = m_rate;
        const double frameSamples = rate * state.fpsDen / state.fpsNum;
        const double end = (clip.in + clip.duration) * frameSamples;
        const double pop = end - 2 * rate;
        QVector<double> blips;
        if (clip.item.value("cueBlipOn2", true).toBool())
            blips.append(pop);
        if (clip.item.value("cueBlipOnOut", false).toBool())
            blips.append(end - frameSamples);
        if (clip.item.value("cueBlipAllSeconds", false).toBool())
            for (int n = 3; n <= 8; ++n)
                if (pop - (n - 2) * rate >= 0)
                    blips.append(pop - (n - 2) * rate);
        for (int i = 0; i < frames; ++i) {
            const double at = sourceSample + i;
            for (const double start : std::as_const(blips))
                if (at >= start && at < start + frameSamples) {
                    const float v = float(0.5 * std::sin(2 * M_PI * 1000 * at / rate));
                    out[i * 2] = out[i * 2 + 1] = v;
                    break;
                }
        }
        return;
    }
    if (clip.kind == "clicks") {
        // Click Sounds: synthesized at the recording's presses (clicksound.h).
        clicksound::renderClip(clip, m_rate, sourceSample, frames, out);
        return;
    }
    if (clip.kind == "bars" || clip.kind == "hdBars") {
        // 1 kHz reference tone.
        for (int i = 0; i < frames; ++i) {
            const float v = float(std::sin(2 * M_PI * 1000 * (sourceSample + i) / m_rate));
            out[i * 2] = out[i * 2 + 1] = v;
        }
        return;
    }
    if (clip.kind != "media" || forcedOffline(clip.path))
        return;
    AudioDecoder *decoder = audio(decoderKey(sequenceId, clip.id), clip.path);
    // A clip broken out of multichannel media hears one source channel.
    if (clip.channels >= Clip::PairChannel)
        decoder->setPick(2 * (clip.channels - Clip::PairChannel), 2 * (clip.channels - Clip::PairChannel) + 1);
    else
        decoder->setPick(clip.channels >= Clip::PickChannel ? clip.channels - Clip::PickChannel : -1);
    decoder->setSurround(clip.channels == Clip::Surround51);
    if (decoder->isOpen())
    {
        // Interpreted footage plays its sound at the same new speed.
        const double ratio = MediaInfo::interpretation(clip.path);
        if (std::abs(ratio - 1) < 1e-6) {
            decoder->read(std::llround(sourceSample), frames, out);
        } else {
            // From the sample before the exact start, with the fraction
            // carried, so each block continues the last one seamlessly
            // (rounding the start made a phase jump every block).
            const double begin = double(sourceSample) * ratio;
            const qint64 base = qint64(std::floor(begin));
            const double offset = begin - double(base);
            const int need = int(std::ceil(frames * ratio + offset)) + 2;
            std::vector<float> raw(size_t(need) * 2);
            decoder->read(base, need, raw.data());
            for (int i = 0; i < frames; ++i) {
                const double at = offset + i * ratio;
                const int a = std::min(int(at), need - 1), b = std::min(a + 1, need - 1);
                const float f = float(at - a);
                out[i * 2] = raw[size_t(a) * 2] * (1 - f) + raw[size_t(b) * 2] * f;
                out[i * 2 + 1] = raw[size_t(a) * 2 + 1] * (1 - f) + raw[size_t(b) * 2 + 1] * f;
            }
        }
    }
    Q_UNUSED(state)
}

Compositor::MixPlan Compositor::mixPlan(const TimelineState &state, int sequenceId)
{
    MixPlan &plan = m_mixPlans[sequenceId];
    if (plan.rate == m_rate && plan.fpsNum == state.fpsNum && plan.fpsDen == state.fpsDen
        && plan.clips.isSharedWith(state.clips) && plan.tracks.isSharedWith(state.tracks))
        return plan;
    plan.clips = state.clips;
    plan.tracks = state.tracks;
    plan.rate = m_rate;
    plan.fpsNum = state.fpsNum;
    plan.fpsDen = state.fpsDen;
    plan.entries.clear();
    const double samplesPerFrame = double(m_rate) * state.fpsDen / state.fpsNum;
    for (int i = 0; i < state.clips.size(); ++i) {
        const Clip &clip = state.clips[i];
        if (!state.validTrack(clip.track) || state.tracks[clip.track].video)
            continue;
        const ClipSpan span = clipSpan(state, clip);
        qint64 from = toSamples(state, span.from), to = toSamples(state, span.to);
        if (clip.headSec >= 0 || clip.tailSec >= 0) {
            const auto [head, tail] = clip.audioEdges(state.fps());
            if (span.from == clip.start && head > double(clip.start))
                from = std::llround(head * samplesPerFrame);
            if (span.to == clip.end() && tail < double(clip.end()))
                to = std::llround(tail * samplesPerFrame);
        }
        const int latency = AudioFx::latency(clip.effects, clip.sourceAt(span.from), m_rate);
        const qint64 latestEnd = plan.entries.isEmpty() ? to : qMax(to, plan.entries.last().latestEnd);
        plan.entries.append({i, from, to, latency, latestEnd, from - latency});
    }
    for (int i = int(plan.entries.size()) - 2; i >= 0; --i) {
        auto &entry = plan.entries[i];
        entry.earliestStart = qMin(entry.earliestStart, plan.entries[i + 1].earliestStart);
    }
    if (m_mixPlans.size() > 32)
        m_mixPlans.removeIf([sequenceId](const auto &it) { return it.key() != sequenceId; });
    return m_mixPlans[sequenceId];
}

void Compositor::mix(const SequenceSet &set, int sequenceId, qint64 startSample, int frames, float *out,
                     QVector<float> *trackPeaks, int depth, int outChannels)
{
    // Asked for many times a chunk per clip: made once, not from text each time.
    static const QString kVolume = QStringLiteral("volume"),
                         kBypass = QStringLiteral("bypass"),
                         kMute = QStringLiteral("mute"),
                         kLevel = QStringLiteral("level"),
                         kGainKey = QStringLiteral("gain"),
                         kChannelGain = QStringLiteral("channelGain"),
                         kLeft = QStringLiteral("left"),
                         kRight = QStringLiteral("right"),
                         kPanner = QStringLiteral("panner"),
                         kPan = QStringLiteral("pan");
    const int outCh = std::clamp(outChannels, 2, 32);
    std::fill(out, out + size_t(frames) * outCh, 0.0f);
    const TimelineState *state = set.find(sequenceId);
    if (!state || frames <= 0 || depth > 6)
        return;
    if (trackPeaks)
        trackPeaks->fill(0.0f, state->tracks.size());

    bool anySolo = false;
    for (const Track &track : state->tracks)
        anySolo |= !track.video && track.solo;

    std::vector<float> source;
    std::vector<float> scratch(size_t(frames) * 2);
    std::vector<std::vector<float>> buses(state->tracks.size());
    // 5.1 and Adaptive tracks in a 5.1 or Multichannel mix: a bus as wide
    // as the mix, fed every source channel.
    std::vector<std::vector<float>> wide(state->tracks.size());
    const double samplesPerFrame = double(m_rate) * state->fpsDen / state->fpsNum;
    const QString &law = state->settings.panLaw;
    const int panLaw = law == QLatin1String("-3") ? 1 : law == QLatin1String("-4.5") ? 2 : law == QLatin1String("-6") ? 3 : 0;
    const qint64 endSample = startSample + frames;
    // Plugin delay compensation: a track whose inserts delay the sound by
    // L samples has its clips mixed L samples ahead, so what comes out of
    // the inserts lines up with the picture (stereo buses).
    std::vector<int> trackShift(state->tracks.size(), 0);
    if (outCh <= 2)
        for (int t = 0; t < int(state->tracks.size()); ++t)
            if (!state->tracks[t].video)
                trackShift[size_t(t)] = state->tracks[t].frozen.isEmpty() ? AudioFx::latency(state->tracks[t].effects, startSample / samplesPerFrame, m_rate) : 0;

    // Only clips whose sound can reach this chunk: past its end a reverb
    // rings 15 s at most, and its effects read at most a second beyond the
    // delay they had at its start (plus a track's compensation).
    const qint64 maxShift = trackShift.empty() ? 0 : *std::max_element(trackShift.begin(), trackShift.end());
    const MixPlan plan = mixPlan(*state, sequenceId);
    const qint64 earliest = startSample - qint64(15) * m_rate - maxShift;
    const qint64 latest = endSample + m_rate + maxShift;
    auto first = std::lower_bound(plan.entries.cbegin(), plan.entries.cend(), earliest,
                                  [](const auto &entry, qint64 sample) { return entry.latestEnd < sample; });
    for (; first != plan.entries.cend() && first->earliestStart <= latest; ++first) {
        const MixPlan::Entry &entry = *first;
        if (entry.to < earliest || entry.from - entry.latency > latest)
            continue;
        const Clip &stored = state->clips[entry.index];
        const Track &track = state->tracks[stored.track];
        if (track.video || track.muted || (anySolo && !track.solo) || !stored.enabled || !track.frozen.isEmpty())
            continue;
        Clip masterScratch;
        const Clip &clip = state->withMasterEffects(stored, masterScratch);
        const ClipSpan span = clipSpan(*state, clip);
        const qint64 spanFrom = entry.from, spanTo = entry.to;
        const bool wideClip = outCh > 2 && (track.kind == QLatin1String("5.1") || track.kind == QLatin1String("adaptive"))
                              && clip.kind == "media" && !forcedOffline(clip.path);
        // The clip's own effects' delay: its audio is read that far ahead,
        // and its effects start that early, so nothing at its head is lost.
        const int clipLatency = wideClip ? 0 : AudioFx::latency(clip.effects, clip.sourceAt(span.from), m_rate);
        const qint64 shift = wideClip ? 0 : trackShift[size_t(clip.track)];
        const qint64 windowStart = startSample + shift, windowEnd = endSample + shift;
        // Reverbs and delays among its effects ring on past its end (fed
        // silence), as when the sound was printed with its tail.
        const int clipTail = wideClip ? 0 : AudioFx::tail(clip.effects, clip.sourceAt(span.to), m_rate);
        const qint64 from = qMax(windowStart, spanFrom - clipLatency);
        const qint64 to = qMin(windowEnd, spanTo + clipTail);
        if (to <= from)
            continue;
        const int count = int(to - from);
        const qint64 readFrom = from + clipLatency; // where the input is, in sequence samples

        // Where the clip's audio starts, in source samples, and how fast it runs.
        const double firstFrame = readFrom / samplesPerFrame;
        const double sourceStart = clip.reverse ? (clip.in + (clip.end() - firstFrame) * clip.speed) * samplesPerFrame
                                                : clip.sourceAt(firstFrame) * samplesPerFrame;
        if (wideClip) {
            // Every channel of the media: 5.1 as L, R, C, LFE, Ls, Rs; an
            // Adaptive track's source channels in order, through its routes.
            const bool adaptive = track.kind == QLatin1String("adaptive");
            const int srcCh = adaptive ? std::clamp(track.routes.isEmpty() ? outCh : int(track.routes.size()), 1, 32) : 6;
            AudioDecoder *decoder = audio(decoderKey(sequenceId, clip.id) ^ (qint64(adaptive ? 0x5a : 0x51) << 48), clip.path, srcCh, adaptive);
            decoder->setSurround(clip.channels == Clip::Surround51);
            std::vector<float> multi(size_t(count) * srcCh);
            if (decoder->isOpen()) {
                if (std::abs(clip.speed - 1) < 1e-9 && !clip.reverse) {
                    decoder->read(std::llround(sourceStart), count, multi.data());
                } else {
                    const int need = int(std::ceil(count * clip.speed)) + 2;
                    std::vector<float> raw(size_t(need) * srcCh);
                    decoder->read(std::llround(clip.reverse ? sourceStart - need + 1 : sourceStart), need, raw.data());
                    for (int i = 0; i < count; ++i) {
                        const double position = clip.reverse ? (need - 1) - i * clip.speed : i * clip.speed;
                        const int a = qBound(0, int(position), need - 1), b = qMin(a + 1, need - 1);
                        const float f = float(position - a);
                        for (int c = 0; c < srcCh; ++c)
                            multi[size_t(i) * srcCh + c] = raw[size_t(a) * srcCh + c] * (1 - f) + raw[size_t(b) * srcCh + c] * f;
                    }
                }
            }
            // The clip's effects, on all its channels where they can.
            bool clipFx = false;
            for (const Effect &effect : clip.effects)
                clipFx |= effect.enabled && effect.type != "volume" && effect.type != "panner" && effect.type != "gain"
                          && effect.type != "channelGain";
            if (clipFx && srcCh >= 2) {
                FxEntry &entry = m_audioFx[decoderKey(sequenceId, clip.id) ^ (qint64(0x77) << 48)];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("c%1").arg(clip.id));
                }
                if (entry.nextSample != from)
                    entry.fx->reset();
                entry.fx->processWide(clip.effects, clip.sourceAt(from / samplesPerFrame), multi.data(), count, srcCh, m_rate);
                entry.nextSample = to;
            }
            std::vector<float> &bus = wide[clip.track];
            if (bus.empty())
                bus.assign(size_t(frames) * outCh, 0.0f);
            float *target = bus.data() + (from - startSample) * outCh;
            // Gain at a sample of the chunk; ramped between 64-sample
            // points so automation and fades never step (zipper).
            auto gainAt = [&](int at) {
                const double frame = (from + at) / samplesPerFrame;
                const double time = clip.sourceAt(frame);
                const bool bypass = clip.param(kVolume, kBypass, time, 0) >= 0.5;
                // Mute (the Clip Mixer's, keyframable): silence, eased over
                // the 64-sample ramp so it doesn't click.
                if (clip.param(kVolume, kMute, time, 0) >= 0.5)
                    return 0.0;
                double gain = (bypass ? 1.0 : dbToGain(clip.param(kVolume, kLevel, time, 0))) * edgeState(*state, clip, frame, true).opacity;
                for (const Effect &effect : clip.effects)
                    if (effect.enabled && effect.type == kGainKey)
                        gain *= dbToGain(effect.param(kGainKey, time));
                return gain;
            };
            double gainStart = gainAt(0);
            for (int i = 0; i < count; i += 64) {
                const int end = qMin(count, i + 64);
                const double gainEnd = gainAt(end);
                const double slope = (gainEnd - gainStart) / (end - i);
                for (int c = 0; c < srcCh; ++c) {
                    const int o = c < track.routes.size() ? track.routes[c] : c;
                    if (o < 0 || o >= outCh)
                        continue;
                    for (int j = i; j < end; ++j)
                        target[size_t(j) * outCh + o] += float(multi[size_t(j) * srcCh + c] * (gainStart + slope * (j - i)));
                }
                gainStart = gainEnd;
            }
            continue;
        }
        // Time Remapping is the picture's (as in Premiere); asked to keep
        // its pitch (Maintain Audio Pitch on the audio), linked audio follows
        // its picture's remap too, through the grains below.
        const Clip *remapped = nullptr;
        if (clip.maintainPitch && clip.link != 0 && !clip.reverse)
            for (const Clip &other : state->clips)
                if (other.link == clip.link && other.video && other.start == clip.start && other.remap()) {
                    remapped = &other;
                    break;
                }
        if (std::abs(clip.speed - 1) < 1e-9 && !clip.reverse && !remapped) {
            readClipAudio(set, sequenceId, *state, clip, sourceStart, count, scratch.data(), depth);
        } else if (clip.maintainPitch && !clip.reverse) {
            // Maintain Audio Pitch: overlap-add of Hann-windowed grains.
            // Grains sit on a fixed grid of the clip's own timeline samples,
            // each reading the source where the clip is at that moment, so
            // the sound keeps its pitch, and chunks join seamlessly because
            // every call agrees on the grid. The Rendered qualities line each
            // grain up with the sound running on from the grain before it
            // (the best cross-correlation within a search window), which
            // keeps phases together; Monophonic uses short grains for one
            // voice, Polyphonic long ones for music.
            const int quality = clip.stretchQuality;
            const int algorithm = clip.stretchAlgorithm();
            const bool percussive = algorithm == 2;
            const int kGrain = quality == 0 || percussive ? 2048 : algorithm == 1 ? 1024 : 4096;
            const int kHop = kGrain / 2;
            const int search = quality == 0 ? 0 : quality == 1 ? kGrain / 4 : kGrain / 2;
            const int stride = quality == 2 ? 1 : 2;
            const int compare = std::min(kHop, 1024); // samples correlated
            std::fill(scratch.begin(), scratch.begin() + size_t(count) * 2, 0.0f);
            const qint64 origin = toSamples(*state, clip.start);
            const qint64 relFrom = readFrom - origin, relTo = readFrom + count - origin;
            auto floorDiv = [](qint64 a, qint64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
            source.resize(size_t(kGrain) * 2);
            std::vector<float> window, reference;
            auto sourceAtGrain = [&](qint64 grainStart) {
                const double frame = clip.start + double(grainStart) / samplesPerFrame;
                if (remapped) // the picture's source frame, moved to the audio's own In
                    return (remapped->sourceAt(frame) - remapped->in + clip.in) * samplesPerFrame;
                return clip.sourceAt(frame) * samplesPerFrame;
            };
            // Grain j lines up with what grain j - 1 (as shifted) plays next:
            // a chain, restarted unshifted every kAnchor grains so a jump
            // into the clip works out only a few.
            constexpr qint64 kAnchor = 48;
            const quint64 stretchKey = qHash(QByteArray::number(clip.id) + ':' + QByteArray::number(clip.speed, 'g', 12) + ':'
                                             + QByteArray::number(clip.in) + ':' + QByteArray::number(clip.start) + ':'
                                             + QByteArray::number(quality * 4 + algorithm) + ':'
                                             + QByteArray::number(qHash(clip.path)) + ':'
                                             + QByteArray::number(remapped ? remapKey(*remapped->remap()) : 0));
            auto bestShift = [&](qint64 j, int previous) {
                const double next = sourceAtGrain((j - 1) * kHop) + previous + kHop;
                const double at = sourceAtGrain(j * kHop);
                reference.resize(size_t(compare) * 2);
                window.resize(size_t(compare + 2 * search) * 2);
                readClipAudio(set, sequenceId, *state, clip, next, compare, reference.data(), depth);
                readClipAudio(set, sequenceId, *state, clip, at - search, compare + 2 * search, window.data(), depth);
                // Both added to mono, in place; room after the window for the
                // last lot of shifts, whose extra ones don't count.
                for (int i = 0; i < compare; ++i)
                    reference[size_t(i)] = reference[size_t(i) * 2] + reference[size_t(i) * 2 + 1];
                const int length = compare + 2 * search;
                window.resize(size_t(std::max(length * 2, length + kShiftsAtOnce * stride)));
                for (int i = 0; i < length; ++i)
                    window[size_t(i)] = window[size_t(i) * 2] + window[size_t(i) * 2 + 1];
                std::fill(window.begin() + length, window.end(), 0.0f);
                double best = -1e30;
                int shift = 0;
                for (int d = 0; d <= 2 * search; d += stride * kShiftsAtOnce) {
                    double sum[kShiftsAtOnce], energy[kShiftsAtOnce];
                    matchShifts(window.data() + d, reference.data(), compare, stride, sum, energy);
                    for (int k = 0; k < kShiftsAtOnce && d + k * stride <= 2 * search; ++k) {
                        const double score = sum[k] / std::sqrt(energy[k]);
                        if (score > best) {
                            best = score;
                            shift = d + k * stride - search;
                        }
                    }
                }
                return shift;
            };
            auto shiftFor = [&](qint64 k) {
                if (search == 0 || k <= 0)
                    return 0;
                if (m_stretchShifts.size() > 200000)
                    m_stretchShifts.clear();
                const qint64 anchor = k - k % kAnchor;
                int shift = 0;
                for (qint64 j = anchor + 1; j <= k; ++j) {
                    const quint64 key = stretchKey ^ (quint64(j) * 0x9E3779B97F4A7C15ull);
                    const auto found = m_stretchShifts.constFind(key);
                    if (found != m_stretchShifts.constEnd()) {
                        shift = found.value();
                        continue;
                    }
                    shift = bestShift(j, shift);
                    m_stretchShifts.insert(key, shift);
                }
                return shift;
            };
            const qint64 firstGrain = floorDiv(relFrom - kGrain + 1, kHop), lastGrain = floorDiv(relTo - 1, kHop);
            // Percussive: each onset (a jump in short-term energy) plays once,
            // from the grain that holds it nearest its middle, at full level
            // for a moment; the other grains holding it drop it, so a slowed
            // drum hit doesn't flam. Regions are in clip samples (output).
            struct Region { qint64 from, to; qint64 grain; bool own; };
            std::vector<Region> regions;
            if (percussive) {
                constexpr int kBlock = 128, kBefore = 32, kAfter = 384;
                std::vector<float> grainAudio;
                std::vector<double> onsets; // source samples
                if (m_stretchOnsets.size() > 20000)
                    m_stretchOnsets.clear();
                // Grains a little past the chunk too, so every call agrees;
                // each grain's onsets are found once and kept.
                for (qint64 k = firstGrain - 2; k <= lastGrain + 2; ++k) {
                    const quint64 key = stretchKey ^ (quint64(k) * 0xC2B2AE3D27D4EB4Full) ^ 0x6f6e736574ull;
                    auto found = m_stretchOnsets.constFind(key);
                    if (found == m_stretchOnsets.constEnd()) {
                        QVector<double> mine;
                        const double at = sourceAtGrain(k * kHop) + shiftFor(k);
                        grainAudio.resize(size_t(kGrain) * 2);
                        readClipAudio(set, sequenceId, *state, clip, at, kGrain, grainAudio.data(), depth);
                        double e1 = 0, e2 = 0;
                        for (int b = 0; b * kBlock < kGrain; ++b) {
                            double e = 0;
                            for (int i = b * kBlock; i < (b + 1) * kBlock; ++i)
                                e += double(grainAudio[size_t(i) * 2]) * grainAudio[size_t(i) * 2]
                                     + double(grainAudio[size_t(i) * 2 + 1]) * grainAudio[size_t(i) * 2 + 1];
                            if (b >= 2 && e > 8 * std::max(e1, e2) && e > 1e-5 * kBlock) {
                                // Within the block, the first sample over a tenth of its peak.
                                float peak = 0;
                                for (int i = b * kBlock; i < (b + 1) * kBlock; ++i)
                                    peak = std::max(peak, std::abs(grainAudio[size_t(i) * 2]) + std::abs(grainAudio[size_t(i) * 2 + 1]));
                                int start = b * kBlock;
                                while (start < (b + 1) * kBlock - 1
                                       && std::abs(grainAudio[size_t(start) * 2]) + std::abs(grainAudio[size_t(start) * 2 + 1]) < peak * 0.1f)
                                    ++start;
                                mine.append(std::round(at) + start);
                            }
                            e2 = e1;
                            e1 = e;
                        }
                        found = m_stretchOnsets.insert(key, mine);
                    }
                    for (const double p : found.value())
                        if (std::none_of(onsets.begin(), onsets.end(), [&](double o) { return std::abs(o - p) < kBlock * 2; }))
                            onsets.push_back(p);
                }
                for (const double p : onsets) {
                    qint64 owner = 0;
                    double best = -1;
                    std::vector<std::pair<qint64, qint64>> holders; // grain, where it plays the onset
                    for (qint64 k = firstGrain - 4; k <= lastGrain + 4; ++k) {
                        const double i = p - std::round(sourceAtGrain(k * kHop) + shiftFor(k));
                        if (i < kBefore || i >= kGrain - kAfter)
                            continue;
                        holders.push_back({k, k * kHop + qint64(i)});
                        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / kGrain);
                        if (w > best) {
                            best = w;
                            owner = k;
                        }
                    }
                    for (const auto &[k, o] : holders)
                        regions.push_back({o - kBefore, o + kAfter, k, k == owner});
                }
            }
            // A grain's weight at clip sample t: its Hann window, unless an
            // onset region says otherwise (with 32-sample ramps at the end).
            auto weight = [&](qint64 k, qint64 t, double hann) {
                double w = hann;
                for (const Region &r : regions) {
                    if (t < r.from || t >= r.to)
                        continue;
                    const double ramp = std::min(1.0, double(r.to - t) / 32.0);
                    if (r.own)
                        w = k == r.grain ? hann + (1 - hann) * ramp : hann * (1 - ramp);
                    else if (k == r.grain)
                        w = hann * (1 - ramp);
                }
                return w;
            };
            for (qint64 k = firstGrain; k * kHop < relTo; ++k) {
                const qint64 grainStart = k * kHop;
                const qint64 a = std::max(grainStart, relFrom), b = std::min(grainStart + kGrain, relTo);
                if (b <= a)
                    continue;
                const double at = sourceAtGrain(grainStart) + shiftFor(k);
                const int length = int(b - a);
                readClipAudio(set, sequenceId, *state, clip, at + double(a - grainStart), length, source.data(), depth);
                for (int i = 0; i < length; ++i) {
                    const double phase = double(a - grainStart + i) / kGrain;
                    const double hann = 0.5 - 0.5 * std::cos(2 * M_PI * phase);
                    const float w = float(regions.empty() ? hann : weight(k, a + i, hann));
                    const size_t into = size_t(a - relFrom + i) * 2;
                    scratch[into] += source[size_t(i) * 2] * w;
                    scratch[into + 1] += source[size_t(i) * 2 + 1] * w;
                }
            }
        } else {
            // Varispeed: read the span the clip covers in the source and
            // resample it linearly (pitch follows speed, as in Premiere
            // without Maintain Audio Pitch).
            const int need = int(std::ceil(count * clip.speed)) + 2;
            source.resize(size_t(need) * 2);
            const double readAt = clip.reverse ? sourceStart - need + 1 : sourceStart;
            readClipAudio(set, sequenceId, *state, clip, readAt, need, source.data(), depth);
            for (int i = 0; i < count; ++i) {
                const double position = clip.reverse ? (need - 1) - i * clip.speed : i * clip.speed;
                const int a = qBound(0, int(position), need - 1);
                const int b = qMin(a + 1, need - 1);
                const float f = float(position - a);
                scratch[i * 2] = source[a * 2] * (1 - f) + source[b * 2] * f;
                scratch[i * 2 + 1] = source[a * 2 + 1] * (1 - f) + source[b * 2 + 1] * f;
            }
        }

        // Read ahead past the clip's end (or into its tail): silence, not
        // the media's handle.
        if (readFrom + count > spanTo)
            std::fill(scratch.begin() + std::max<qint64>(0, spanTo - readFrom) * 2, scratch.begin() + size_t(count) * 2, 0.0f);

        // Channel mapping: which source channel feeds which side.
        if (clip.channels != 0 && clip.channels < Clip::PickChannel)
            for (int i = 0; i < count; ++i) {
                const float l = scratch[i * 2], r = scratch[i * 2 + 1];
                switch (clip.channels) {
                case 1: scratch[i * 2 + 1] = l; break;
                case 2: scratch[i * 2] = r; break;
                case 3: scratch[i * 2] = scratch[i * 2 + 1] = (l + r) * 0.5f; break;
                case 4: scratch[i * 2] = r; scratch[i * 2 + 1] = l; break;
                }
            }

        // Stateful effects (EQ, dynamics, delay) run on the clip's own
        // audio before its volume and pan, as Premiere's clip effects do.
        bool hasFx = false;
        for (const Effect &effect : clip.effects)
            hasFx |= effect.enabled && effect.type != "volume" && effect.type != "panner" && effect.type != "gain"
                     && effect.type != "channelGain";
        if (hasFx) {
            FxEntry &entry = m_audioFx[decoderKey(sequenceId, clip.id)];
            if (!entry.fx) {
                entry.fx = std::make_unique<AudioFx>();
                if (depth == 0)
                    entry.fx->setTag(QStringLiteral("c%1").arg(clip.id));
            }
            if (entry.nextSample != from)
                entry.fx->reset();
            {
                const double startTime = clip.sourceAt(readFrom / samplesPerFrame);
                const double perSample = count > 0 ? (clip.sourceAt((readFrom + count) / samplesPerFrame) - startTime) / count : 0;
                entry.fx->process(clip.effects, startTime, scratch.data(), count, m_rate, std::abs(perSample) > 0 ? perSample : 0);
            }
            entry.nextSample = to;
        }

        // Into the track's bus; the track's own effects, volume and pan
        // come after every clip on it is in.
        std::vector<float> &bus = buses[clip.track];
        if (bus.empty())
            bus.assign(size_t(frames) * 2, 0.0f);
        float *target = bus.data() + (from - windowStart) * 2;
        // Left and right gains at a sample of the chunk (volume, fades,
        // Gain, Channel Volume, pan), ramped between 64-sample points so
        // automation and fades never step (zipper).
        auto gainsAt = [&](int at, float &left, float &right) {
            // A tail keeps the gain the clip ended on.
            const double frame = double(std::min(from + at, spanTo - 1)) / samplesPerFrame;
            const double time = clip.sourceAt(frame);
            const bool bypass = clip.param(kVolume, kBypass, time, 0) >= 0.5;
            // Mute (the Clip Mixer's): silence, ramped like any gain.
            const bool muted = clip.param(kVolume, kMute, time, 0) >= 0.5;
            double gain = muted ? 0.0 : (bypass ? 1.0 : dbToGain(clip.param(kVolume, kLevel, time, 0)))
                          * edgeState(*state, clip, frame, true).opacity;
            for (const Effect &effect : clip.effects)
                if (effect.enabled && effect.type == kGainKey)
                    gain *= dbToGain(effect.param(kGainKey, time));
            double sideLeft = 1, sideRight = 1;
            if (const Effect *sides = clip.effect(kChannelGain); sides && sides->enabled && sides->param(kBypass, time) < 0.5) {
                sideLeft = dbToGain(sides->param(kLeft, time));
                sideRight = dbToGain(sides->param(kRight, time));
            }
            double panLeft, panRight;
            dsp::panGains(clip.param(kPanner, kPan, time, 0) / 100.0, panLaw, panLeft, panRight);
            left = float(gain * sideLeft * panLeft);
            right = float(gain * sideRight * panRight);
        };
        float leftStart, rightStart;
        gainsAt(0, leftStart, rightStart);
        for (int i = 0; i < count; i += 64) {
            const int end = qMin(count, i + 64);
            float leftEnd, rightEnd;
            gainsAt(end, leftEnd, rightEnd);
            const float leftStep = (leftEnd - leftStart) / float(end - i), rightStep = (rightEnd - rightStart) / float(end - i);
            for (int j = i; j < end; ++j) {
                const float k = float(j - i);
                target[j * 2] += scratch[j * 2] * (leftStart + leftStep * k);
                target[j * 2 + 1] += scratch[j * 2 + 1] * (rightStart + rightStep * k);
            }
            leftStart = leftEnd;
            rightStart = rightEnd;
        }
    }

    // Frozen tracks: their render (clips and inserts, already lined up)
    // fills the bus instead.
    for (int t = 0; t < int(state->tracks.size()); ++t) {
        const Track &track = state->tracks[t];
        if (track.video || track.frozen.isEmpty() || track.muted || (anySolo && !track.solo))
            continue;
        auto &decoder = m_frozen[track.frozen];
        if (!decoder)
            decoder = std::make_shared<AudioDecoder>(track.frozen, m_rate);
        if (!decoder->isOpen())
            continue;
        std::vector<float> &bus = buses[t];
        bus.assign(size_t(frames) * 2, 0.0f);
        decoder->read(startSample, frames, bus.data());
    }

    // The buses: insert effects (they keep ringing after the last clip, so a
    // track with effects runs even when silent), then automated volume and
    // pan, then into the mix.
    // Submix buses fill from tracks' outputs and sends, then mix in last.
    const int submixCount = int(state->submixes.size());
    std::vector<std::vector<float>> submixBuses(submixCount, std::vector<float>(size_t(frames) * 2, 0.0f));
    std::vector<bool> submixFed(submixCount, false);
    if (trackPeaks && trackPeaks->size() < state->tracks.size() + submixCount)
        trackPeaks->resize(state->tracks.size() + submixCount);
    // Sidechain keys: each audio track's sound before its effects and fader,
    // copied for the tracks some effect listens to.
    std::vector<std::vector<float>> keyCopies;
    std::vector<const float *> keys;
    {
        std::vector<int> audioTracks;
        for (int t = 0; t < state->tracks.size(); ++t)
            if (!state->tracks[t].video)
                audioTracks.push_back(t);
        auto want = [&](const QVector<Effect> &chain) {
            for (const Effect &effect : chain) {
                const int n = effect.enabled ? audiorack::sidechainOf(effect) : 0;
                if (n <= 0 || n > int(audioTracks.size()))
                    continue;
                if (keys.empty()) {
                    keys.assign(audioTracks.size(), nullptr);
                    keyCopies.resize(audioTracks.size());
                }
                const int t = audioTracks[size_t(n - 1)];
                if (!keys[size_t(n - 1)] && !buses[t].empty() && !(anySolo && !state->tracks[t].solo) && !state->tracks[t].muted) {
                    keyCopies[size_t(n - 1)] = buses[t];
                    keys[size_t(n - 1)] = keyCopies[size_t(n - 1)].data();
                }
            }
        };
        for (const Track &track : state->tracks)
            want(track.effects);
        for (const Track &submix : state->submixes)
            want(submix.effects);
    }
    auto runBus = [&](const Track &track, int busId, std::vector<float> &bus, float *destination, int peakIndex,
                      const QVector<Send> &sends, bool toMix) {
        bool hasFx = false;
        for (const Effect &effect : track.effects)
            hasFx |= effect.enabled && track.frozen.isEmpty(); // a frozen track's are in its render
        const bool tapped = depth == 0 && AudioTap::instance()->track() == busId;
        std::vector<float> before;
        if (tapped)
            before = bus;
        std::array<float, 4> reduction{};
        if (hasFx) {
            FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | busId];
            if (!entry.fx) {
                entry.fx = std::make_unique<AudioFx>();
                if (depth == 0)
                    entry.fx->setTag(QStringLiteral("t%1").arg(busId));
            }
            if (entry.nextSample != startSample)
                entry.fx->reset();
            entry.fx->setSidechains(keys);
            entry.fx->process(track.effects, startSample / samplesPerFrame, bus.data(), frames, m_rate, 1.0 / samplesPerFrame);
            entry.nextSample = endSample;
            reduction = entry.fx->bandReduction;
        }
        if (tapped)
            AudioTap::instance()->push(busId, before.data(), bus.data(), frames, reduction, m_rate);
        // Pre-fader sends take the sound before the track's volume and pan.
        for (const Send &send : sends)
            if (send.preFader && send.target >= 0 && send.target < submixCount) {
                const float g = float(dbToGain(send.level));
                std::vector<float> &into = submixBuses[send.target];
                for (int j = 0; j < frames * 2; ++j)
                    into[j] += bus[size_t(j)] * g;
                submixFed[send.target] = true;
            }
        float peak = 0;
        // Fader (and Mix) and pan, ramped between 64-sample points.
        auto gainsAt = [&](int at, float &left, float &right) {
            const double frame = (startSample + at) / samplesPerFrame;
            const double gain = dbToGain(track.volumeAt(frame)) * (toMix ? dbToGain(state->masterAt(frame)) : 1.0);
            double panLeft, panRight;
            dsp::panGains(track.panAt(frame) / 100.0, panLaw, panLeft, panRight);
            left = float(gain * panLeft);
            right = float(gain * panRight);
        };
        float leftStart, rightStart;
        gainsAt(0, leftStart, rightStart);
        const bool mono = track.kind == QLatin1String("mono");
        for (int i = 0; i < frames; i += 64) {
            const int end = qMin(frames, i + 64);
            float leftEnd, rightEnd;
            gainsAt(end, leftEnd, rightEnd);
            const float leftStep = (leftEnd - leftStart) / float(end - i), rightStep = (rightEnd - rightStart) / float(end - i);
            for (int j = i; j < end; ++j) {
                const float left = leftStart + leftStep * float(j - i), right = rightStart + rightStep * float(j - i);
                // A Mono track type sums its channels before the pan.
                if (mono)
                    bus[size_t(j) * 2] = bus[size_t(j) * 2 + 1] = 0.5f * (bus[size_t(j) * 2] + bus[size_t(j) * 2 + 1]);
                const float l = bus[size_t(j) * 2] * left, r = bus[size_t(j) * 2 + 1] * right;
                bus[size_t(j) * 2] = l;
                bus[size_t(j) * 2 + 1] = r;
                destination[j * 2] += l;
                destination[j * 2 + 1] += r;
                peak = qMax(peak, qMax(std::abs(l), std::abs(r)));
            }
            leftStart = leftEnd;
            rightStart = rightEnd;
        }
        for (const Send &send : sends)
            if (!send.preFader && send.target >= 0 && send.target < submixCount) {
                const float g = float(dbToGain(send.level));
                std::vector<float> &into = submixBuses[send.target];
                for (int j = 0; j < frames * 2; ++j)
                    into[j] += bus[size_t(j)] * g;
                submixFed[send.target] = true;
            }
        if (trackPeaks && peakIndex < trackPeaks->size())
            (*trackPeaks)[peakIndex] = qMax((*trackPeaks)[peakIndex], peak);
    };
    // A stereo bus into a wider mix. 5.1: the surround panner, its left
    // and right (the bus's own pan) split front to rear, some to the
    // center, and the LFE fed low-passed at 120 Hz. Multichannel: channels 1 and 2.
    std::vector<float> front(outCh > 2 ? size_t(frames) * 2 : 0);
    // 5.1 and Adaptive submixes in a wide mix: buses as wide as the mix.
    std::vector<std::vector<float>> wideSubmixes(submixCount);
    for (int i = 0; i < submixCount; ++i)
        if (outCh > 2 && (state->submixes[i].kind == QLatin1String("5.1") || state->submixes[i].kind == QLatin1String("adaptive")))
            wideSubmixes[i].assign(size_t(frames) * outCh, 0.0f);
    auto place = [&](const Track &track, int busId, float *into) {
        if (outCh != 6) {
            for (int j = 0; j < frames; ++j) {
                into[size_t(j) * outCh] += front[size_t(j) * 2];
                into[size_t(j) * outCh + 1] += front[size_t(j) * 2 + 1];
            }
            return;
        }
        const double y = qBound(-1.0, track.surroundY / 100.0, 1.0);
        const float f = float(std::sqrt((1 + y) / 2)), r = float(std::sqrt((1 - y) / 2));
        const float c = float(qBound(0.0, track.center / 100.0, 1.0));
        const float lfe = track.lfe <= -95.9 ? 0.0f : float(dbToGain(track.lfe));
        float &state = m_lfeState[(qint64(sequenceId) << 32) | busId];
        const float a = float(1 - std::exp(-2 * M_PI * 120.0 / m_rate));
        for (int j = 0; j < frames; ++j) {
            const float l = front[size_t(j) * 2], rt = front[size_t(j) * 2 + 1];
            float *o = into + size_t(j) * 6;
            o[0] += l * (1 - c) * f;
            o[1] += rt * (1 - c) * f;
            o[2] += 0.5f * (l + rt) * c * f;
            state += a * (0.5f * (l + rt) - state);
            o[3] += state * lfe;
            o[4] += l * r;
            o[5] += rt * r;
        }
    };
    for (int t = 0; t < state->tracks.size(); ++t) {
        const Track &track = state->tracks[t];
        if (track.video || track.muted || (anySolo && !track.solo))
            continue;
        if (!wide[t].empty()) {
            // A 5.1 or Adaptive track: its effects (Surround Reverb and the
            // ambisonics pair on every channel, the rest on the front pair),
            // then its volume (and the Mix's) on every channel.
            std::vector<float> &bus = wide[t];
            bool hasFx = false;
            for (const Effect &effect : track.effects)
                hasFx |= effect.enabled;
            if (hasFx) {
                FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | t];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("t%1").arg(t));
                }
                if (entry.nextSample != startSample)
                    entry.fx->reset();
                entry.fx->processWide(track.effects, startSample / samplesPerFrame, bus.data(), frames, outCh, m_rate);
                entry.nextSample = endSample;
            }
            // Into the Mix, a wide submix, or folded into a stereo one.
            const int sub = track.output >= 0 && track.output < submixCount ? track.output : -1;
            float *into = sub < 0 ? out : !wideSubmixes[sub].empty() ? wideSubmixes[sub].data() : nullptr;
            if (sub >= 0)
                submixFed[sub] = true;
            float peak = 0;
            for (int i = 0; i < frames; i += 64) {
                const double frame = (startSample + i) / samplesPerFrame;
                const float gain = float(dbToGain(track.volumeAt(frame)) * (sub < 0 ? dbToGain(state->masterAt(frame)) : 1.0));
                const int end = qMin(frames, i + 64);
                for (int j = i; j < end; ++j) {
                    const float *in = bus.data() + size_t(j) * outCh;
                    if (into) {
                        for (int c = 0; c < outCh; ++c) {
                            const float v = in[c] * gain;
                            into[size_t(j) * outCh + c] += v;
                            peak = qMax(peak, std::abs(v));
                        }
                    } else {
                        float l = in[0], r = in[1];
                        if (outCh == 6) {
                            l += 0.70710678f * (in[2] + in[4]);
                            r += 0.70710678f * (in[2] + in[5]);
                        }
                        float *s = submixBuses[sub].data() + size_t(j) * 2;
                        s[0] += l * gain;
                        s[1] += r * gain;
                        peak = qMax(peak, qMax(std::abs(l * gain), std::abs(r * gain)));
                    }
                }
            }
            if (trackPeaks && t < trackPeaks->size())
                (*trackPeaks)[t] = qMax((*trackPeaks)[t], peak);
        }
        bool hasFx = false;
        for (const Effect &effect : track.effects)
            hasFx |= effect.enabled;
        std::vector<float> &bus = buses[t];
        if (bus.empty() && (!hasFx || !wide[t].empty()))
            continue;
        if (bus.empty())
            bus.assign(size_t(frames) * 2, 0.0f);
        const bool toSubmix = track.output >= 0 && track.output < submixCount;
        if (toSubmix)
            submixFed[track.output] = true;
        if (outCh == 2 || (toSubmix && wideSubmixes[track.output].empty())) {
            runBus(track, t, bus, toSubmix ? submixBuses[track.output].data() : out, t, track.sends, !toSubmix);
        } else {
            std::fill(front.begin(), front.end(), 0.0f);
            runBus(track, t, bus, front.data(), t, track.sends, !toSubmix);
            place(track, t, toSubmix ? wideSubmixes[track.output].data() : out);
        }
    }
    for (int i = 0; i < submixCount; ++i) {
        const Track &submix = state->submixes[i];
        bool hasFx = false;
        for (const Effect &effect : submix.effects)
            hasFx |= effect.enabled;
        if (submix.muted || (!submixFed[i] && !hasFx))
            continue;
        if (outCh == 2) {
            runBus(submix, TimelineState::kSubmixBase + i, submixBuses[i], out, int(state->tracks.size()) + i, {}, true);
        } else if (!wideSubmixes[i].empty()) {
            // A wide submix: what sends brought in on its first pair, its
            // effects on every channel they take, its fader, into the Mix.
            std::vector<float> &wideBus = wideSubmixes[i];
            for (int j = 0; j < frames; ++j) {
                wideBus[size_t(j) * outCh] += submixBuses[i][size_t(j) * 2];
                wideBus[size_t(j) * outCh + 1] += submixBuses[i][size_t(j) * 2 + 1];
            }
            if (hasFx) {
                FxEntry &entry = m_audioFx[(qint64(sequenceId) << 32) | 0x7fff0000 | (TimelineState::kSubmixBase + i)];
                if (!entry.fx) {
                    entry.fx = std::make_unique<AudioFx>();
                    if (depth == 0)
                        entry.fx->setTag(QStringLiteral("t%1").arg(TimelineState::kSubmixBase + i));
                }
                if (entry.nextSample != startSample)
                    entry.fx->reset();
                entry.fx->processWide(submix.effects, startSample / samplesPerFrame, wideBus.data(), frames, outCh, m_rate);
                entry.nextSample = endSample;
            }
            float peak = 0;
            for (int k = 0; k < frames; k += 64) {
                const double frame = (startSample + k) / samplesPerFrame;
                const float gain = float(dbToGain(submix.volumeAt(frame)) * dbToGain(state->masterAt(frame)));
                const int end = qMin(frames, k + 64);
                for (int j = k * outCh; j < end * outCh; ++j) {
                    const float v = wideBus[size_t(j)] * gain;
                    out[j] += v;
                    peak = qMax(peak, std::abs(v));
                }
            }
            const int peakIndex = int(state->tracks.size()) + i;
            if (trackPeaks && peakIndex < trackPeaks->size())
                (*trackPeaks)[peakIndex] = qMax((*trackPeaks)[peakIndex], peak);
        } else {
            std::fill(front.begin(), front.end(), 0.0f);
            runBus(submix, TimelineState::kSubmixBase + i, submixBuses[i], front.data(), int(state->tracks.size()) + i, {}, true);
            place(submix, TimelineState::kSubmixBase + i, out);
        }
    }
}

// ---- Software rendering --------------------------------------------------------------

namespace {

A1_SAME_BITS_BEGIN
inline float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
inline float smooth(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// The same math as shaders/fx.frag's grade().
void gradePixel(float &r, float &g, float &b, const ColorParams &c)
{
    // Per pixel: the exponential and the option are remembered while the
    // grade's exposure stays (an exp2 and an atomic read per pixel before).
    thread_local float exposureIn = 0, exposureOut = 1;
    if (c.exposure != exposureIn) {
        exposureIn = c.exposure;
        exposureOut = std::exp2(c.exposure);
    }
    const float exposure = exposureOut;
    if (c.exposure != 0 && colorpipe::options().linearEffects.load(std::memory_order_relaxed)) {
        // Color space aware: exposure scales light, not the encoded signal.
        // (v^2.4 e)^(1/2.4) is v e^(1/2.4).
        thread_local float gainIn = 0, gain = 1;
        if (c.exposure != gainIn) {
            gainIn = c.exposure;
            gain = std::exp2(c.exposure / 2.4f);
        }
        r = std::max(r, 0.0f) * gain; g = std::max(g, 0.0f) * gain; b = std::max(b, 0.0f) * gain;
    } else {
        r *= exposure; g *= exposure; b *= exposure;
    }
    float l = luma(r, g, b);
    const float highlights = c.highlights * 0.005f * smooth(0.4f, 1.0f, l);
    const float shadows = c.shadows * 0.005f * (1 - smooth(0.0f, 0.6f, l));
    r += highlights + shadows; g += highlights + shadows; b += highlights + shadows;
    const float contrast = 1 + c.contrast * 0.01f;
    r = (r - 0.5f) * contrast + 0.5f; g = (g - 0.5f) * contrast + 0.5f; b = (b - 0.5f) * contrast + 0.5f;
    const float whites = 1 + c.whites * 0.005f, blacks = c.blacks * 0.005f;
    r = r * whites + blacks; g = g * whites + blacks; b = b * whites + blacks;
    r += c.temperature * 0.003f; b -= c.temperature * 0.003f; g -= c.tint * 0.003f;
    l = luma(r, g, b);
    const float saturation = c.saturation * 0.01f;
    r = l + (r - l) * saturation; g = l + (g - l) * saturation; b = l + (b - l) * saturation;
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    const float vibrance = 1 + c.vibrance * 0.01f * (1 - std::clamp(mx - mn, 0.0f, 1.0f));
    r = l + (r - l) * vibrance; g = l + (g - l) * vibrance; b = l + (b - l) * vibrance;
    r += (l - r) * c.bw; g += (l - g) * c.bw; b += (l - b) * c.bw;
    r += (1 - 2 * r) * c.invert; g += (1 - 2 * g) * c.invert; b += (1 - 2 * b) * c.invert;
    if (c.tintAmount > 0) {
        const float t = std::clamp(l, 0.0f, 1.0f);
        const float tr = float(c.tintBlack.redF() + (c.tintWhite.redF() - c.tintBlack.redF()) * t);
        const float tg = float(c.tintBlack.greenF() + (c.tintWhite.greenF() - c.tintBlack.greenF()) * t);
        const float tb = float(c.tintBlack.blueF() + (c.tintWhite.blueF() - c.tintBlack.blueF()) * t);
        r += (tr - r) * c.tintAmount; g += (tg - g) * c.tintAmount; b += (tb - b) * c.tintAmount;
    }
    r += c.brightness; g += c.brightness; b += c.brightness;
    if (std::abs(c.gamma - 1) > 1e-4) {
        const float inverse = 1.0f / std::max(0.01f, c.gamma);
        r = std::pow(std::max(r, 0.0f), inverse); g = std::pow(std::max(g, 0.0f), inverse); b = std::pow(std::max(b, 0.0f), inverse);
    }
    r = std::clamp(r, 0.0f, 1.0f); g = std::clamp(g, 0.0f, 1.0f); b = std::clamp(b, 0.0f, 1.0f);
}

// gradePixel() on a run of pixels, step for step, so both give the same
// bits (gradeColorsMatchesOnePixel). What needs a power per pixel (gamma)
// stays outside the loop that does several at once.
struct GradeRun {
    float exposure, highlights, shadows, contrast, whites, blacks, warm, tint, saturation, vibrance, bw, invert;
    float black[3], white[3], tintAmount, brightness;
};

A1_PIXEL_MATH_BEGIN
A1_WIDE_LOOP void gradeRun(float *__restrict r, float *__restrict g, float *__restrict b, int n, const GradeRun &numbers)
{
    const GradeRun c = numbers; // a copy: writing a pixel can't change it
    const auto top = [](float x, float y) { return x < y ? y : x; };
    const auto low = [](float x, float y) { return y < x ? y : x; };
    const auto unit = [&](float v) { return low(top(v, 0.0f), 1.0f); };
    const auto ease = [&](float from, float to, float x) {
        const float t = unit((x - from) / (to - from));
        return t * t * (3 - 2 * t);
    };
    for (int i = 0; i < n; ++i) {
        float r1 = r[i] * c.exposure, g1 = g[i] * c.exposure, b1 = b[i] * c.exposure;
        float l = 0.2126f * r1 + 0.7152f * g1 + 0.0722f * b1;
        const float lift = c.highlights * ease(0.4f, 1.0f, l) + c.shadows * (1 - ease(0.0f, 0.6f, l));
        r1 += lift; g1 += lift; b1 += lift;
        r1 = (r1 - 0.5f) * c.contrast + 0.5f; g1 = (g1 - 0.5f) * c.contrast + 0.5f; b1 = (b1 - 0.5f) * c.contrast + 0.5f;
        r1 = r1 * c.whites + c.blacks; g1 = g1 * c.whites + c.blacks; b1 = b1 * c.whites + c.blacks;
        r1 += c.warm; b1 -= c.warm; g1 -= c.tint;
        l = 0.2126f * r1 + 0.7152f * g1 + 0.0722f * b1;
        r1 = l + (r1 - l) * c.saturation; g1 = l + (g1 - l) * c.saturation; b1 = l + (b1 - l) * c.saturation;
        const float mx = top(top(r1, g1), b1), mn = low(low(r1, g1), b1);
        const float vibrance = 1 + c.vibrance * (1 - unit(mx - mn));
        r1 = l + (r1 - l) * vibrance; g1 = l + (g1 - l) * vibrance; b1 = l + (b1 - l) * vibrance;
        r1 += (l - r1) * c.bw; g1 += (l - g1) * c.bw; b1 += (l - b1) * c.bw;
        r1 += (1 - 2 * r1) * c.invert; g1 += (1 - 2 * g1) * c.invert; b1 += (1 - 2 * b1) * c.invert;
        const float t = unit(l);
        r1 += (c.black[0] + (c.white[0] - c.black[0]) * t - r1) * c.tintAmount;
        g1 += (c.black[1] + (c.white[1] - c.black[1]) * t - g1) * c.tintAmount;
        b1 += (c.black[2] + (c.white[2] - c.black[2]) * t - b1) * c.tintAmount;
        r[i] = unit(r1 + c.brightness);
        g[i] = unit(g1 + c.brightness);
        b[i] = unit(b1 + c.brightness);
    }
}
A1_PIXEL_MATH_END

void gradePixels(float *r, float *g, float *b, int n, const ColorParams &c)
{
    GradeRun run{std::exp2(c.exposure), c.highlights * 0.005f, c.shadows * 0.005f, 1 + c.contrast * 0.01f, 1 + c.whites * 0.005f,
                 c.blacks * 0.005f, c.temperature * 0.003f, c.tint * 0.003f, c.saturation * 0.01f, c.vibrance * 0.01f, c.bw, c.invert,
                 {c.tintBlack.redF(), c.tintBlack.greenF(), c.tintBlack.blueF()},
                 {c.tintWhite.redF(), c.tintWhite.greenF(), c.tintWhite.blueF()}, std::max(c.tintAmount, 0.0f), c.brightness};
    if (c.exposure != 0 && colorpipe::options().linearEffects.load(std::memory_order_relaxed)) {
        // Color space aware: exposure scales light, not the encoded signal.
        // Decode, scale, encode is one gain on the signal, since
        // (v^2.4 e)^(1/2.4) = v e^(1/2.4): no powers per pixel.
        for (float *v : {r, g, b})
            for (int i = 0; i < n; ++i)
                v[i] = std::max(v[i], 0.0f);
        run.exposure = std::exp2(c.exposure / 2.4f);
    }
    gradeRun(r, g, b, n, run);
    if (std::abs(c.gamma - 1) > 1e-4) {
        const float inverse = 1.0f / std::max(0.01f, c.gamma);
        for (float *v : {r, g, b})
            for (int i = 0; i < n; ++i)
                v[i] = std::clamp(std::pow(v[i], inverse), 0.0f, 1.0f);
    }
}
A1_SAME_BITS_END

constexpr int kGradeRun = 64; // pixels graded together

A1_PIXEL_MATH_BEGIN
// RGBA to a channel per array, 0..1, straight; and back over what isn't
// clear. The rounding is lround's, half away from zero.
template <typename T>
inline void spread(const T *__restrict p, float *__restrict r, float *__restrict g, float *__restrict b, float *__restrict a, int n,
                   bool premultiplied)
{
    constexpr float full = float(std::numeric_limits<T>::max());
    for (int i = 0; i < n; ++i) {
        a[i] = p[i * 4 + 3] / full;
        const float un = premultiplied && a[i] > 0 ? 1.0f / a[i] : 1.0f;
        r[i] = p[i * 4] / full * un;
        g[i] = p[i * 4 + 1] / full * un;
        b[i] = p[i * 4 + 2] / full * un;
    }
}
template <typename T>
inline void gather(T *__restrict p, const float *__restrict r, const float *__restrict g, const float *__restrict b,
                   const float *__restrict a, int n, bool premultiplied)
{
    constexpr float full = float(std::numeric_limits<T>::max());
    const auto whole = [](float v) {
        const int k = int(v);
        return k + int(v - float(k) >= 0.5f);
    };
    for (int i = 0; i < n; ++i) {
        const float scale = premultiplied ? a[i] : 1.0f;
        const int r1 = whole(r[i] * scale * full), g1 = whole(g[i] * scale * full), b1 = whole(b[i] * scale * full);
        const int drawn = -int(a[i] > 0); // every bit or none
        p[i * 4] = T((r1 & drawn) | (p[i * 4] & ~drawn));
        p[i * 4 + 1] = T((g1 & drawn) | (p[i * 4 + 1] & ~drawn));
        p[i * 4 + 2] = T((b1 & drawn) | (p[i * 4 + 2] & ~drawn));
    }
}
A1_WIDE_LOOP void spread8(const uchar *p, float *r, float *g, float *b, float *a, int n, bool pm) { spread(p, r, g, b, a, n, pm); }
A1_WIDE_LOOP void spread16(const quint16 *p, float *r, float *g, float *b, float *a, int n, bool pm) { spread(p, r, g, b, a, n, pm); }
A1_WIDE_LOOP void gather8(uchar *p, const float *r, const float *g, const float *b, const float *a, int n, bool pm) { gather(p, r, g, b, a, n, pm); }
A1_WIDE_LOOP void gather16(quint16 *p, const float *r, const float *g, const float *b, const float *a, int n, bool pm) { gather(p, r, g, b, a, n, pm); }
A1_PIXEL_MATH_END

// How far out (0 the centre, 1 a corner) a point is for the vignette, by
// its Roundness: the frame's oval at 0, a circle at 1, toward a rounded
// rectangle below 0. The GPU's twin is in fx.frag.
float vignetteDistance(float u, float v, float roundness, float aspect)
{
    float dx = u - 0.5f, dy = v - 0.5f;
    if (roundness > 0) {
        const float sx = 1 + (aspect - 1) * roundness;
        return std::hypot(dx * sx, dy) / std::hypot(0.5f * sx, 0.5f);
    }
    if (roundness < 0) {
        const float p = 2 - roundness * 10;
        return std::pow(std::pow(std::abs(2 * dx), p) + std::pow(std::abs(2 * dy), p), 1 / p) / std::pow(2.0f, 1 / p);
    }
    return std::hypot(dx, dy) * 1.4142f;
}

float vignetteFactor(float u, float v, const ColorParams &c, float aspect = 16.0f / 9.0f)
{
    if (c.vignette == 0)
        return 1;
    const float d = vignetteDistance(u, v, c.vignetteRound, aspect);
    const float edge = smooth(c.vignetteMid, c.vignetteMid + std::max(0.02f, c.vignetteFeather), d);
    return c.vignette < 0 ? 1 + c.vignette * edge : 1 + c.vignette * edge; // positive brightens the edge
}

// Color Mode's Style Vignette at (u, v) (the shader's twin is in fx.frag):
// the color after it.
void styleVignette(float u, float v, const ColorParams &c, float frameAspect, float &r, float &g, float &b)
{
    if (c.styleVig == 0)
        return;
    float px = u - c.styleVigX, py = v - c.styleVigY;
    px *= 1 + (frameAspect - 1) * std::max(c.styleVigRound, 0.0f);
    px *= std::exp(-c.styleVigAspect * 0.6f);
    py *= std::exp(c.styleVigAspect * 0.6f);
    const float ca = std::cos(c.styleVigAngle), sa = std::sin(c.styleVigAngle);
    const float rx = ca * px + sa * py, ry = -sa * px + ca * py;
    const float pn = 2 + std::max(-c.styleVigRound, 0.0f) * 8;
    const float d = 2 * std::pow(std::pow(std::abs(rx), pn) + std::pow(std::abs(ry), pn), 1 / pn);
    float edge = smooth(c.styleVigSize, c.styleVigSize + std::max(c.styleVigFeather, 0.02f), d);
    edge = std::pow(edge, 0.5f + 1.5f * (1 - c.styleVigSoftness));
    const float target = c.styleVig < 0 ? c.styleVigColor : 1 - c.styleVigColor;
    const float k = std::clamp(edge * std::abs(c.styleVig) * c.styleVigOpacity, 0.0f, 1.0f);
    r += (target - r) * k;
    g += (target - g) * k;
    b += (target - b) * k;
}

struct FlattenNestedKey {
    const FrameLayers *frame = nullptr;
    int width = 0;
    int height = 0;
    bool operator==(const FlattenNestedKey &) const = default;
};
size_t qHash(const FlattenNestedKey &k, size_t seed = 0)
{
    return qHashMulti(seed, quintptr(k.frame), k.width, k.height);
}
using FlattenNestedCache = QHash<FlattenNestedKey, QImage>;
thread_local FlattenNestedCache *t_flattenCache = nullptr;

QImage sourceImage(const Layer &layer, QSize pixels)
{
    switch (layer.kind) {
    case Layer::Frame:
        return layer.frame ? layer.frame->toImage(pixels, layer.toneMap).convertToFormat(QImage::Format_RGBA8888) : QImage();
    case Layer::Image:
        return layer.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    case Layer::Nested:
        if (!layer.nested)
            return {};
        if (t_flattenCache && !layer.nested->layers.isEmpty()) {
            const FlattenNestedKey key{layer.nested.get(), pixels.width(), pixels.height()};
            if (const auto it = t_flattenCache->constFind(key); it != t_flattenCache->constEnd())
                return it.value();
            QImage rendered = Compositor::flatten(*layer.nested, pixels).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            t_flattenCache->insert(key, rendered);
            return rendered;
        }
        return Compositor::flatten(*layer.nested, pixels).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    case Layer::Solid:
    case Layer::Transition:
        break;
    }
    return {};
}

}

// Sharpen, mosaic, flips and keying for the software path. `pixelScale` is
// image pixels per source pixel, for effects sized in source pixels.
static void processSource(QImage &image, const SourceParams &p, double pixelScale)
{
    image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    // Lens distortion and mirror move pixels: read each output pixel from
    // where the shader would.
    if (p.lens != 0 || p.mirror) {
        const QImage source = image;
        const int w = image.width(), h = image.height();
        const float nx = std::cos(p.mirrorAngle), ny = std::sin(p.mirrorAngle);
        uchar *bits = image.bits(); // detaches from `source` once, before the threads
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *out = bits + y * stride;
            for (int x = 0; x < w; ++x) {
                float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
                if (p.lens != 0) {
                    const float dx = u - 0.5f, dy = v - 0.5f;
                    const float k = 1 + p.lens * (dx * dx + dy * dy) * 1.6f;
                    u = 0.5f + dx * k;
                    v = 0.5f + dy * k;
                }
                if (p.mirror) {
                    const float side = (u - p.mirrorX) * nx + (v - p.mirrorY) * ny;
                    if (side > 0) {
                        u -= 2 * side * nx;
                        v -= 2 * side * ny;
                    }
                }
                uchar *px = out + x * 4;
                if (u < 0 || v < 0 || u >= 1 || v >= 1) {
                    px[0] = px[1] = px[2] = px[3] = 0;
                    continue;
                }
                const uchar *from = source.constScanLine(std::min(h - 1, int(v * h))) + std::min(w - 1, int(u * w)) * 4;
                std::memcpy(px, from, 4);
            }
        }
        });
    }
    if (p.noise > 0) {
        // The seed as an integer first: a float times 2654435761 overflows
        // quint32 (undefined; arm64 saturated every seed to one pattern).
        // A generator per row, seeded from (seed, row): rows run side by
        // side (one serial generator kept it on one core).
        const quint32 seed = (quint32(std::max(0.0f, p.noiseSeed)) * 2654435761u) | 1u;
        uchar *const bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const int w = image.width();
        parallelFor(image.height(), qint64(w) * image.height(), [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                quint32 state = (seed ^ (quint32(y + 1) * 0x9E3779B9u)) | 1u;
                auto next = [&state] {
                    state ^= state << 13;
                    state ^= state >> 17;
                    state ^= state << 5;
                    return float(state & 0xffff) / 65535.0f - 0.5f;
                };
                uchar *px = bits + y * stride;
                for (int x = 0; x < w; ++x, px += 4) {
                    const float grey = next();
                    for (int c = 0; c < 3; ++c) {
                        const float n = p.noiseColor ? next() : grey;
                        px[c] = uchar(std::clamp(px[c] + n * p.noise * px[3], 0.0f, float(px[3])));
                    }
                }
            }
        });
    }
    if (p.fields > 0 && image.height() > 2) {
        // Deinterlace: lines of the dropped field become the mean of their
        // neighbors. Flicker removal: every line [1 2 1] with its neighbors.
        const QImage source = image;
        const int h = image.height(), bytes = image.width() * 4;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(image.width()) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *up = source.constScanLine(qMax(0, y - 1)), *mid = source.constScanLine(y),
                        *down = source.constScanLine(qMin(h - 1, y + 1));
            uchar *out = bits + y * stride;
            if (p.fields == 3) {
                for (int i = 0; i < bytes; ++i)
                    out[i] = uchar((up[i] + 2 * mid[i] + down[i] + 2) / 4);
            } else if ((y & 1) == (p.fields == 1 ? 1 : 0)) {
                for (int i = 0; i < bytes; ++i)
                    out[i] = uchar((up[i] + down[i] + 1) / 2);
            }
        }
        });
    }
    if (p.flipH || p.flipV)
        image = image.flipped((p.flipH ? Qt::Horizontal : Qt::Orientations()) | (p.flipV ? Qt::Vertical : Qt::Orientations()));
    if (p.mosaicX > 0 && p.mosaicY > 0) {
        const QSize scaledDown(qMax(1, int(p.mosaicX)), qMax(1, int(p.mosaicY)));
        image = image.scaled(scaledDown, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).scaled(image.size());
    }
    if (p.sharpen != 0) {
        const QImage source = image;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const int w = image.width();
        parallelFor(std::max(0, image.height() - 2), qint64(w) * image.height(), [&](int first, int last) {
        for (int y = first + 1; y < last + 1; ++y) {
            uchar *out = bits + y * stride;
            const uchar *up = source.constScanLine(y - 1), *mid = source.constScanLine(y), *down = source.constScanLine(y + 1);
            for (int x = 1; x < w - 1; ++x)
                for (int ch = 0; ch < 3; ++ch) {
                    const float v = mid[x * 4 + ch] * (1 + 4 * p.sharpen)
                                    - p.sharpen * (mid[(x - 1) * 4 + ch] + mid[(x + 1) * 4 + ch] + up[x * 4 + ch] + down[x * 4 + ch]);
                    out[x * 4 + ch] = uchar(std::clamp(v, 0.0f, float(mid[x * 4 + 3])));
                }
        }
        });
    }
    if (p.unsharpAmount != 0) {
        // The shader's 7 x 7 taps, 0.75 sigma apart, read bilinearly. The
        // weights and the bilinear reads both separate by axis, so this is
        // a row pass then a column pass of 7 taps, with the same sums.
        const QImage source = image;
        const int w = image.width(), h = image.height();
        const float sigma = std::max(0.1f, p.unsharpRadius) * float(pixelScale);
        float weight[7], total1 = 0;
        for (int i = -3; i <= 3; ++i)
            total1 += weight[i + 3] = std::exp(-0.5f * 0.5625f * float(i * i));
        const float total = total1 * total1;
        // Where a tap lands along one axis: the two pixels and the blend.
        struct Tap { int a, b; float f; };
        auto tapAt = [](float pos, int size) {
            pos = std::clamp(pos - 0.5f, 0.0f, float(size - 1));
            const int a = int(pos);
            return Tap{a, std::min(a + 1, size - 1), pos - a};
        };
        std::vector<float> rows(size_t(w) * h * 3);
        // The row pass's taps depend only on x: worked out once per column
        // (per pixel of every row before), as the column pass does per row.
        std::vector<Tap> columnTaps(size_t(w) * 7);
        for (int x = 0; x < w; ++x)
            for (int i = -3; i <= 3; ++i)
                columnTaps[size_t(x) * 7 + size_t(i + 3)] = tapAt(x + 0.5f + i * 0.75f * sigma, w);
        parallelFor(h, qint64(w) * h * 7, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                const uchar *line = source.constScanLine(y);
                for (int x = 0; x < w; ++x) {
                    float sum[3] = {0, 0, 0};
                    for (int i = -3; i <= 3; ++i) {
                        const Tap t = columnTaps[size_t(x) * 7 + size_t(i + 3)];
                        for (int ch = 0; ch < 3; ++ch)
                            sum[ch] += weight[i + 3] * (line[t.a * 4 + ch] * (1 - t.f) + line[t.b * 4 + ch] * t.f);
                    }
                    float *out = &rows[(size_t(y) * w + x) * 3];
                    out[0] = sum[0];
                    out[1] = sum[1];
                    out[2] = sum[2];
                }
            }
        });
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        parallelFor(h, qint64(w) * h * 7, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *out = bits + y * stride;
            Tap taps[7];
            for (int j = -3; j <= 3; ++j)
                taps[j + 3] = tapAt(y + 0.5f + j * 0.75f * sigma, h);
            for (int x = 0; x < w; ++x) {
                float blurred[3] = {0, 0, 0};
                for (int j = 0; j < 7; ++j) {
                    const float *a = &rows[(size_t(taps[j].a) * w + x) * 3], *b = &rows[(size_t(taps[j].b) * w + x) * 3];
                    for (int ch = 0; ch < 3; ++ch)
                        blurred[ch] += weight[j] * (a[ch] * (1 - taps[j].f) + b[ch] * taps[j].f);
                }
                const uchar *mid = source.constScanLine(y) + x * 4;
                float diff[3];
                for (int ch = 0; ch < 3; ++ch)
                    diff[ch] = (mid[ch] - blurred[ch] / total) / 255.0f;
                if (std::abs(luma(diff[0], diff[1], diff[2])) <= p.unsharpThreshold)
                    continue;
                for (int ch = 0; ch < 3; ++ch)
                    out[x * 4 + ch] = uchar(std::clamp(mid[ch] + diff[ch] * 255.0f * p.unsharpAmount, 0.0f, float(mid[3])));
            }
        }
        });
    }
    if (p.key) {
        const float kr = p.keyColor.redF(), kg = p.keyColor.greenF(), kb = p.keyColor.blueF();
        const float kcb = -0.1146f * kr - 0.3854f * kg + 0.5f * kb, kcr = 0.5f * kr - 0.4542f * kg - 0.0458f * kb;
        uchar *bits = image.bits();
        const qsizetype stride = image.bytesPerLine();
        const int w = image.width();
        parallelFor(image.height(), qint64(w) * image.height(), [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            uchar *px = bits + y * stride;
            for (int x = 0; x < w; ++x, px += 4) {
                const float a = px[3] / 255.0f;
                if (a <= 0)
                    continue;
                const float r = px[0] / 255.0f / a, g = px[1] / 255.0f / a, b = px[2] / 255.0f / a;
                const float cb = -0.1146f * r - 0.3854f * g + 0.5f * b, cr = 0.5f * r - 0.4542f * g - 0.0458f * b;
                const float d = std::hypot(cb - kcb, cr - kcr) * 2;
                const float keep = smooth(p.keyTolerance, p.keyTolerance + std::max(0.001f, p.keySoftness), d);
                const float na = a * keep;
                // Spill: pull the key's strongest channel down toward the others.
                float rgb[3] = {r, g, b};
                const int dominant = kg >= kr && kg >= kb ? 1 : kb >= kr ? 2 : 0;
                const float limit = std::max(rgb[(dominant + 1) % 3], rgb[(dominant + 2) % 3]);
                rgb[dominant] -= std::max(0.0f, rgb[dominant] - limit) * p.keySpill;
                px[0] = uchar(std::clamp(rgb[0] * na, 0.0f, 1.0f) * 255);
                px[1] = uchar(std::clamp(rgb[1] * na, 0.0f, 1.0f) * 255);
                px[2] = uchar(std::clamp(rgb[2] * na, 0.0f, 1.0f) * 255);
                px[3] = uchar(na * 255);
            }
        }
        });
    }
}

// A float plane blurred with a box of `radius` pixels each way, rows then
// columns (running sums, so any radius costs the same).
static void boxBlur(std::vector<float> &plane, int w, int h, int radius)
{
    if (radius < 1 || w < 2 || h < 2)
        return;
    // Rows, then columns, each side by side over the cores (one core, with
    // the column pass striding through memory, before).
    auto pass = [&](int count, int length, auto at) {
        parallelFor(count, qint64(count) * length, [&](int first, int last) {
            std::vector<float> line(static_cast<size_t>(length));
            for (int i = first; i < last; ++i) {
                double sum = 0;
                for (int k = -radius; k <= radius; ++k)
                    sum += at(i, std::clamp(k, 0, length - 1));
                for (int j = 0; j < length; ++j) {
                    line[size_t(j)] = float(sum / (2 * radius + 1));
                    sum += at(i, std::min(j + radius + 1, length - 1)) - at(i, std::max(j - radius, 0));
                }
                for (int j = 0; j < length; ++j)
                    at(i, j) = line[size_t(j)];
            }
        });
    };
    pass(h, w, [&](int y, int x) -> float & { return plane[size_t(y) * w + x]; });
    pass(w, h, [&](int x, int y) -> float & { return plane[size_t(y) * w + x]; });
}

// HSL Secondary > Refine: grades the layer's source three ways (in full,
// without the secondary, and to its key), denoises and blurs the key, mixes
// the two grades by it, and leaves the layer an Image with nothing else to
// grade. Denoise blurs a little and pulls the key back to hard, so specks
// drop out and pinholes fill; Blur softens its edge.
// OpenFX plug-ins run on the CPU over the clip's picture, in their order,
// before the built-in effects (which then grade and move the result).
static void applyOpenFx(Layer &layer, const Clip &clip, double time, double fps)
{
    QVector<const Effect *> plugins;
    for (const Effect &e : clip.effects)
        if (e.enabled && ofx::isPlugin(e.type))
            plugins.append(&e);
    if (plugins.isEmpty() || layer.silhouette || layer.kind == Layer::Solid || layer.kind == Layer::Transition)
        return;
    QSize pixels = layer.kind == Layer::Frame && layer.frame ? layer.frame->display
                   : layer.kind == Layer::Image                ? layer.image.size()
                                                               : layer.size.toSize();
    pixels = pixels.boundedTo(QSize(4096, 4096)).expandedTo(QSize(1, 1));
    QImage picture = sourceImage(layer, pixels);
    if (picture.isNull())
        return;
    if (layer.source.active())
        processSource(picture, layer.source, 1.0);
    picture = picture.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    bool changed = false;
    for (const Effect *e : plugins)
        changed |= ofx::render(*e, picture, time, fps);
    if (!changed)
        return;
    layer.kind = Layer::Image;
    layer.image = picture;
    layer.frame.reset();
    layer.nested.reset();
    layer.source = {};
}

static void refineKey(Layer &layer)
{
    const Layer::KeyRefine refine = layer.keyRefine;
    layer.keyRefine = {};
    if (layer.silhouette || layer.kind == Layer::Solid || layer.kind == Layer::Transition)
        return;
    QSize pixels = layer.kind == Layer::Frame && layer.frame ? layer.frame->display
                   : layer.kind == Layer::Image                ? layer.image.size()
                                                               : layer.size.toSize();
    pixels = pixels.boundedTo(QSize(4096, 4096)).expandedTo(QSize(1, 1));
    QImage source = sourceImage(layer, pixels);
    if (source.isNull())
        return;
    if (layer.source.active())
        processSource(source, layer.source, 1.0);
    source = source.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    QImage inside = source, without = source, key = source;
    Compositor::grade(inside, refine.inside);
    Compositor::grade(without, refine.without);
    Compositor::grade(key, refine.key);
    const int w = source.width(), h = source.height();
    std::vector<float> matte(size_t(w) * h);
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *p = key.constScanLine(y);
            for (int x = 0; x < w; ++x) {
                const int a = p[x * 4 + 3];
                matte[size_t(y) * w + x] = a > 0 ? std::min(1.0f, p[x * 4] / float(a)) : 0.0f;
            }
        }
    });
    const int size = std::max(w, h);
    if (refine.denoise > 0) {
        boxBlur(matte, w, h, std::max(1, int(std::lround(refine.denoise * size * 0.004))));
        const float t = 0.3f * refine.denoise;
        for (float &v : matte)
            v = std::clamp((v - t) / std::max(0.05f, 1 - 2 * t), 0.0f, 1.0f);
    }
    if (refine.blur > 0) {
        const int radius = std::max(1, int(std::lround(refine.blur * size * 0.04 / 1.7)));
        for (int i = 0; i < 3; ++i) // three boxes: close to a Gaussian
            boxBlur(matte, w, h, radius);
    }
    // A Lumetri mask still keeps the whole grade inside it.
    QImage cover;
    const Layer::ColorMask &m = layer.colorMask;
    if (m.shape > 0) {
        Layer::ColorMask sized = m;
        sized.layerSize = layer.size;
        cover = layerfx::maskCoverage(sized, source.size()); // inverted and faded already
    }
    QImage out(source.size(), QImage::Format_RGBA8888_Premultiplied);
    parallelFor(h, qint64(w) * h, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const uchar *a = without.constScanLine(y), *b = inside.constScanLine(y), *o = source.constScanLine(y);
            const uchar *c = cover.isNull() ? nullptr : cover.constScanLine(y);
            uchar *d = out.scanLine(y);
            for (int x = 0; x < w; ++x) {
                const float k = matte[size_t(y) * w + x];
                float t = 1;
                if (c)
                    t = c[x] / 255.0f;
                float graded[3];
                for (int ch = 0; ch < 3; ++ch)
                    graded[ch] = a[x * 4 + ch] + (b[x * 4 + ch] - a[x * 4 + ch]) * k;
                // The key previews, on the refined key.
                const float alpha = o[x * 4 + 3];
                if (refine.preview == 1) {
                    const float gray = 0.2126f * graded[0] + 0.7152f * graded[1] + 0.0722f * graded[2];
                    for (float &v : graded)
                        v = gray + (v - gray) * k;
                } else if (refine.preview == 2) {
                    for (float &v : graded)
                        v *= k;
                } else if (refine.preview == 3) {
                    for (float &v : graded)
                        v = k * alpha;
                }
                for (int ch = 0; ch < 3; ++ch)
                    d[x * 4 + ch] = uchar(std::clamp(std::lround(o[x * 4 + ch] + (graded[ch] - o[x * 4 + ch]) * t), 0L, 255L));
                d[x * 4 + 3] = o[x * 4 + 3];
            }
        }
    });
    layer.kind = Layer::Image;
    layer.image = out;
    layer.frame.reset();
    layer.nested.reset();
    layer.source = {};
    layer.color = {};
    layer.colorMask = {};
    layer.toneMap = {};
}

// The grade's numbers leave every color as it is (a Lumetri, Levels,
// Hue/Saturation or Brightness left at its defaults): each step of
// gradePixel() is then the identity up to float rounding, which the
// 8-bit result never shows (neutralGradeLeavesEveryPixel).
static bool neutralGrade(const ColorParams &c)
{
    return c.exposure == 0 && c.contrast == 0 && c.highlights == 0 && c.shadows == 0 && c.whites == 0 && c.blacks == 0
           && c.temperature == 0 && c.tint == 0 && c.saturation == 100 && c.vibrance == 0 && c.bw == 0 && c.invert == 0
           && c.tintAmount <= 0 && c.brightness == 0 && std::abs(c.gamma - 1) <= 1e-4f && !c.lut && c.vignette == 0
           && c.styleVig == 0;
}

// The grade over a picture's rows: its numbers, its table, the vignettes.
template <typename T, typename Spread, typename Gather>
static void gradeRows(QImage &image, const ColorParams &color, bool premultiplied, Spread &&spread, Gather &&gather)
{
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    const int width = image.width(), height = image.height();
    const float aspect = float(width) / std::max(1, height);
    parallelFor(height, qint64(width) * height, [&](int first, int last) {
        alignas(32) float r[kGradeRun], g[kGradeRun], b[kGradeRun], a[kGradeRun];
        for (int y = first; y < last; ++y) {
            T *row = reinterpret_cast<T *>(bits + y * stride);
            const float v = (y + 0.5f) / height;
            for (int x = 0; x < width; x += kGradeRun) {
                T *p = row + x * 4;
                const int n = std::min(kGradeRun, width - x);
                spread(p, r, g, b, a, n, premultiplied);
                gradePixels(r, g, b, n, color);
                if (color.lut)
                    for (int i = 0; i < n; ++i)
                        if (a[i] > 0)
                            color.lut->apply(r[i], g[i], b[i]);
                if (color.lut || color.vignette != 0 || color.styleVig != 0)
                    for (int i = 0; i < n; ++i) {
                        const float u = (x + i + 0.5f) / width;
                        const float k = vignetteFactor(u, v, color, aspect);
                        r[i] = std::clamp(r[i] * k, 0.0f, 1.0f);
                        g[i] = std::clamp(g[i] * k, 0.0f, 1.0f);
                        b[i] = std::clamp(b[i] * k, 0.0f, 1.0f);
                        styleVignette(u, v, color, aspect, r[i], g[i], b[i]);
                    }
                gather(p, r, g, b, a, n, premultiplied);
            }
        }
    });
}

void Compositor::grade(QImage &image, const ColorParams &color)
{
    const bool premultiplied = image.format() == QImage::Format_RGBA8888_Premultiplied;
    if (image.format() != QImage::Format_RGBA8888 && !premultiplied)
        image = image.convertToFormat(QImage::Format_RGBA8888);
    // Nothing to change: the pass over every pixel (12 ms a 1080p frame)
    // is skipped, the conversion above kept so the picture is the same.
    if (neutralGrade(color))
        return;
    gradeRows<uchar>(image, color, premultiplied, spread8, gather8);
}

void Compositor::gradeDeep(QImage &image, const ColorParams &color)
{
    if (image.format() != QImage::Format_RGBA64_Premultiplied)
        image = std::move(image).convertToFormat(QImage::Format_RGBA64_Premultiplied);
    if (neutralGrade(color))
        return;
    gradeRows<quint16>(image, color, true, spread16, gather16);
}

// QPainter has the separable modes; the rest draw Normal in the software
// renderer and exactly on the GPU.
static const QHash<int, QPainter::CompositionMode> &blendModes()
{
    static const QHash<int, QPainter::CompositionMode> modes{
        {effects::Darken, QPainter::CompositionMode_Darken}, {effects::Multiply, QPainter::CompositionMode_Multiply},
        {effects::ColorBurn, QPainter::CompositionMode_ColorBurn}, {effects::Lighten, QPainter::CompositionMode_Lighten},
        {effects::Screen, QPainter::CompositionMode_Screen}, {effects::ColorDodge, QPainter::CompositionMode_ColorDodge},
        {effects::LinearDodge, QPainter::CompositionMode_Plus}, {effects::Overlay, QPainter::CompositionMode_Overlay},
        {effects::SoftLight, QPainter::CompositionMode_SoftLight}, {effects::HardLight, QPainter::CompositionMode_HardLight},
        {effects::Difference, QPainter::CompositionMode_Difference}, {effects::Exclusion, QPainter::CompositionMode_Exclusion}};
    return modes;
}

// A layer the 16-bit HDR path draws itself: a picture or solid moved,
// cropped, masked, faded, blended and graded. Anything with the 8-bit
// passes (source effects, stylize, blurs, layer effects, Lumetri masks,
// motion blur, transitions, track mattes) is drawn alone in SDR, as the
// monitors would show it, and lifted in at graphics white.
static bool hdrNative(const Layer &layer)
{
    return (layer.kind == Layer::Frame || layer.kind == Layer::Image || layer.kind == Layer::Solid || layer.kind == Layer::Nested)
        && !layer.source.active() && layer.styles.isEmpty() && !layer.silhouette && layer.pad <= 0 && layer.fx.isEmpty()
        && layer.blur <= 0.5 && layer.colorMask.shape <= 0 && layer.motionSamples.isEmpty() && !layer.matte
        // The HDR pass clips masks hard: feathered, partly opaque, or multi-mask
        // setups with soft/faded masks go through the pass that composites them.
        && (layer.maskShape <= 0
            || (layer.maskFeather <= 0 && layer.maskOpacity >= 0.999
                && std::all_of(layer.maskMore.begin(), layer.maskMore.end(),
                               [](const layerfx::Pass::Mask &m) { return m.feather <= 0 && m.opacity >= 0.999; })));
}

// A layer's opacity mask as a path in the rect it's drawn into: the first
// mask, then the others joined by their Mask Blend Mode, with roundness
// (the HDR and SDR software paths share it).
static QPainterPath layerMaskPath(const Layer &layer, const QRectF &rect)
{
    const QRectF box(rect.x() + layer.maskRect.x() * rect.width(), rect.y() + layer.maskRect.y() * rect.height(),
                     layer.maskRect.width() * rect.width(), layer.maskRect.height() * rect.height());
    QPainterPath maskShape = maskshape::path(layer.maskShape, box, layer.maskRotation, layer.maskExpansion, layer.maskPoints, layer.maskHandles,
                                             layer.maskRoundness);
    QPainterPath all;
    all.addRect(rect.adjusted(-1, -1, 1, 1));
    if (layer.maskInvert)
        maskShape = all.subtracted(maskShape);
    for (const layerfx::Pass::Mask &other : layer.maskMore) {
        const QRectF otherBox(rect.x() + other.rect.x() * rect.width(), rect.y() + other.rect.y() * rect.height(),
                              other.rect.width() * rect.width(), other.rect.height() * rect.height());
        QPainterPath shape = maskshape::path(other.shape, otherBox, other.rotation, other.expansion, other.points, other.handles,
                                             other.roundness);
        if (other.invert)
            shape = all.subtracted(shape);
        switch (other.blend) {
        case maskshape::Subtract: maskShape = maskShape.subtracted(shape); break;
        case maskshape::Intersect: maskShape = maskShape.intersected(shape); break;
        case maskshape::Difference: maskShape = maskShape.subtracted(shape).united(shape.subtracted(maskShape)); break;
        default: maskShape = maskShape.united(shape); break;
        }
    }
    return maskShape;
}

// Whether a layer's 16-bit picture is decoded video (opaque) that lands on
// the frame's own pixels one to one, plainly on top.
static bool coversFrame(const Layer &layer, const QImage &source, QSize size, double sx, double sy)
{
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-3; };
    return layer.kind == Layer::Frame && layer.frame && layer.frame->format != VideoFrame::RGBA && layer.frame->format != VideoFrame::RGBA64
        && layer.blend == 0 && layer.opacity >= 1 && layer.maskShape <= 0 && layer.crop.isNull() && layer.rotation == 0
        && source.size() == size && (source.format() == QImage::Format_RGBA64 || source.format() == QImage::Format_RGBA64_Premultiplied)
        && near(layer.size.width() * sx, size.width()) && near(layer.size.height() * sy, size.height())
        && near(layer.center.x() * sx, size.width() / 2.0) && near(layer.center.y() * sy, size.height() / 2.0);
}

QImage Compositor::flattenHdr(const FrameLayers &frame, QSize size)
{
    const int working = frame.working;
    QImage image(size, QImage::Format_RGBA64_Premultiplied);
    image.fill(frame.transparent ? Qt::transparent : Qt::black);
    QPainter painter(&image);
    const double sx = double(size.width()) / qMax(1, frame.width);
    const double sy = double(size.height()) / qMax(1, frame.height);
    for (const Layer &layer : frame.layers) {
        if (paintStopped())
            break;
        const QPainter::CompositionMode mode = blendModes().value(layer.blend, QPainter::CompositionMode_SourceOver);
        // A graded SDR layer stays 16 bits too (gradeDeep below): through
        // flatten() a Lumetri grade left a 16-bit export with 8.
        const bool deepSdr = !working &&
            ((layer.kind == Layer::Frame && layer.frame && layer.frame->transfer == VideoFrame::Sdr)
             || layer.kind == Layer::Image || layer.kind == Layer::Solid);
        if (!hdrNative(layer) || (!working && !deepSdr)) {
            FrameLayers alone = frame;
            alone.layers = {layer};
            alone.layers.front().blend = 0;
            alone.working = 0;
            alone.transparent = true;
            alone.before.reset();
            painter.save();
            painter.setCompositionMode(layer.kind == Layer::Transition ? QPainter::CompositionMode_SourceOver : mode);
            const QImage flat = flatten(alone, size);
            painter.drawImage(0, 0, working ? hdrsoft::sdrToWorking(flat, working, false, frame.toneMap) : flat);
            painter.restore();
            continue;
        }
        painter.save();
        painter.setCompositionMode(mode);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setOpacity(layer.opacity * (layer.maskShape > 0 ? layer.maskOpacity : 1.0));
        painter.scale(sx, sy);
        painter.translate(layer.center + layer.anchor);
        painter.rotate(layer.rotation);
        painter.translate(-layer.anchor);
        const QRectF rect(-layer.size.width() / 2, -layer.size.height() / 2, layer.size.width(), layer.size.height());
        if (layer.kind == Layer::Solid) {
            painter.fillRect(rect, working ? hdrsoft::colorToWorking(layer.solid, working, frame.toneMap) : layer.solid);
            painter.restore();
            continue;
        }
        const QSize pixels = QSizeF(layer.size.width() * sx, layer.size.height() * sy).toSize().expandedTo(QSize(1, 1));
        QImage source;
        if (layer.kind == Layer::Frame && layer.frame)
            source = !working ? layer.frame->toSignal(pixels)
                     : frame.toneMap.inverseGraphics && layer.frame->transfer == VideoFrame::Sdr
                         ? hdrsoft::sdrToWorking(layer.frame->toSignal(pixels), working, false, frame.toneMap)
                         : hdrsoft::frameToWorking(*layer.frame, pixels, working, layer.toneMap);
        else if (layer.kind == Layer::Image && !layer.image.isNull())
            source = working ? hdrsoft::sdrToWorking(layer.image, working, true, frame.toneMap) : layer.image;
        else if (layer.kind == Layer::Nested && layer.nested) {
            FrameLayers nested = *layer.nested;
            nested.working = working;
            source = flattenHdr(nested, pixels);
        }
        if (source.isNull()) {
            painter.restore();
            continue;
        }
        if (layer.color.active && working)
            hdrsoft::grade(source, layer.color, working);
        else if (layer.color.active)
            gradeDeep(source, layer.color);
        if (!layer.crop.isNull())
            painter.setClipRect(rect.adjusted(rect.width() * layer.crop.left(), rect.height() * layer.crop.top(),
                                              -rect.width() * layer.crop.right(), -rect.height() * layer.crop.bottom()),
                                Qt::IntersectClip);
        if (layer.maskShape > 0)
            painter.setClipPath(layerMaskPath(layer, rect), Qt::IntersectClip);
        else if (coversFrame(layer, source, size, sx, sy)) {
            // The clip is the whole picture, pixel for pixel (most frames of
            // most sequences): it's taken as it is, and what's under it goes.
            painter.restore();
            painter.end();
            if (source.format() != QImage::Format_RGBA64_Premultiplied)
                source.reinterpretAsFormat(QImage::Format_RGBA64_Premultiplied); // opaque: the same either way
            image = std::move(source);
            painter.begin(&image);
            continue;
        }
        painter.drawImage(rect, source);
        painter.restore();
    }
    painter.end();
    return image;
}

QImage Compositor::flatten(const FrameLayers &frame, QSize size)
{
    // Memoize shared nested FrameLayers within one top-level flatten() call so
    // stacked partial-opacity/masked adjustment layers avoid 2^K re-renders.
    struct FlattenCacheGuard {
        FlattenNestedCache local;
        FlattenNestedCache *previous = nullptr;
        FlattenCacheGuard()
            : previous(t_flattenCache)
        {
            if (!t_flattenCache)
                t_flattenCache = &local;
        }
        ~FlattenCacheGuard() { t_flattenCache = previous; }
    } cacheGuard;
    // An HDR sequence composites in its working space and is tone-mapped
    // once, as the GPU renderer does.
    if (frame.working > 0) {
        QImage sdr = hdrsoft::toOutput(flattenHdr(frame, size), frame.working, 0, frame.toneMap);
        return sdr.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(frame.transparent ? Qt::transparent : Qt::black);
    QPainter painter(&image);
    const double sx = double(size.width()) / qMax(1, frame.width);
    const double sy = double(size.height()) / qMax(1, frame.height);
    const QHash<int, QPainter::CompositionMode> &modes = blendModes();

    // The last picture several layers show (Layer::samePicture), finished
    // but for where it goes.
    struct {
        std::optional<Layer> of;
        QImage picture;
        QRectF rect;
    } shown;
    const auto showsSame = [](const Layer &a, const Layer &b) {
        return a.samePicture && a.samePicture == b.samePicture && a.kind == b.kind && a.frame == b.frame && a.nested == b.nested
            && a.image.cacheKey() == b.image.cacheKey() && a.size == b.size && a.silhouette == b.silhouette && a.silhouetteColor == b.silhouetteColor
            && a.blur == b.blur && a.blurAngle == b.blurAngle && a.pad == b.pad && a.crop == b.crop && a.maskShape == b.maskShape
            && a.color.active == b.color.active && a.styles.constData() == b.styles.constData() && a.fx.constData() == b.fx.constData();
    };

    // Draws one layer with `p`, which is set to the layer's opacity; the
    // caller has picked the blend mode.
    auto drawLayer = [&](QPainter &p, const Layer &layer) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        // Mask Feather and Mask Opacity: a soft mask is multiplied into the
        // picture (the masked area at the mask's opacity, the edge feathered);
        // a plain hard mask clips.
        const bool softMask = layer.maskShape > 0
            && (layer.maskFeather > 0 || layer.maskOpacity < 0.999
                || std::any_of(layer.maskMore.begin(), layer.maskMore.end(),
                               [](const layerfx::Pass::Mask &m) { return m.feather > 0 || m.opacity < 0.999; }));
        p.setOpacity(layer.opacity);
        if (layer.kind == Layer::Solid && !softMask && layer.maskShape <= 0 && layer.crop.isNull()) {
            p.scale(sx, sy);
            p.translate(layer.center + layer.anchor);
            p.rotate(layer.rotation);
            p.translate(-layer.anchor);
            p.fillRect(QRectF(-layer.size.width() / 2, -layer.size.height() / 2, layer.size.width(), layer.size.height()), layer.solid);
            return;
        }
        const auto place = [&](const QImage &picture, const QRectF &rect) {
            p.save();
            p.scale(sx, sy);
            p.translate(layer.center + layer.anchor);
            p.rotate(layer.rotation);
            p.translate(-layer.anchor);
            p.drawImage(rect, picture);
            p.restore();
        };
        if (shown.of && showsSame(*shown.of, layer))
            return place(shown.picture, shown.rect);
        const QSize pixels = QSizeF(layer.size.width() * sx, layer.size.height() * sy).toSize().expandedTo(QSize(1, 1));
        QImage source;
        if (layer.kind == Layer::Solid) {
            source = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
            source.fill(layer.solid);
        } else {
            source = sourceImage(layer, pixels);
        }
        if (source.isNull())
            return;
        if (layer.source.active()) {
            const double native = layer.kind == Layer::Frame && layer.frame ? double(layer.frame->display.width()) : double(source.width());
            processSource(source, layer.source, source.width() / std::max(1.0, native));
        }
        if (layer.color.active && !layer.silhouette) {
            if (layer.colorMask.shape > 0) {
                // A Lumetri mask: graded inside, as it was outside.
                const QImage before = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                grade(source, layer.color);
                source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                Layer::ColorMask m = layer.colorMask;
                m.layerSize = layer.size;
                const QImage cover = layerfx::maskCoverage(m, source.size()); // inverted and faded already
                uchar *bits = source.bits();
                const qsizetype stride = source.bytesPerLine();
                const int w = source.width();
                parallelFor(source.height(), qint64(w) * source.height(), [&](int first, int last) {
                for (int y = first; y < last; ++y) {
                    QRgb *out = reinterpret_cast<QRgb *>(bits + y * stride);
                    const QRgb *in = reinterpret_cast<const QRgb *>(before.constScanLine(y));
                    const uchar *c = cover.constScanLine(y);
                    for (int x = 0; x < w; ++x) {
                        const int t = c[x];
                        if (t == 0) {
                            out[x] = in[x];
                        } else if (t < 255) {
                            const int inv = 255 - t;
                            out[x] = qRgba((qRed(in[x]) * inv + qRed(out[x]) * t + 127) / 255,
                                           (qGreen(in[x]) * inv + qGreen(out[x]) * t + 127) / 255,
                                           (qBlue(in[x]) * inv + qBlue(out[x]) * t + 127) / 255,
                                           qAlpha(in[x]));
                        }
                    }
                }
                });
            } else {
                grade(source, layer.color);
            }
        }
        // Shadows too, so they take the shape the stylize passes leave.
        if (!layer.styles.isEmpty())
            stylize::apply(source, layer.styles);
        const QRectF rect(-layer.size.width() / 2, -layer.size.height() / 2, layer.size.width(), layer.size.height());
        // The opacity mask in layer coordinates; software masks are
        // hard-edged, the GPU feathers them.
        QPainterPath maskShape;
        if (layer.maskShape > 0)
            maskShape = layerMaskPath(layer, rect);
        // Crop (hard) and the mask (feathered, at its opacity) multiplied
        // into `picture`, which covers `rect`.
        auto maskInto = [&](QImage &picture, bool withCrop) {
            const double kx = picture.width() / std::max(1e-9, rect.width()), ky = picture.height() / std::max(1e-9, rect.height());
            if (withCrop && !layer.crop.isNull()) {
                QImage cropKeep(picture.size(), QImage::Format_ARGB32_Premultiplied);
                cropKeep.fill(Qt::transparent);
                QPainter kp(&cropKeep);
                kp.scale(kx, ky);
                kp.translate(-rect.topLeft());
                kp.fillRect(rect.adjusted(rect.width() * layer.crop.left(), rect.height() * layer.crop.top(),
                                          -rect.width() * layer.crop.right(), -rect.height() * layer.crop.bottom()),
                            Qt::white);
                kp.end();
                QPainter sp(&picture);
                sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                sp.drawImage(0, 0, cropKeep);
            }
            if (layer.maskShape <= 0)
                return;
            if (softMask) {
                // Use layerfx::maskCoverage for 100% parity with GPU: blurs
                // BEFORE inverting (so inverted feathered masks never darken
                // the frame borders) and honors every mask's own feather,
                // opacity, and blend mode.
                layerfx::Pass::Mask all;
                all.shape = layer.maskShape;
                all.rect = layer.maskRect;
                all.rotation = layer.maskRotation;
                all.roundness = layer.maskRoundness;
                all.expansion = layer.maskExpansion;
                all.feather = layer.maskFeather;
                all.opacity = layer.maskOpacity;
                all.invert = layer.maskInvert;
                all.points = layer.maskPoints;
                all.handles = layer.maskHandles;
                all.layerSize = layer.size;
                all.more = layer.maskMore;
                const QImage cover = layerfx::maskCoverage(all, picture.size());
                if (picture.format() != QImage::Format_ARGB32_Premultiplied)
                    picture = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                const int w = picture.width(), h = picture.height();
                for (int y = 0; y < h; ++y) {
                    QRgb *dst = reinterpret_cast<QRgb *>(picture.scanLine(y));
                    const uchar *c = cover.constScanLine(y);
                    for (int x = 0; x < w; ++x) {
                        const uint a = c[x];
                        if (a == 255)
                            continue;
                        if (a == 0) {
                            dst[x] = 0;
                            continue;
                        }
                        const QRgb px = dst[x];
                        const uint r = (qRed(px) * a + 127) / 255;
                        const uint g = (qGreen(px) * a + 127) / 255;
                        const uint b = (qBlue(px) * a + 127) / 255;
                        const uint pa = (qAlpha(px) * a + 127) / 255;
                        dst[x] = qRgba(int(r), int(g), int(b), int(pa));
                    }
                }
                return;
            }
            QImage keep(picture.size(), QImage::Format_ARGB32_Premultiplied);
            keep.fill(Qt::transparent);
            {
                QPainter kp(&keep);
                kp.setRenderHint(QPainter::Antialiasing);
                kp.scale(kx, ky);
                kp.translate(-rect.topLeft());
                kp.fillPath(maskShape, Qt::white);
            }
            QPainter sp(&picture);
            sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            sp.drawImage(0, 0, keep);
        };
        QRectF drawRect = rect;
        if (layer.silhouette || layer.pad > 0 || !layer.fx.isEmpty()) {
            // Crop and mask go into the picture itself here, before the
            // blur spreads it into the padding or a layer effect moves it,
            // as the GPU's source pass does.
            source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (!layer.crop.isNull() || layer.maskShape > 0)
                maskInto(source, true);
            if (layer.silhouette) {
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                sp.fillRect(source.rect(), layer.silhouetteColor);
            }
            if (layer.pad > 0) {
                const int px = int(std::ceil(layer.pad * source.width() / std::max(1.0, rect.width())));
                const int py = int(std::ceil(layer.pad * source.height() / std::max(1.0, rect.height())));
                QImage padded(source.width() + 2 * px, source.height() + 2 * py, QImage::Format_ARGB32_Premultiplied);
                padded.fill(Qt::transparent);
                QPainter pp(&padded);
                pp.drawImage(px, py, source);
                pp.end();
                drawRect = rect.adjusted(-px * rect.width() / source.width(), -py * rect.height() / source.height(),
                                         px * rect.width() / source.width(), py * rect.height() / source.height());
                source = padded;
            }
        }
        // Passes placed before the blur (Particles under a Gaussian Blur).
        const int blurAt = layer.blur > 0.5 ? std::clamp(layer.blurAfter, 0, int(layer.fx.size())) : 0;
        if (blurAt > 0) {
            layerfx::apply(source, layer.fx.mid(0, blurAt));
            if (layer.silhouette) {
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                sp.fillRect(source.rect(), layer.silhouetteColor);
            }
        }
        if (layer.blur > 0.5 && layer.blurAngle < 0) {
            // Blurriness is in sequence pixels; the picture may be larger
            // or smaller than it's drawn, so the sigma follows its pixels.
            // Very wide blurs work on a smaller copy to stay fast.
            const double perUnit = source.width() / qMax(1.0, drawRect.width());
            double sigma = layer.blur / 3 * perUnit;
            const double shrink = qMax(1.0, sigma / 4);
            if (shrink > 1.5) {
                const QSize full = source.size();
                source = source.scaled((QSizeF(full) / shrink).toSize().expandedTo(QSize(1, 1)), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
                gaussianBlur(source, sigma / shrink);
                source = source.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            } else {
                gaussianBlur(source, sigma);
            }
        } else if (layer.blur > 0.5) {
            // Directional Blur: a box downscale along any angle is close
            // enough for the software path.
            const double factor = qMax(1.0, layer.blur * sx / 2);
            const QSize scaledDown = (QSizeF(source.size()) / factor).toSize().expandedTo(QSize(1, 1));
            source = source.scaled(scaledDown, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .scaled(source.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        if (layer.fx.size() > blurAt) {
            layerfx::apply(source, blurAt > 0 ? layer.fx.mid(blurAt) : layer.fx);
            if (layer.silhouette) {
                QPainter sp(&source);
                sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                sp.fillRect(source.rect(), layer.silhouetteColor);
            }
        }
        if (layer.samePicture && !layer.fx.isEmpty()) { // its crop and masks are in the picture
            shown = {layer, source, drawRect};
            return place(source, drawRect);
        }
        p.save();
        p.scale(sx, sy);
        p.translate(layer.center + layer.anchor);
        p.rotate(layer.rotation);
        p.translate(-layer.anchor);
        if (!(layer.silhouette || layer.pad > 0 || !layer.fx.isEmpty())) {
            if (!layer.crop.isNull())
                p.setClipRect(rect.adjusted(rect.width() * layer.crop.left(), rect.height() * layer.crop.top(),
                                            -rect.width() * layer.crop.right(), -rect.height() * layer.crop.bottom()),
                              Qt::IntersectClip);
            if (layer.maskShape > 0 && !softMask)
                p.setClipPath(maskShape, Qt::IntersectClip);
        }
        if (softMask && !(layer.silhouette || layer.pad > 0 || !layer.fx.isEmpty())) {
            source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            maskInto(source, false);
        }
        p.drawImage(drawRect, source);
        p.restore();
    };

    for (const Layer &drawn : frame.layers) {
        if (paintStopped())
            break;
        // A motion-blurred layer draws as the average of its samples.
        Layer blurred;
        if (!drawn.motionSamples.isEmpty())
            blurred = motionblur::flattened(drawn, frame, size);
        const Layer &layer = drawn.motionSamples.isEmpty() ? drawn : blurred;
        if (layer.kind == Layer::Transition) {
            // Both sides drawn alone, then mixed pixel by pixel.
            const QImage from = layer.from ? flatten(*layer.from, size) : QImage();
            const QImage to = layer.to ? flatten(*layer.to, size) : QImage();
            if (!from.isNull() && !to.isNull()) {
                painter.save();
                painter.setOpacity(layer.opacity);
                painter.drawImage(0, 0, transitions::render(from, to, layer.transition, QSizeF(frame.width, frame.height)));
                painter.restore();
            }
            continue;
        }
        if (!layer.matte) {
            painter.save();
            painter.setCompositionMode(modes.value(layer.blend, QPainter::CompositionMode_SourceOver));
            drawLayer(painter, layer);
            painter.restore();
            continue;
        }
        // Track Matte Key: the layer alone, cut by the matte's alpha or
        // luma, then blended in.
        QImage alone(size, QImage::Format_ARGB32_Premultiplied);
        alone.fill(Qt::transparent);
        {
            QPainter p(&alone);
            drawLayer(p, layer);
        }
        const QImage matte = flatten(*layer.matte, size).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        // Rows side by side, integer math with an 8-bit key (a float multiply
        // per channel on one core before).
        uchar *const aloneBits = alone.bits();
        const qsizetype aloneStride = alone.bytesPerLine();
        const bool byLuma = layer.matteLuma, invert = layer.matteInvert;
        parallelFor(size.height(), qint64(size.width()) * size.height(), [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                QRgb *px = reinterpret_cast<QRgb *>(aloneBits + y * aloneStride);
                const QRgb *m = reinterpret_cast<const QRgb *>(matte.constScanLine(y));
                for (int x = 0; x < size.width(); ++x) {
                    int k = byLuma ? int(luma(qRed(m[x]), qGreen(m[x]), qBlue(m[x])) + 0.5f) : qAlpha(m[x]);
                    k = std::clamp(invert ? 255 - k : k, 0, 255);
                    const QRgb c = px[x];
                    auto scaled = [k](int v) { return (v * k + 127) / 255; };
                    px[x] = qRgba(scaled(qRed(c)), scaled(qGreen(c)), scaled(qBlue(c)), scaled(qAlpha(c)));
                }
            }
        });
        painter.save();
        painter.setCompositionMode(modes.value(layer.blend, QPainter::CompositionMode_SourceOver));
        painter.drawImage(0, 0, alone);
        painter.restore();
    }
    return image;
}

void gradeColor(float &r, float &g, float &b, const ColorParams &c)
{
    gradePixel(r, g, b, c);
}

void gradeColors(float *r, float *g, float *b, int n, const ColorParams &c)
{
    gradePixels(r, g, b, n, c);
}

float colorVignette(float u, float v, const ColorParams &c, float aspect)
{
    return vignetteFactor(u, v, c, aspect);
}

int shutterSamples(double sourceFps, double sequenceFps, double speed, double angle)
{
    if (sourceFps <= 0 || sequenceFps <= 0 || speed <= 0)
        return 1;
    const double perFrame = sourceFps * speed / sequenceFps;
    if (perFrame < 1.5)
        return 1;
    return std::clamp(int(std::floor(perFrame * std::clamp(angle, 0.0, 360.0) / 360.0 + 0.5)), 1, 16);
}

QGradientStops gradientStops(const QString &stops, const QColor &start, const QColor &end)
{
    QGradientStops out;
    for (const QStringView part : QStringView(stops).split(u';', Qt::SkipEmptyParts)) {
        const qsizetype colon = part.indexOf(u':');
        if (colon <= 0)
            continue;
        bool ok = false;
        const double at = part.left(colon).toDouble(&ok);
        const QColor color = QColor::fromString(part.mid(colon + 1).trimmed());
        if (ok && color.isValid())
            out.append({std::clamp(at, 0.0, 1.0), color});
    }
    if (out.size() < 2)
        return {{0.0, start}, {1.0, end}};
    std::stable_sort(out.begin(), out.end(), [](const QGradientStop &a, const QGradientStop &b) { return a.first < b.first; });
    return out;
}

// A layer's own stroke style over Preferences': dashes (lengths in
// sequence pixels, so they keep their size as the stroke widens or the
// graphic scales), joins and caps.
void styleStroke(QPen &pen, const Effect &e, double time)
{
    if (const int join = int(e.param("strokeJoin", time)); join > 0)
        pen.setJoinStyle(join == 1 ? Qt::MiterJoin : join == 2 ? Qt::RoundJoin : Qt::BevelJoin);
    if (const int cap = int(e.param("strokeCap", time)); cap > 0)
        pen.setCapStyle(cap == 1 ? Qt::FlatCap : cap == 2 ? Qt::RoundCap : Qt::SquareCap);
    if (e.param("strokeDash", time) >= 0.5 && pen.widthF() > 0) {
        // Qt's dashes are in pen widths; the painter already carries the scale.
        const double w = pen.widthF();
        pen.setDashPattern({std::max(0.05, e.param("dashLength", time) / w), std::max(0.05, e.param("dashGap", time) / w)});
    }
}


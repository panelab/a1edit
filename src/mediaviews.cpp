#include "mediaviews.h"
#include "settings.h"
#include "asyncimageresponse.h"

#include "audiodecoder.h"
#include "colorlut.h"
#include "compositor.h"
#include "mediainfo.h"
#include "timeline.h"
#include "parallel.h"
#include "videodecoder.h"

#include <QCoreApplication>
#include <QPainter>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGRendererInterface>
#include <QSGVertexColorMaterial>
#include <QPointer>
#include <QThreadPool>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QScopeGuard>
#include <QThread>
#include <QUrl>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <memory>
#include <QDateTime>

namespace {

QCache<QString, QImage> &thumbnailCache()
{
    static QCache<QString, QImage> cache(400);
    return cache;
}

// Exact frames (a bin tile's hover scrub asks for a new one per step): a
// small cache of their own, so scrubbing never evicts the timeline's tiles.
QCache<QString, QImage> &scrubCache()
{
    static QCache<QString, QImage> cache(120);
    return cache;
}

// Bounded mapping from (path|stamp|us) -> keyframeUs so repeat keyframe
// thumbnail requests resolve `k` in O(1) and hit thumbnailCache() directly
// without touching thumbnailDecoder() or re-statting/reopening the media.
QCache<QString, qint64> &keyframeMap()
{
    static QCache<QString, qint64> cache(4096);
    return cache;
}

std::atomic<quint64> g_thumbnailDecoderLookups{0};

// .pek: "PCPK", version, the media's size and modification time (so a
// changed file is analyzed again), then the peaks.
QVector<float> readPeaks(const QString &file, const QFileInfo &media)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QDataStream stream(&in);
    quint32 magic = 0, version = 0;
    qint64 size = 0, modified = 0;
    QVector<float> peaks;
    stream >> magic >> version >> size >> modified >> peaks;
    // Version 2 keeps left and right apart.
    if (stream.status() != QDataStream::Ok || magic != 0x5043504b || version != 2 || size != media.size()
        || modified != media.lastModified().toMSecsSinceEpoch())
        return {};
    return peaks;
}

void writePeaks(const QString &file, const QFileInfo &media, const QVector<float> &peaks)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly))
        return;
    QDataStream stream(&out);
    stream << quint32(0x5043504b) << quint32(2) << qint64(media.size()) << qint64(media.lastModified().toMSecsSinceEpoch()) << peaks;
    out.commit();
}
QMutex thumbnailMutex;

// Thumbnails decode on a pool of their own, newest request first: when I
// scroll or zoom the timeline, the tiles now on screen come before the
// ones that already scrolled away (and those are cancelled if not started).
QThreadPool *thumbnailPool()
{
    static QThreadPool *pool = [] {
        // First asked for on the QQuickPixmapReader thread: made without a
        // parent (a child of qApp can't be made there), moved to the main
        // thread and given to qApp there, so it still waits for its jobs
        // when the app goes.
        auto *p = new QThreadPool;
        if (QCoreApplication *app = QCoreApplication::instance()) {
            p->moveToThread(app->thread());
            QMetaObject::invokeMethod(app, [p, app] { p->setParent(app); }, Qt::QueuedConnection);
        }
        // One thread on a 2 or 4 thread machine (two took a whole Celeron).
        p->setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 3, 6));
        p->setThreadPriority(QThread::LowPriority);
        p->setExpiryTimeout(15000);
        return p;
    }();
    return pool;
}
std::atomic<int> thumbnailOrder{0};

class ThumbnailResponse : public AsyncImageResponse {
public:
    ThumbnailResponse(const QString &id, QSize size)
    {
        // "k<us>": a timeline tile, the keyframe at or before the time is
        // enough; plain "<us>": that exact frame.
        QString time = id.section('/', 0, 0);
        const bool keyframe = time.startsWith('k');
        if (keyframe)
            time.remove(0, 1);
        const qint64 us = time.toLongLong();
        const QString path = QUrl::fromPercentEncoding(id.section('/', 1).toUtf8());
        start(thumbnailPool(), [path, us, size, keyframe] {
            becomeBackgroundThread();
            yieldToPlayback();
            const QImage image = ThumbnailProvider::render(path, us, size, keyframe);
            return image;
        }, thumbnailOrder.fetch_add(1));
    }
};

// Each thumbnail thread keeps its last few files open: opening a long 4K
// file (its index, the codec) costs more than decoding one keyframe.
VideoDecoder *thumbnailDecoder(const QString &path)
{
    struct Open { QString path; QDateTime modified; std::unique_ptr<VideoDecoder> decoder; };
    static thread_local std::vector<Open> open;
    const QDateTime modified = QFileInfo(path).lastModified();
    for (size_t i = 0; i < open.size(); ++i)
        if (open[i].path == path) {
            if (open[i].modified == modified && open[i].decoder->isOpen()) {
                std::rotate(open.begin(), open.begin() + i, open.begin() + i + 1);
                return open.front().decoder.get();
            }
            open.erase(open.begin() + i);
            break;
        }
    auto decoder = std::make_unique<VideoDecoder>(path, false);
    if (!decoder->isOpen())
        return nullptr;
    // Newest request first means a thread keeps jumping back in the file:
    // each jump filled the decoder's 384 MB scrub cache with frames no
    // thumbnail reads (2.5 GB on a 500-clip 4K timeline).
    decoder->setScrubCache(false);
    open.insert(open.begin(), {path, modified, std::move(decoder)});
    // Enough open files for a screenful of tiles (three meant reopening a
    // container and codec for nearly every tile of a 200-clip bin).
    if (open.size() > 3) // three per thread, threads expire after 15 s idle
        open.pop_back();
    return open.front().decoder.get();
}

}

QImage ThumbnailProvider::render(const QString &path, qint64 us, QSize size, bool keyframe)
{
    // QML often asks for one side only; fit inside a box tall or wide enough
    // that the given side decides.
    if (size.width() <= 0 && size.height() <= 0)
        size = QSize(320, 180);
    else if (size.height() <= 0)
        size.setHeight(size.width() * 4);
    else if (size.width() <= 0)
        size.setWidth(size.height() * 4);
    size = size.boundedTo(QSize(640, 640));
    // The file's modification time is in the key: a file replaced or
    // finished copying gets new pictures.
    const QString stamp = QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch());
    auto keyFor = [&](const QString &time) { return QString("%1|%2|%3x%4|%5").arg(path, time).arg(size.width()).arg(size.height()).arg(stamp); };
    QString key = keyFor(QString::number(us));
    QCache<QString, QImage> &cache = keyframe ? thumbnailCache() : scrubCache();
    const QString kfMapKey = keyframe ? QString("%1|%2|%3").arg(path, stamp).arg(us) : QString();
    qint64 knownKeyframe = -1;
    {
        QMutexLocker lock(&thumbnailMutex);
        if (keyframe) {
            if (const qint64 *mapped = keyframeMap().object(kfMapKey)) {
                knownKeyframe = *mapped;
                if (knownKeyframe >= 0) {
                    key = keyFor("k" + QString::number(knownKeyframe));
                    if (const QImage *cached = cache.object(key))
                        return *cached;
                }
            }
        }
        if (const QImage *cached = cache.object(key))
            return *cached;
    }
    // Thumbnails decode in software: many small decodes in parallel would
    // only queue behind each other on the GPU.
    g_thumbnailDecoderLookups.fetch_add(1, std::memory_order_relaxed);
    VideoDecoder *decoder = thumbnailDecoder(path);
    QImage image;
    if (decoder && keyframe) {
        // Every time between two keyframes shares one picture (and one
        // cache entry), so a zoom or scroll mostly finds them ready.
        const qint64 k = knownKeyframe >= 0 ? knownKeyframe : decoder->keyframeBefore(us);
        if (k >= 0) {
            key = keyFor("k" + QString::number(k));
            QMutexLocker lock(&thumbnailMutex);
            if (knownKeyframe < 0)
                keyframeMap().insert(kfMapKey, new qint64(k));
            if (const QImage *cached = thumbnailCache().object(key))
                return *cached;
        }
        image = decoder->keyframeAt(us, size);
    } else if (decoder) {
        image = decoder->frameAt(us, size);
    }
    if (image.isNull()) {
        // A failed decode (still copying, drive not mounted, a hiccup) isn't
        // kept, so the next ask tries again; transparent, so the tile shows
        // its own themed placeholder rather than a dark slab.
        image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        return image;
    }
    QMutexLocker lock(&thumbnailMutex);
    cache.insert(key, new QImage(image));
    return image;
}

QQuickImageResponse *ThumbnailProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new ThumbnailResponse(id, requestedSize);
}

QImage LookPreviewProvider::render(const QString &path, qint64 us, const QString &look, QSize size)
{
    QImage frame = ThumbnailProvider::render(path, us, size.isValid() ? size : QSize(320, 180));
    if (frame.isNull() || look.isEmpty())
        return frame;
    const std::shared_ptr<const ColorLut> lut = lumetri::loadCube(look); // cached by path
    if (!lut || lut->isNull())
        return frame;
    frame = frame.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < frame.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(frame.scanLine(y));
        for (int x = 0; x < frame.width(); ++x) {
            float r = qRed(line[x]) / 255.f, g = qGreen(line[x]) / 255.f, b = qBlue(line[x]) / 255.f;
            lut->apply(r, g, b);
            line[x] = qRgb(qBound(0, int(r * 255.f + 0.5f), 255), qBound(0, int(g * 255.f + 0.5f), 255),
                           qBound(0, int(b * 255.f + 0.5f), 255));
        }
    }
    return frame;
}

namespace {
class LookPreviewResponse : public AsyncImageResponse {
public:
    LookPreviewResponse(const QString &id, QSize size)
    {
        const qint64 us = id.section('/', 0, 0).toLongLong();
        const QString path = QString::fromUtf8(QByteArray::fromHex(id.section('/', 1, 1).toLatin1()));
        const QString look = QString::fromUtf8(QByteArray::fromHex(id.section('/', 2, 2).toLatin1()));
        start(thumbnailPool(), [path, us, look, size] {
            becomeBackgroundThread();
            return LookPreviewProvider::render(path, us, look, size);
        }, thumbnailOrder.fetch_add(1));
    }
};
}

QQuickImageResponse *LookPreviewProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new LookPreviewResponse(id, requestedSize);
}

namespace {
QMutex sequenceSceneMutex;
SequenceSet &sequenceScene()
{
    static SequenceSet scene;
    return scene;
}
QHash<int, quint64> &sequenceSceneGenerations()
{
    static QHash<int, quint64> gens;
    return gens;
}
quint64 sequenceSceneNextGen = 0;

quint64 effectiveSequenceGeneration(const SequenceSet &scene, const QHash<int, quint64> &gens, int sequenceId)
{
    quint64 sum = 0;
    QSet<int> seen;
    QVector<int> todo{sequenceId};
    while (!todo.isEmpty()) {
        const int at = todo.takeLast();
        if (seen.contains(at))
            continue;
        seen.insert(at);
        sum = sum * 1315423911ULL + gens.value(at) + 1;
        if (const TimelineState *state = scene.find(at)) {
            for (const Clip &clip : state->clips)
                if (clip.kind == QLatin1String("sequence") && clip.sequenceId > 0)
                    todo.append(clip.sequenceId);
        }
    }
    return sum;
}

QMutex sequenceThumbCacheMutex;
QCache<QString, QImage> &sequenceThumbCache()
{
    static QCache<QString, QImage> cache(128);
    return cache;
}
std::atomic<quint64> g_sequenceThumbRenders{0};

class SequenceThumbResponse : public AsyncImageResponse {
public:
    SequenceThumbResponse(const QString &id, QSize size)
    {
        const int sequenceId = id.section('/', 0, 0).toInt();
        const qint64 us = id.section('/', 1, 1).toLongLong();
        const QString mode = id.section('/', 2, 2);
        const QString revision = id.section('/', 3, 3);
        if (size.width() <= 0)
            size = QSize(id.section('/', 4, 4).toInt(), 0);
        start(backgroundPool(), [sequenceId, us, mode, size, revision] {
            becomeBackgroundThread();
            yieldToPlayback();
            const QImage image = SequenceThumbProvider::render(sequenceId, us, mode, size, revision);
            return image;
        });
    }
};
}

namespace {
class SourceFxResponse : public AsyncImageResponse {
public:
    SourceFxResponse(const QString &id, QSize size)
    {
        const qint64 us = id.section('/', 0, 0).toLongLong();
        const QString key = id.section('/', 1, 1);
        const QString path = QUrl::fromPercentEncoding(id.section('/', 2).toUtf8());
        start(backgroundPool(), [path, us, key, size] {
            becomeBackgroundThread();
            static QMutex cacheMutex;
            static QCache<QString, QImage> cache(120);
            const QString cacheKey = QString("%1|%2|%3|%4x%5").arg(path).arg(us).arg(key).arg(size.width()).arg(size.height());
            QImage image;
            {
                QMutexLocker lock(&cacheMutex);
                if (const QImage *hit = cache.object(cacheKey))
                    image = *hit;
            }
            if (image.isNull()) {
                image = SourceFxThumbProvider::render(path, us, size);
                QMutexLocker lock(&cacheMutex);
                cache.insert(cacheKey, new QImage(image));
            }
            return image;
        });
    }
};
}

namespace {
class FxPreviewResponse : public AsyncImageResponse {
public:
    FxPreviewResponse(const QString &id, QSize size)
    {
        const bool transition = id.section('/', 0, 0) == QLatin1String("t");
        const QString type = id.section('/', 1, 1);
        const double at = id.section('/', 2, 2).toDouble() / 1000;
        if (!size.isValid() || size.isEmpty())
            size = QSize(192, 108);
        if (id.startsWith(QLatin1String("clip/"))) {
            // On the selected clip (Timeline::effectPreviewUrl's job): the
            // composite and its flatten on a worker.
            start(backgroundPool(), [token = id.section('/', 1, 1)] {
                becomeBackgroundThread();
                QImage image = Timeline::renderEffectPreviewJob(token);
                if (image.isNull()) {
                    image = QImage(192, 108, QImage::Format_ARGB32_Premultiplied);
                    image.fill(QColor("#2a2a2a"));
                }
                return image;
            });
            return;
        }
        start(backgroundPool(), [transition, type, at, size] {
            becomeBackgroundThread();
            static QMutex cacheMutex;
            static QCache<QString, QImage> cache(12 * 1024); // KB
            const QString key = QString("%1|%2|%3|%4x%5").arg(transition).arg(type).arg(at).arg(size.width()).arg(size.height());
            QImage image;
            {
                QMutexLocker lock(&cacheMutex);
                if (const QImage *hit = cache.object(key))
                    image = *hit;
            }
            if (image.isNull()) {
                image = Timeline::builtInPreview(type, transition, at, size);
                if (image.isNull()) {
                    image = QImage(size, QImage::Format_ARGB32_Premultiplied);
                    image.fill(QColor("#2a2a2a"));
                }
                QMutexLocker lock(&cacheMutex);
                cache.insert(key, new QImage(image), std::max<int>(1, int(image.sizeInBytes() / 1024)));
            }
            return image;
        });
    }
};
}

QQuickImageResponse *FxPreviewProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new FxPreviewResponse(id, requestedSize);
}

QQuickImageResponse *SourceFxThumbProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new SourceFxResponse(id, requestedSize);
}

QImage SourceFxThumbProvider::render(const QString &path, qint64 us, QSize size)
{
    QHash<QString, QVector<Effect>> masters;
    {
        QMutexLocker lock(&sequenceSceneMutex);
        if (const TimelineState *root = sequenceScene().find(sequenceScene().root))
            masters = root->masterEffects;
    }
    const MediaInfo info = MediaInfo::probe(path);
    if (size.width() <= 0)
        size.setWidth(320);
    size.setWidth(std::min(size.width(), 640));
    const int w = std::max(1, info.width), h = std::max(1, info.height);
    size.setHeight(std::max(1, size.width() * h / w));
    if (!masters.contains(path) || !info.hasVideo)
        return ThumbnailProvider::render(path, us, size);
    TimelineState state = TimelineState::makeDefault();
    state.width = w;
    state.height = h;
    state.masterEffects.insert(path, masters.value(path));
    const QList<int> ids = state.place(info, -1, -1, 0, 0, -1, false, true, false);
    if (ids.isEmpty())
        return ThumbnailProvider::render(path, us, size);
    const qint64 frame = std::clamp<qint64>(state.usToFrames(us), 0, std::max<qint64>(0, state.duration() - 1));
    Compositor compositor(RenderOptions{false});
    return Compositor::flatten(compositor.layers(state, frame, double(size.width()) / w), size);
}

QQuickImageResponse *SequenceThumbProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new SequenceThumbResponse(id, requestedSize);
}

void SequenceThumbProvider::setScene(const SequenceSet &scene)
{
    QMutexLocker lock(&sequenceSceneMutex);
    SequenceSet &current = sequenceScene();
    QHash<int, quint64> &gens = sequenceSceneGenerations();
    for (auto it = gens.begin(); it != gens.end(); ) {
        if (!scene.sequences.contains(it.key()))
            it = gens.erase(it);
        else
            ++it;
    }
    for (auto it = scene.sequences.cbegin(); it != scene.sequences.cend(); ++it) {
        const TimelineState *prev = current.find(it.key());
        if (!prev || !(*prev == it.value()))
            gens[it.key()] = ++sequenceSceneNextGen;
    }
    current = scene;
}

void SequenceThumbProvider::clearCache()
{
    QMutexLocker lock(&sequenceThumbCacheMutex);
    sequenceThumbCache().clear();
}

quint64 SequenceThumbProvider::renderCount()
{
    return g_sequenceThumbRenders.load(std::memory_order_relaxed);
}

QImage SequenceThumbProvider::render(int sequenceId, qint64 us, const QString &mode, QSize size, const QString &revision)
{
    SequenceSet scene;
    quint64 sceneGen = 0;
    {
        QMutexLocker lock(&sequenceSceneMutex);
        scene = sequenceScene();
        sceneGen = effectiveSequenceGeneration(scene, sequenceSceneGenerations(), sequenceId);
    }
    const TimelineState *state = scene.find(sequenceId);
    if (size.width() <= 0)
        size.setWidth(320);
    size = QSize(std::min(size.width(), 640), 0);
    if (!state) {
        QImage blank(QSize(size.width(), size.width() * 9 / 16), QImage::Format_ARGB32_Premultiplied);
        blank.fill(QColor("#2a2a2a"));
        return blank;
    }
    size.setHeight(std::max(1, size.width() * state->height / std::max(1, state->width)));
    scene.root = sequenceId;
    if (state->clips.isEmpty()) {
        QImage blank(size, QImage::Format_ARGB32_Premultiplied);
        blank.fill(QColor("#2a2a2a"));
        return blank;
    }
    const QString cacheKey = QString("%1|%2|%3|%4x%5|%6|%7")
                                 .arg(sequenceId).arg(us).arg(mode).arg(size.width()).arg(size.height()).arg(revision).arg(sceneGen);
    {
        QMutexLocker lock(&sequenceThumbCacheMutex);
        if (const QImage *hit = sequenceThumbCache().object(cacheKey))
            return *hit;
    }
    g_sequenceThumbRenders.fetch_add(1, std::memory_order_relaxed);
    qint64 frame = std::clamp<qint64>(state->usToFrames(us), 0, std::max<qint64>(0, state->duration() - 1));
    // If the default poster timestamp lands on an empty gap (no video clip at `frame`),
    // render the first visible video clip's start frame instead of solid black (#117).
    // Genuine black frames inside a clip are preserved untouched.
    const bool hasVideoAtFrame = std::any_of(state->clips.cbegin(), state->clips.cend(), [&](const Clip &c) {
        return c.video && c.enabled && c.start <= frame && frame < c.end()
               && state->validTrack(c.track) && !state->tracks[c.track].hidden;
    });
    if (!hasVideoAtFrame && us == 0) {
        qint64 firstStart = std::numeric_limits<qint64>::max();
        for (const Clip &c : state->clips)
            if (c.video && c.enabled && state->validTrack(c.track) && !state->tracks[c.track].hidden)
                firstStart = std::min(firstStart, c.start);
        if (firstStart != std::numeric_limits<qint64>::max())
            frame = firstStart;
    }
    const double scale = double(size.width()) / std::max(1, state->width);
    Compositor compositor(RenderOptions{false});
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    // The angles: video tracks with something on them, bottom up.
    QVector<int> angles;
    if (state->multicam)
        for (int t = 0; t < state->tracks.size(); ++t)
            if (state->tracks[t].video && std::any_of(state->clips.begin(), state->clips.end(), [t](const Clip &c) { return c.track == t; }))
                angles.append(t);
    auto alone = [&](int track) {
        SequenceSet copy = scene;
        TimelineState &s = copy.sequences[sequenceId];
        for (int t = 0; t < s.tracks.size(); ++t)
            if (s.tracks[t].video)
                s.tracks[t].hidden = t != track;
        return copy;
    };
    QPainter painter(&image);
    if (state->multicam && mode == "grid" && angles.size() > 1) {
        const int columns = int(std::ceil(std::sqrt(double(angles.size()))));
        const int rows = (int(angles.size()) + columns - 1) / columns;
        const QSize cell(size.width() / columns, size.height() / rows);
        for (int i = 0; i < angles.size(); ++i) {
            const QImage picture = Compositor::flatten(compositor.layers(alone(angles[i]), frame, scale / columns), cell);
            const QRect rect(QPoint((i % columns) * cell.width(), (i / columns) * cell.height()), cell);
            painter.drawImage(rect, picture);
            painter.setPen(QColor(255, 255, 255, 200));
            painter.drawText(rect.adjusted(3, 2, -3, -2), Qt::AlignLeft | Qt::AlignTop, QString::number(i + 1));
        }
    } else if (state->multicam && mode == "camera1" && !angles.isEmpty()) {
        painter.drawImage(QPoint(0, 0), Compositor::flatten(compositor.layers(alone(angles.first()), frame, scale), size));
    } else if (mode.startsWith("clip")) {
        // The Clip Grid: one clip alone with its grade (its own operations,
        // its Custom Groups' and the Sequence Style's), on black.
        const int clipId = mode.mid(4).toInt();
        SequenceSet copy = scene;
        TimelineState &s = copy.sequences[sequenceId];
        s.keepOnly(clipId);
        if (!s.clips.isEmpty()) {
            s.clips.first().enabled = true;
            if (s.validTrack(s.clips.first().track))
                s.tracks[s.clips.first().track].hidden = false;
        }
        painter.drawImage(QPoint(0, 0), Compositor::flatten(compositor.layers(copy, frame, scale), size));
    } else {
        painter.drawImage(QPoint(0, 0), Compositor::flatten(compositor.layers(scene, frame, scale), size));
    }
    {
        QMutexLocker lock(&sequenceThumbCacheMutex);
        sequenceThumbCache().insert(cacheKey, new QImage(image));
    }
    return image;
}

WaveformStore *WaveformStore::instance()
{
    static WaveformStore store;
    return &store;
}

void ThumbnailProvider::setCacheLimit(int count)
{
    QMutexLocker lock(&thumbnailMutex);
    thumbnailCache().setMaxCost(qBound(20, count, 20000));
}

void ThumbnailProvider::clearCache()
{
    QMutexLocker lock(&thumbnailMutex);
    thumbnailCache().clear();
    scrubCache().clear();
    keyframeMap().clear();
}

quint64 ThumbnailProvider::decoderLookups()
{
    return g_thumbnailDecoderLookups.load(std::memory_order_relaxed);
}

void WaveformStore::setOptions(bool multithreaded, bool nextToMedia, const QString &cacheFolder)
{
    QMutexLocker lock(&m_mutex);
    if (!m_pool) {
        m_pool = new QThreadPool(this);
        m_pool->setThreadPriority(QThread::LowPriority); // behind playback (and becomeBackgroundThread)
    }
    // Half the cores at most: on two, one stays for playback.
    m_pool->setMaxThreadCount(multithreaded ? qMax(1, QThread::idealThreadCount() / 2) : 1);
    m_nextToMedia = nextToMedia;
    m_cacheFolder = cacheFolder;
}

static QString peakFileFor(const QString &path, bool nextToMedia, const QString &cacheFolder)
{
    if (nextToMedia && QFileInfo(QFileInfo(path).absolutePath()).isWritable())
        return path + ".pek";
    if (cacheFolder.isEmpty())
        return {};
    return cacheFolder + "/waveforms/" + QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24) + ".pek";
}

QString WaveformStore::cacheFileFor(const QString &path) const
{
    return peakFileFor(path, m_nextToMedia, m_cacheFolder);
}

void WaveformStore::forget(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    m_peaks.remove(path);
    m_left.remove(path);
    m_right.remove(path);
    m_used.remove(path);
}

void WaveformStore::subscribe(const QString &path, WaveformItem *item)
{
    if (!path.isEmpty())
        m_subscribers[path].append(item);
}

void WaveformStore::unsubscribe(const QString &path, WaveformItem *item)
{
    const auto it = m_subscribers.find(path);
    if (it == m_subscribers.end())
        return;
    it->removeOne(item);
    if (it->isEmpty())
        m_subscribers.erase(it);
}

void WaveformStore::announce(const QString &path)
{
    emit ready(path);
    // A copy: an item may change its path while being told.
    const QList<WaveformItem *> items = m_subscribers.value(path);
    for (WaveformItem *item : items)
        item->peaksReady(path);
}

// Under m_mutex.
void WaveformStore::touch(const QString &path)
{
    m_used.insert(path, ++m_clock);
}

// Under m_mutex.
void WaveformStore::trim()
{
    // 192 MB across the three lists where there is memory for it.
    const qint64 kBudgetFloats = Settings::memoryBudget(48ll << 20);
    qint64 total = 0;
    for (auto it = m_peaks.cbegin(); it != m_peaks.cend(); ++it)
        total += it->size() * 3;
    while (total > kBudgetFloats && m_used.size() > 1) {
        auto oldest = m_used.begin();
        for (auto it = m_used.begin(); it != m_used.end(); ++it)
            if (it.value() < oldest.value())
                oldest = it;
        const QString path = oldest.key();
        m_used.erase(oldest);
        total -= m_peaks.value(path).size() * 3;
        m_peaks.remove(path);
        m_left.remove(path);
        m_right.remove(path);
    }
}

void WaveformStore::setLive(const QString &path, const QVector<float> &peaks)
{
    if (path.isEmpty())
        return;
    {
        QMutexLocker lock(&m_mutex);
        // One take, both sides the same: the three lists share one array.
        m_peaks.insert(path, peaks);
        m_left.insert(path, peaks);
        m_right.insert(path, peaks);
        touch(path);
    }
    announce(path);
}

bool WaveformStore::appendLive(const QString &path, qsizetype from, const float *peaks, qsizetype count)
{
    if (path.isEmpty())
        return false;
    {
        QMutexLocker lock(&m_mutex);
        auto mono = m_peaks.find(path);
        if (mono == m_peaks.end() || mono->size() != from)
            return false;
        // Three lists of their own (shared, each append copied all three).
        for (QHash<QString, QVector<float>> *list : {&m_peaks, &m_left, &m_right}) {
            QVector<float> &v = (*list)[path];
            if (v.size() != from)
                v = m_peaks.value(path).first(std::min(from, m_peaks.value(path).size()));
            v.append(QVector<float>(peaks, peaks + count));
        }
        touch(path);
    }
    announce(path);
    return true;
}

QVector<float> WaveformStore::compute(const QString &path)
{
    constexpr int kMaxBuckets = 6 * 3600 * kBucketsPerSecond;
    // Fast path: decode audio packets directly at the stream's native rate into
    // 100 Hz peak buckets — skips SwrContext resampling, FIFO copies, and
    // never triggers low-rate .cfa conform writes on import.
    AVFormatContext *format = nullptr;
    if (avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr) >= 0) {
        auto closeFormat = qScopeGuard([&] { avformat_close_input(&format); });
        ff::tuneFastProbe(format);
        if (avformat_find_stream_info(format, nullptr) >= 0) {
            const AVCodec *decoder = nullptr;
            const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
            if (streamIndex >= 0 && decoder) {
                const AVStream *stream = format->streams[streamIndex];
                const int channels = stream->codecpar->ch_layout.nb_channels;
                const int sampleRate = stream->codecpar->sample_rate;
                const AVSampleFormat fmt = AVSampleFormat(stream->codecpar->format);
                const bool supportedFmt = fmt == AV_SAMPLE_FMT_FLTP || fmt == AV_SAMPLE_FMT_FLT
                                       || fmt == AV_SAMPLE_FMT_S16P || fmt == AV_SAMPLE_FMT_S16
                                       || fmt == AV_SAMPLE_FMT_S32P || fmt == AV_SAMPLE_FMT_S32
                                       || fmt == AV_SAMPLE_FMT_U8P || fmt == AV_SAMPLE_FMT_U8;
                if (sampleRate > 0 && (channels == 1 || channels == 2) && supportedFmt) {
                    for (unsigned i = 0; i < format->nb_streams; ++i)
                        if (int(i) != streamIndex)
                            format->streams[i]->discard = AVDISCARD_ALL;
                    AVCodecContext *codec = avcodec_alloc_context3(decoder);
                    AVPacket *packet = av_packet_alloc();
                    AVFrame *frame = av_frame_alloc();
                    auto cleanup = qScopeGuard([&] {
                        av_frame_free(&frame);
                        av_packet_free(&packet);
                        avcodec_free_context(&codec);
                    });
                    if (codec && packet && frame && avcodec_parameters_to_context(codec, stream->codecpar) >= 0
                        && (codec->pkt_timebase = stream->time_base, avcodec_open2(codec, decoder, nullptr) >= 0)) {
                        QVector<float> peaks;
                        if (const qint64 us = MediaInfo::probe(path).durationUs; us > 0)
                            peaks.reserve(qsizetype(std::min<qint64>(us / 10'000 + 64, kMaxBuckets)) * 2);
                        const qint64 startPts = format->start_time != AV_NOPTS_VALUE
                            ? av_rescale_q(format->start_time, AV_TIME_BASE_Q, stream->time_base)
                            : (stream->start_time != AV_NOPTS_VALUE ? stream->start_time : 0);
                        qint64 nextSample = 0;
                        bool positioned = false;
                        auto sampleToFloat = [&](const AVFrame *f, int ch, int i) -> float {
                            switch (AVSampleFormat(f->format)) {
                            case AV_SAMPLE_FMT_FLTP: return std::abs(reinterpret_cast<const float *>(f->extended_data[ch])[i]);
                            case AV_SAMPLE_FMT_FLT:  return std::abs(reinterpret_cast<const float *>(f->data[0])[i * f->ch_layout.nb_channels + ch]);
                            case AV_SAMPLE_FMT_S16P: return std::abs(reinterpret_cast<const int16_t *>(f->extended_data[ch])[i]) * (1.0f / 32768.0f);
                            case AV_SAMPLE_FMT_S16:  return std::abs(reinterpret_cast<const int16_t *>(f->data[0])[i * f->ch_layout.nb_channels + ch]) * (1.0f / 32768.0f);
                            case AV_SAMPLE_FMT_S32P: return std::abs(float(reinterpret_cast<const int32_t *>(f->extended_data[ch])[i])) * (1.0f / 2147483648.0f);
                            case AV_SAMPLE_FMT_S32:  return std::abs(float(reinterpret_cast<const int32_t *>(f->data[0])[i * f->ch_layout.nb_channels + ch])) * (1.0f / 2147483648.0f);
                            case AV_SAMPLE_FMT_U8P:  return std::abs(int(f->extended_data[ch][i]) - 128) * (1.0f / 128.0f);
                            case AV_SAMPLE_FMT_U8:   return std::abs(int(f->data[0][i * f->ch_layout.nb_channels + ch]) - 128) * (1.0f / 128.0f);
                            default: return 0.0f;
                            }
                        };
                        bool formatChanged = false;
                        auto consume = [&](const AVFrame *f) {
                            const int n = f->nb_samples;
                            const int ch = f->ch_layout.nb_channels;
                            const int rate = f->sample_rate > 0 ? f->sample_rate : sampleRate;
                            if (n <= 0 || ch <= 0 || ch > 2 || rate != sampleRate) {
                                formatChanged = true;
                                return;
                            }
                            qint64 samplePos = nextSample;
                            if (!positioned) {
                                positioned = true;
                                const qint64 pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
                                if (pts != AV_NOPTS_VALUE) {
                                    const qint64 us = av_rescale_q(pts - startPts, stream->time_base, AV_TIME_BASE_Q);
                                    samplePos = av_rescale(us, rate, 1'000'000);
                                }
                            }
                            const qint64 firstBucket = std::max<qint64>(0, (samplePos * kBucketsPerSecond) / rate);
                            const qint64 lastBucket = std::min<qint64>(kMaxBuckets - 1, ((samplePos + n - 1) * kBucketsPerSecond) / rate);
                            if (lastBucket >= 0 && lastBucket < kMaxBuckets) {
                                if (peaks.size() < (lastBucket + 1) * 2)
                                    peaks.resize(qsizetype((lastBucket + 1) * 2), 0.0f);
                                // Walk bucket-by-bucket inside the frame to keep inner loop tight.
                                for (qint64 b = firstBucket; b <= lastBucket; ++b) {
                                    const qint64 bStartSample = (b * rate + kBucketsPerSecond - 1) / kBucketsPerSecond;
                                    const qint64 bEndSample = ((b + 1) * rate + kBucketsPerSecond - 1) / kBucketsPerSecond;
                                    const int i0 = int(std::max<qint64>(0, bStartSample - samplePos));
                                    const int i1 = int(std::min<qint64>(n, bEndSample - samplePos));
                                    float left = peaks[qsizetype(b * 2)];
                                    float right = peaks[qsizetype(b * 2 + 1)];
                                    if (ch == 1) {
                                        for (int i = i0; i < i1; ++i)
                                            left = qMax(left, sampleToFloat(f, 0, i));
                                        right = qMax(right, left);
                                    } else {
                                        for (int i = i0; i < i1; ++i) {
                                            left = qMax(left, sampleToFloat(f, 0, i));
                                            right = qMax(right, sampleToFloat(f, 1, i));
                                        }
                                    }
                                    peaks[qsizetype(b * 2)] = left;
                                    peaks[qsizetype(b * 2 + 1)] = right;
                                }
                            }
                            nextSample = samplePos + n;
                        };
                        while (!formatChanged && av_read_frame(format, packet) >= 0) {
                            if (packet->stream_index == streamIndex && avcodec_send_packet(codec, packet) >= 0) {
                                while (!formatChanged && avcodec_receive_frame(codec, frame) >= 0) {
                                    consume(frame);
                                    av_frame_unref(frame);
                                }
                            }
                            av_packet_unref(packet);
                            if (nextSample / sampleRate >= 6 * 3600)
                                break;
                        }
                        if (!formatChanged) {
                            avcodec_send_packet(codec, nullptr);
                            while (!formatChanged && avcodec_receive_frame(codec, frame) >= 0) {
                                consume(frame);
                                av_frame_unref(frame);
                            }
                        }
                        if (!formatChanged && !peaks.isEmpty()) {
                            while (peaks.size() >= 2 && peaks[peaks.size() - 1] == 0 && peaks[peaks.size() - 2] == 0)
                                peaks.resize(peaks.size() - 2);
                            return peaks;
                        }
                    }
                }
            }
        }
    }

    // Fallback for >2ch surround/adaptive layouts or exotic sample formats.
    constexpr int kRate = 12000;
    constexpr int kBucket = kRate / kBucketsPerSecond;
    QVector<float> peaks;
    AudioDecoder decoder(path, kRate, 2, false, false);
    if (!decoder.isOpen())
        return peaks;
    // Room for the whole file at once, from its length when it's known.
    if (const qint64 us = MediaInfo::probe(path).durationUs; us > 0)
        peaks.reserve(qsizetype(std::min<qint64>(us / 10'000 + 64, 6LL * 3600 * kBucketsPerSecond)) * 2);
    std::vector<float> chunk(size_t(kBucket) * 64 * 2);
    qint64 position = 0;
    // Cap at six hours so a broken length can't loop forever.
    for (int block = 0; block < 6 * 3600 * kBucketsPerSecond / 64; ++block) {
        decoder.read(position, kBucket * 64, chunk.data());
        for (int b = 0; b < 64; ++b) {
            float left = 0, right = 0;
            for (int i = b * kBucket * 2; i < (b + 1) * kBucket * 2; i += 2) {
                left = qMax(left, std::abs(chunk[i]));
                right = qMax(right, std::abs(chunk[i + 1]));
            }
            peaks.append(left);
            peaks.append(right);
        }
        position += kBucket * 64;
        if (decoder.atEnd())
            break;
    }
    while (peaks.size() >= 2 && peaks[peaks.size() - 1] == 0 && peaks[peaks.size() - 2] == 0)
        peaks.resize(peaks.size() - 2);
    return peaks;
}

QVector<float> WaveformStore::peaks(const QString &path, int channel)
{
    QMutexLocker lock(&m_mutex);
    if (m_peaks.contains(path)) {
        touch(path);
        if (channel < 0)
            return m_peaks.value(path);
        // Each side kept apart once, when it was computed (de-interleaved
        // into a new array on every call before).
        return channel == 0 ? m_left.value(path) : m_right.value(path);
    }
    if (!m_running.contains(path)) {
        m_running.insert(path);
        if (!m_pool) {
            m_pool = new QThreadPool(this);
            // A card of clips side by side, where there are cores to spare
            // and no hard disk to make seek between them (Settings drops
            // the I/O pool for one).
            m_pool->setMaxThreadCount(ioPool()->maxThreadCount() <= kIoThreadsRotational
                                          ? 1 : std::clamp(QThread::idealThreadCount() / 3, 1, 4));
            m_pool->setThreadPriority(QThread::LowPriority);
        }
        // The .pek file's place is worked out on the worker (it stats the
        // media's folder), from the options as they are now.
        m_pool->start([this, path, nextToMedia = m_nextToMedia, cacheFolder = m_cacheFolder] {
            becomeBackgroundThread();
            yieldToPlayback();
            const QString file = peakFileFor(path, nextToMedia, cacheFolder);
            // From the media cache when the file is unchanged since.
            const QFileInfo media(path);
            QVector<float> peaks = file.isEmpty() ? QVector<float>() : readPeaks(file, media);
            if (peaks.isEmpty()) {
                peaks = compute(path);
                if (!file.isEmpty() && !peaks.isEmpty())
                    writePeaks(file, media, peaks);
            }
            QVector<float> mix(peaks.size() / 2), left(peaks.size() / 2), right(peaks.size() / 2);
            for (qsizetype i = 0; i < mix.size(); ++i) {
                left[i] = peaks[i * 2];
                right[i] = peaks[i * 2 + 1];
                mix[i] = qMax(left[i], right[i]);
            }
            {
                QMutexLocker lock(&m_mutex);
                m_peaks.insert(path, mix);
                m_left.insert(path, left);
                m_right.insert(path, right);
                m_running.remove(path);
                touch(path);
                trim();
            }
            QMetaObject::invokeMethod(this, [this, path] { announce(path); }, Qt::QueuedConnection);
        });
    }
    return {};
}

WaveformItem::WaveformItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    connect(this, &WaveformItem::changed, this, [this] { redraw(); });
}

WaveformItem::~WaveformItem()
{
    WaveformStore::instance()->unsubscribe(m_path, this);
}

void WaveformItem::peaksReady(const QString &path)
{
    if (path != m_path)
        return;
    m_peaks = WaveformStore::instance()->peaks(path, m_channel);
    redraw();
}

// The part of the item inside the nearest viewport (the timeline's
// Flickable), what clipRect() gives with ItemObservesViewport. Worked out
// here instead of setting that flag: with it, every move or resize of any
// item above a waveform (a splitter drag, the panel resizing) walked the
// whole timeline item tree to tell each item its transform changed.
QRectF WaveformItem::viewportPart() const
{
    const QRectF own(0, 0, width(), height());
    QQuickItem *viewport = parentItem();
    while (viewport && !viewport->flags().testFlag(ItemIsViewport))
        viewport = viewport->parentItem();
    if (!viewport)
        viewport = window() ? window()->contentItem() : nullptr;
    if (!viewport)
        return own;
    return mapRectFromItem(viewport, viewport->clipRect()).intersected(own);
}

void WaveformItem::redraw()
{
    polish(); // updatePolish() works out the columns and asks for the sync
}

void WaveformItem::geometryChange(const QRectF &next, const QRectF &last)
{
    QQuickItem::geometryChange(next, last);
    if (next.size() != last.size())
        redraw();
}

void WaveformItem::setPath(const QString &path)
{
    if (path == m_path)
        return;
    WaveformStore::instance()->unsubscribe(m_path, this);
    m_path = path;
    WaveformStore::instance()->subscribe(m_path, this);
    m_peaks = path.isEmpty() ? QVector<float>() : WaveformStore::instance()->peaks(path, m_channel);
    emit changed();
}

void WaveformItem::setChannel(int channel)
{
    channel = qBound(-1, channel, 1);
    if (channel == m_channel)
        return;
    m_channel = channel;
    m_peaks = m_path.isEmpty() ? QVector<float>() : WaveformStore::instance()->peaks(m_path, m_channel);
    emit changed();
}

void WaveformItem::setStartUs(double us)
{
    if (qFuzzyCompare(us, m_startUs))
        return;
    m_startUs = us;
    emit changed();
}

void WaveformItem::setEndUs(double us)
{
    if (qFuzzyCompare(us, m_endUs))
        return;
    m_endUs = us;
    emit changed();
}

void WaveformItem::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit changed();
}

void WaveformItem::setGain(double gain)
{
    if (qFuzzyCompare(gain, m_gain))
        return;
    m_gain = gain;
    emit changed();
}

QVector<WaveformItem::Column> WaveformItem::columns(int fromX, int toX)
{
    QVector<Column> out;
    m_clippedColumns = 0;
    const int w = int(width()), h = int(height());
    if (m_peaks.isEmpty() || w <= 0 || h <= 2 || m_endUs <= m_startUs || toX <= fromX)
        return out;
    const double bucketsPerPixel = (m_endUs - m_startUs) / 1e6 * WaveformStore::kBucketsPerSecond / w;
    const double first = m_startUs / 1e6 * WaveformStore::kBucketsPerSecond;
    const double middle = h / 2.0;
    out.reserve(toX - fromX);
    const int count = int(m_peaks.size());
    const float *peaks = m_peaks.constData();
    for (int x = fromX; x < toX; ++x) {
        const int from = int(first + x * bucketsPerPixel);
        const int to = qMax(from + 1, int(first + (x + 1) * bucketsPerPixel));
        float peak = 0;
        double sum = 0;
        int summed = 0;
        for (int i = qMax(0, from); i < qMin(to, count); ++i) {
            peak = qMax(peak, peaks[i]);
            sum += peaks[i];
            ++summed;
        }
        const double mean = summed > 0 ? sum / summed : 0;
        // Logarithmic: 48 dB up the height, as Premiere's scaling lifts quiet
        // material so dialogue reads; linear shows the peaks as they are.
        const double amplitude = qMin(1.0, double(peak) * m_gain);
        const bool clipped = m_showClipping && double(peak) * m_gain >= 0.999;
        m_clippedColumns += clipped;
        const auto scaled = [this](double a) {
            return m_logarithmic ? (a <= 0 ? 0.0 : qBound(0.0, 1 + 20 * std::log10(a) / 48, 1.0)) : a;
        };
        const double level = scaled(amplitude);
        // The body stands for the average loudness. Only peaks are kept
        // (one per 10 ms), so it is estimated from their mean, 6 dB down: a
        // sine's peak is 3 dB over its RMS and music's a good deal more.
        // The envelope still reaches the true peak.
        const double body = scaled(qMin(1.0, mean * 0.5 * m_gain));
        if (m_rectified) {
            // Rectified waveforms rise from the bottom.
            const double top = h - level * (h - 1);
            if (h - top >= 0.5)
                out.append({float(top), float(h), float(h - body * (h - 1)), float(h), clipped});
            else
                out.append({0, 0, 0, 0, false});
        } else {
            const double half = level * (middle - 1);
            const double inner = body * (middle - 1);
            if (half >= 0.5)
                out.append({float(middle - half), float(middle + half), float(middle - inner), float(middle + inner), clipped});
            else
                out.append({0, 0, 0, 0, false});
        }
    }
    return out;
}

int WaveformItem::parts(const Column &c, bool rectified, float out[4][2], int kind[4])
{
    if (c.bottom <= c.top)
        return 0;
    int n = 0;
    const auto add = [&](float top, float bottom, int k) {
        if (bottom > top) {
            out[n][0] = top;
            out[n][1] = bottom;
            kind[n++] = k;
        }
    };
    add(c.top, c.bottom, 0);
    add(qMax(c.top, c.bodyTop), qMin(c.bottom, c.bodyBottom), 1);
    if (c.red) {
        // Two pixels at the tip that reached full scale.
        const float tip = qMin(2.f, (c.bottom - c.top) / (rectified ? 1 : 2));
        add(c.top, c.top + tip, 2);
        if (!rectified)
            add(c.bottom - tip, c.bottom, 2);
    }
    return n;
}

bool WaveformItem::software() const
{
    return window() && window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
}

void WaveformItem::updatePolish()
{
    m_dirty = true;
    // The sync after this polish draws the columns.
    update();
}

QSGNode *WaveformItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    const int w = int(width()), h = int(height());
    int from = 0, to = qMax(0, w);
    // Timeline clips already bound WaveformItem's width to the quantized cover
    // span; drawing the whole [0, w) keeps overscan margins populated as the
    // timeline scrolls without ItemObservesViewport. Only clip to viewportPart()
    // if an uncropped caller creates a very wide item.
    if (w > 16384) {
        const QRectF visible = viewportPart();
        from = qBound(0, int(std::floor(visible.left() - visible.width() / 2)), w);
        to = qBound(0, int(std::ceil(visible.right() + visible.width() / 2)), w);
    }
    const bool fresh = m_dirty || from < m_columnsFrom || to > m_columnsTo;
    if (fresh) {
        ++m_rebuildCount;
        m_columns = columns(from, to);
        m_columnsFrom = from;
        m_columnsTo = to;
        m_dirty = false;
    } else if (old) {
        return old;
    }
    if (software()) {
        const int span = to - from;
        if (m_columns.isEmpty() || span <= 0 || h <= 0) {
            m_picture = QImage();
            delete old;
            return nullptr;
        }
        if (m_picture.size() != QSize(span, h))
            m_picture = QImage(span, h, QImage::Format_ARGB32_Premultiplied);
        m_picture.fill(Qt::transparent);
        {
            QPainter painter(&m_picture);
            const QColor colors[3] = {envelopeColor(), m_color, m_clipColor};
            float part[4][2];
            int kind[4];
            for (int i = 0; i < m_columns.size(); ++i) {
                const int n = parts(m_columns[i], m_rectified, part, kind);
                for (int k = 0; k < n; ++k)
                    painter.fillRect(QRectF(i, part[k][0], 1, part[k][1] - part[k][0]), colors[kind[k]]);
            }
        }
        auto *image = static_cast<QSGImageNode *>(old);
        if (!image)
            image = window()->createImageNode();
        image->setTexture(window()->createTextureFromImage(m_picture));
        image->setOwnsTexture(true);
        image->setRect(QRectF(from, 0, m_picture.width(), m_picture.height()));
        return image;
    }
    // A one-pixel-wide quad (two triangles) per column with something in it,
    // colored per vertex: the clip color or the clipping red.
    int drawn = 0;
    float part[4][2];
    int kind[4];
    for (const Column &c : std::as_const(m_columns))
        drawn += parts(c, m_rectified, part, kind);
    if (drawn == 0) {
        delete old;
        return nullptr;
    }
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
    }
    QSGGeometry *geometry = node->geometry();
    geometry->allocate(drawn * 6);
    auto *v = geometry->vertexDataAsColoredPoint2D();
    // Premultiplied, as the vertex color material expects.
    const auto rgba = [](const QColor &c, uchar out[4]) {
        const float a = float(c.alphaF());
        out[0] = uchar(qRound(c.redF() * a * 255));
        out[1] = uchar(qRound(c.greenF() * a * 255));
        out[2] = uchar(qRound(c.blueF() * a * 255));
        out[3] = uchar(qRound(a * 255));
    };
    uchar colors[3][4];
    rgba(envelopeColor(), colors[0]);
    rgba(m_color, colors[1]);
    rgba(m_clipColor, colors[2]);
    for (int x = 0, i = 0; x < m_columns.size(); ++x) {
        const int n = parts(m_columns[x], m_rectified, part, kind);
        const float l = float(from + x), r = float(from + x + 1);
        for (int j = 0; j < n; ++j) {
            const uchar *k = colors[kind[j]];
            const float top = part[j][0], bottom = part[j][1];
            v[i++].set(l, top, k[0], k[1], k[2], k[3]);
            v[i++].set(r, top, k[0], k[1], k[2], k[3]);
            v[i++].set(l, bottom, k[0], k[1], k[2], k[3]);
            v[i++].set(r, top, k[0], k[1], k[2], k[3]);
            v[i++].set(r, bottom, k[0], k[1], k[2], k[3]);
            v[i++].set(l, bottom, k[0], k[1], k[2], k[3]);
        }
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

void WaveformItem::paint(QPainter *painter)
{
    const QVector<Column> list = columns(0, int(width()));
    const QColor colors[3] = {envelopeColor(), m_color, m_clipColor};
    float part[4][2];
    int kind[4];
    for (int x = 0; x < list.size(); ++x) {
        const int n = parts(list[x], m_rectified, part, kind);
        for (int k = 0; k < n; ++k)
            painter->fillRect(QRectF(x, part[k][0], 1, part[k][1] - part[k][0]), colors[kind[k]]);
    }
}

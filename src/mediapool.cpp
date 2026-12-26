#include "mediapool.h"
#include "settings.h"
#include "parallel.h"

#include <QJSValue>

#include "cards.h"
#include "colorlut.h"
#include "imageedit.h"
#include "compositor.h"
#include "facefind.h"
#include "imageseq.h"
#include "psd.h"
#include "rawsdk.h"
#include "videodecoder.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>
#include <QDateTime>
#include <QUrl>
#include <QSet>
#include <algorithm>
#include <cmath>

MediaPool::MediaPool(QObject *parent)
    : QAbstractListModel(parent)
{
    // The offline set follows the rows a change touched (a scan of every
    // item per change made an import of n files O(n^2)); removals and
    // resets rebuild it.
    connect(this, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex &, int first, int last) { updateOfflineRows(first, last); });
    connect(this, &QAbstractItemModel::rowsRemoved, this, &MediaPool::updateOffline);
    connect(this, &QAbstractItemModel::modelReset, this, &MediaPool::updateOffline);
    connect(this, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &from, const QModelIndex &to) { updateOfflineRows(from.row(), to.row()); });
    // items() is cached by revision; any row change also drops it, so an
    // edit path that forgets to bump() can't leave the list stale.
    const auto dropItems = [this] { m_itemsCacheRev = -1; };
    connect(this, &QAbstractItemModel::dataChanged, this, dropItems);
    connect(this, &QAbstractItemModel::rowsInserted, this, dropItems);
    connect(this, &QAbstractItemModel::rowsRemoved, this, dropItems);
    connect(this, &QAbstractItemModel::rowsMoved, this, dropItems);
    connect(this, &QAbstractItemModel::modelReset, this, dropItems);
}

void MediaPool::updateOfflineRows(int first, int last)
{
    bool moved = false;
    for (int row = qMax(0, first); row <= last && row < m_items.size(); ++row) {
        const MediaInfo &info = m_items[row].info;
        const bool offline = !info.valid || m_forcedOffline.contains(info.path);
        if (offline != m_offlineSet.contains(info.path)) {
            if (offline)
                m_offlineSet.insert(info.path);
            else
                m_offlineSet.remove(info.path);
            moved = true;
        }
    }
    if (moved) {
        ++m_offlineRevision;
        emit offlineChanged();
    }
}

void MediaPool::updateOffline()
{
    QSet<QString> now;
    for (const Item &item : m_items)
        if (!item.info.valid || m_forcedOffline.contains(item.info.path))
            now.insert(item.info.path);
    if (now == m_offlineSet)
        return;
    m_offlineSet = std::move(now);
    ++m_offlineRevision;
    emit offlineChanged();
}

int MediaPool::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> MediaPool::roleNames() const
{
    return {{PathRole, "path"},         {NameRole, "name"},       {DurationUsRole, "durationUs"},
            {DurationTextRole, "durationText"}, {HasVideoRole, "hasVideo"}, {HasAudioRole, "hasAudio"},
            {StillRole, "isStill"},     {WidthRole, "mediaWidth"}, {HeightRole, "mediaHeight"},
            {FpsRole, "fps"},           {SummaryRole, "summary"}, {OfflineRole, "offline"},
            {InUsRole, "inUs"},         {OutUsRole, "outUs"},     {CodecRole, "codec"},
            {VideoInfoRole, "videoInfo"}, {AudioInfoRole, "audioInfo"}, {BinRole, "bin"}, {LabelRole, "label"}};
}

QVariant MediaPool::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &item = m_items[index.row()];
    const MediaInfo &info = item.info;
    if (role == DurationTextRole || role == CodecRole || role == VideoInfoRole || role == AudioInfoRole) {
        const size_t tag = qHashMulti(1, info.durationUs, info.fpsNum, info.fpsDen, info.width, info.height, info.codedWidth, info.pixelAspect,
                                      info.videoCodec, info.audioCodec, info.isStill, info.sampleRate, info.channels, info.hasVideo, info.hasAudio);
        if (item.textsFor != tag) {
            item.textsFor = tag;
            item.durationText = info.isStill ? QString() : formatDuration(info.durationUs, info.fps());
            QStringList parts;
            if (!info.videoCodec.isEmpty())
                parts << info.videoCodec;
            if (!info.audioCodec.isEmpty())
                parts << info.audioCodec;
            item.codecText = parts.join(QStringLiteral(" / "));
            // Non-square pixels read as Premiere shows them: stored size, then aspect.
            item.videoText = info.hasVideo ? (std::abs(info.pixelAspect - 1.0) > 0.001 && info.codedWidth > 0
                                                  ? QString("%1 x %2 (%3)").arg(info.codedWidth).arg(info.height).arg(info.pixelAspect, 0, 'f', 4)
                                                  : QString("%1 x %2").arg(info.width).arg(info.height))
                                                 + (info.isStill ? QString() : QString(" (%1)").arg(info.videoCodec))
                                           : QString();
            item.audioText = info.hasAudio ? tr("%1 Hz - %2").arg(info.sampleRate)
                                                 .arg(info.channels == 1 ? tr("Mono") : info.channels == 2 ? tr("Stereo") : tr("%1 channels").arg(info.channels))
                                           : QString();
        }
        return role == DurationTextRole ? item.durationText : role == CodecRole ? item.codecText : role == VideoInfoRole ? item.videoText : item.audioText;
    }
    switch (role) {
    case PathRole: return info.path;
    case NameRole: return info.name;
    case DurationUsRole: return info.durationUs;
    case DurationTextRole: return info.isStill ? QString() : formatDuration(info.durationUs, info.fps());
    case HasVideoRole: return info.hasVideo;
    case HasAudioRole: return info.hasAudio;
    case StillRole: return info.isStill;
    case WidthRole: return info.width;
    case HeightRole: return info.height;
    case FpsRole: return info.fps();
    case SummaryRole: return info.valid ? info.summary() : info.error;
    case OfflineRole: return !info.valid || m_forcedOffline.contains(info.path);
    case InUsRole: return item.inUs;
    case OutUsRole: return item.outUs;
    case CodecRole: {
        QStringList parts; // no regex compiled per read just to drop empties
        if (!info.videoCodec.isEmpty())
            parts << info.videoCodec;
        if (!info.audioCodec.isEmpty())
            parts << info.audioCodec;
        return parts.join(QStringLiteral(" / "));
    }
    case VideoInfoRole:
        // Non-square pixels read as Premiere shows them: stored size, then aspect.
        return info.hasVideo ? (std::abs(info.pixelAspect - 1.0) > 0.001 && info.codedWidth > 0
                                    ? QString("%1 x %2 (%3)").arg(info.codedWidth).arg(info.height).arg(info.pixelAspect, 0, 'f', 4)
                                    : QString("%1 x %2").arg(info.width).arg(info.height))
                                   + (info.isStill ? QString() : QString(" (%1)").arg(info.videoCodec))
                             : QString();
    case AudioInfoRole:
        return info.hasAudio ? tr("%1 Hz - %2").arg(info.sampleRate)
                                   .arg(info.channels == 1 ? tr("Mono") : info.channels == 2 ? tr("Stereo") : tr("%1 channels").arg(info.channels))
                             : QString();
    case BinRole: return m_binOf.value(info.path, 0);
    case LabelRole: return m_labelOf.value(info.path, -1);
    }
    return {};
}

QString MediaPool::formatDuration(qint64 us, double fps)
{
    if (us < 0)
        return {};
    const qint64 nominal = qMax<qint64>(1, std::llround(fps > 0 ? fps : 30));
    const qint64 frames = us * nominal / 1'000'000;
    const qint64 seconds = frames / nominal;
    return QString("%1:%2:%3:%4")
        .arg(seconds / 3600, 2, 10, QChar('0'))
        .arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'))
        .arg(frames % nominal, 2, 10, QChar('0'));
}

int MediaPool::rowOf(const QString &path) const
{
    // Views and the renderers ask for files by path all the time, and every
    // file of an import asks first whether it's already in: an index of
    // every row, built again (one pass) after rows go or paths change, and
    // checked on use. A path it doesn't hold isn't in the pool.
    if (!m_rowsIndexed) {
        m_rowCache.clear();
        m_rowCache.reserve(m_items.size());
        for (int i = 0; i < m_items.size(); ++i)
            m_rowCache.insert(m_items[i].info.path, i);
        m_rowsIndexed = true;
    }
    if (const auto it = m_rowCache.constFind(path); it != m_rowCache.cend()) {
        if (*it < m_items.size() && m_items[*it].info.path == path)
            return *it;
        m_rowsIndexed = false; // out of date after all: once more, from scratch
        return rowOf(path);
    }
    return -1;
}

const MediaInfo *MediaPool::info(const QString &path) const
{
    const int row = rowOf(path);
    return row < 0 ? nullptr : &m_items[row].info;
}

QStringList MediaPool::paths() const
{
    QStringList list;
    for (const Item &item : m_items)
        list.append(item.info.path);
    return list;
}

QHash<QString, QPair<qint64, qint64>> MediaPool::marks() const
{
    QHash<QString, QPair<qint64, qint64>> result;
    for (const Item &item : m_items)
        if (item.inUs >= 0 || item.outUs >= 0)
            result.insert(item.info.path, {item.inUs, item.outUs});
    return result;
}

void MediaPool::add(const MediaInfo &info)
{
    const int row = rowOf(info.path);
    if (row >= 0) {
        m_items[row].info = info;
        emit dataChanged(index(row), index(row));
        bump();
        return;
    }
    beginInsertRows({}, m_items.size(), m_items.size());
    Item entry{info};
    entry.importedAt = QDateTime::currentMSecsSinceEpoch();
    // Guarantee strictly monotonic import timestamps even for rapid batch imports (#84).
    if (!m_items.isEmpty() && entry.importedAt <= m_items.last().importedAt)
        entry.importedAt = m_items.last().importedAt + 1;
    const QFileInfo fi(info.path);
    entry.modifiedAt = fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : entry.importedAt;
    m_items.append(std::move(entry));
    m_rowCache.insert(info.path, int(m_items.size()) - 1);
    endInsertRows();
    emit countChanged();
    bump();
}

QList<MediaInfo> MediaPool::probeAll(const QStringList &paths, const std::function<void()> &probedOne,
                                     const std::atomic<bool> *cancel)
{
    if (paths.isEmpty())
        return {};
    // Dedicated pool so project opening never queues behind startup tasks
    // (ONNX/GPU checks, compatibility probes, benchmarks) on the global pool,
    // and never risks deadlocking ioPool().
    const bool sniffLog = colorpipe::options().manageLog.load();
    const bool rotational = Settings::isRotational(paths.first());
    QThreadPool pool;
    pool.setMaxThreadCount(rotational ? kIoThreadsRotational
                                      : std::clamp(QThread::idealThreadCount(), 2, kIoThreads));
    QList<MediaInfo> results = QtConcurrent::blockingMapped<QList<MediaInfo>>(&pool, paths,
                                                                              [sniffLog, &probedOne, cancel](const QString &path) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            MediaInfo skipped;
            skipped.path = path;
            skipped.name = QFileInfo(path).fileName();
            skipped.error = QCoreApplication::translate("MediaInfo", "Cancelled.");
            return skipped;
        }
        const MediaInfo info = MediaInfo::probe(path, cancel);
        // Defer camera log metadata sniffing (reads up to 8 MB) to backgroundPool()
        // so opening a project doesn't stall reading 8 MB per video file.
        if (sniffLog && info.valid && info.hasVideo && !info.isStill && (!cancel || !cancel->load(std::memory_order_relaxed))) {
            backgroundPool()->start([path] {
                becomeBackgroundThread();
                colorpipe::logTransferFor(path);
            });
        }
        if (probedOne)
            probedOne(); // on a pool thread
        return info;
    });
    if (!cancel || !cancel->load(std::memory_order_relaxed))
        MediaInfo::saveProbeCache();
    return results;
}

void MediaPool::load(const QStringList &paths, const QHash<QString, QPair<qint64, qint64>> &marks, const QList<MediaInfo> *probed)
{
    clear();
    // Every file probed (here, or already on a worker by the caller), then
    // announced once at the end: no rebuild of every view per file.
    const QList<MediaInfo> infos = probed && probed->size() == paths.size() ? *probed : probeAll(paths);
    beginResetModel();
    m_items.reserve(infos.size());
    m_rowCache.reserve(infos.size());
    for (int i = 0; i < infos.size(); ++i) {
        int row = rowOf(infos[i].path);
        if (row >= 0) {
            m_items[row].info = infos[i];
        } else {
            row = int(m_items.size());
            m_items.append(Item{infos[i]});
            m_rowCache.insert(infos[i].path, row);
        }
        const auto mark = marks.value(paths[i], {-1, -1});
        m_items[row].inUs = mark.first;
        m_items[row].outUs = mark.second;
    }
    endResetModel();
    emit countChanged();
    bump();
}

void MediaPool::clear()
{
    beginResetModel();
    m_items.clear();
    m_rowCache.clear();
    m_rowsIndexed = true;
    m_subclips.clear();
    m_forcedOffline.clear();
    m_hidden.clear();
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorpipe::setLogOverride(it.key(), -1);
    m_colorOverrides.clear();
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        colorpipe::setInputLut(it.key(), {});
    m_inputLuts.clear();
    m_markers.clear();
    m_audioFormats.clear();
    m_channelMaps.clear();
    m_masterSpeeds.clear();
    m_offlineFiles.clear();
    m_layered.clear();
    publishOffline();
    clearInterpretations();
    m_freeform.clear();
    m_freeformTileSize = 150;
    m_viewState = {};
    m_unknownOrganization = {};
    m_bins.clear();
    m_binIndex.clear();
    m_binOf.clear();
    m_labelOf.clear();
    endResetModel();
    emit countChanged();
    emit organizationChanged();
    viewStateMoved({});
    bump();
}

const QStringList &MediaPool::mediaFilePatterns()
{
    static const QStringList kinds{"*.mp4", "*.mov", "*.mkv", "*.webm", "*.avi", "*.mxf", "*.m4v", "*.mts", "*.m2ts",
                                   "*.mpg", "*.mpeg", "*.wmv", "*.flv", "*.3gp", "*.wav", "*.mp3", "*.aac", "*.m4a",
                                   "*.flac", "*.ogg", "*.opus", "*.aif", "*.aiff", "*.png", "*.jpg", "*.jpeg", "*.tif",
                                   "*.tiff", "*.bmp", "*.gif", "*.webp", "*.svg", "*.exr", "*.dpx", "*.jp2", "*.braw", "*.r3d", "*.dng", "*.cine", "*.heic",
                                   "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.dv", "*.m2t", "*.vob",
                                   "*.wma", "*.caf", "*.bwf"};
    return kinds;
}

MediaPool::FolderWalk MediaPool::walkFolder(const QString &folder, int depth)
{
    // Only what could be media; the probe has the final word.
    static const QStringList patterns = [] {
        QStringList all = mediaFilePatterns();
        for (const QString &kind : mediaFilePatterns())
            all.append(kind.toUpper());
        return all;
    }();
    FolderWalk walk;
    QDir dir(folder);
    walk.name = dir.dirName();
    for (const QString &name : dir.entryList(patterns, QDir::Files | QDir::Readable, QDir::Name))
        walk.files.append(dir.absoluteFilePath(name));
    if (depth >= 8)
        return walk;
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable, QDir::Name))
        if (!name.startsWith('.'))
            walk.subfolders.append(walkFolder(dir.absoluteFilePath(name), depth + 1));
    return walk;
}

void MediaPool::placeWalk(const FolderWalk &walk, int bin, QStringList *files)
{
    for (const QString &path : walk.files) {
        if (rowOf(path) >= 0 || m_inFlight.contains(path))
            continue;
        files->append(path);
        if (bin)
            m_arrivingBin.insert(path, bin);
    }
    for (const FolderWalk &sub : walk.subfolders)
        placeWalk(sub, newBin(sub.name, bin), files);
}

void MediaPool::importWalked(const QString &path, const FolderWalk &walk, int bin, bool asSequence)
{
    ++m_quietBins;
    const int folderBin = newBin(QFileInfo(path).fileName(), bin);
    QStringList found;
    placeWalk(walk, folderBin, &found);
    if (--m_quietBins == 0 && m_binsPending) {
        m_binsPending = false;
        emit organizationChanged();
        emit edited();
        bump();
    }
    if (found.isEmpty())
        emit message(tr("%1 has no media files.").arg(QFileInfo(path).fileName()));
    if (asSequence) {
        // Each numbered run goes into the bin its first still was headed for.
        QSet<QString> grouped;
        for (const QString &item : imageseq::group(found)) {
            if (!imageseq::isPattern(item) || rowOf(item) >= 0 || m_inFlight.contains(item))
                continue;
            const std::shared_ptr<const imageseq::Run> run = imageseq::scan(item);
            if (!run || run->files.isEmpty())
                continue;
            const int target = m_arrivingBin.value(run->files.first());
            for (const QString &file : run->files)
                grouped.insert(file);
            found.append(item);
            if (target)
                m_arrivingBin.insert(item, target);
        }
        // Compact once even when the folder contains thousands of stills.
        if (!grouped.isEmpty())
            found.removeIf([&](const QString &file) {
                if (!grouped.contains(file))
                    return false;
                m_arrivingBin.remove(file);
                return true;
            });
    }
    startProbes(found);
}

void MediaPool::importCard(const QString &root, int bin)
{
    // Reading a full card's folders and XML takes tens of ms: a worker
    // does it, and the clips come in when it's done.
    ++m_pending;
    emit pendingChanged();
    QPointer<MediaPool> self(this);
    ioPool()->start([self, root, bin] {
        const QVector<cards::Clip> clips = cards::scan(root);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, root, bin, clips] {
            if (!self)
                return;
            --self->m_pending;
            emit self->pendingChanged();
            self->importCardClips(root, bin, clips);
        });
    });
}

void MediaPool::importCardClips(const QString &root, int bin, const QVector<cards::Clip> &clips)
{
    if (clips.isEmpty())
        emit message(tr("%1 has no clips.").arg(QFileInfo(root).fileName()));
    QString folder = m_cardFolder;
    if (folder.isEmpty())
        folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/Card Clips";
    // One folder per card, so two cards' 0001AB don't meet.
    const QString cardName = QFileInfo(root).fileName().isEmpty() ? QString("Card") : QFileInfo(root).fileName();
    const QString out = folder + "/" + cardName + "_" + QString::number(qHash(root), 16);
    QVariantList direct;
    for (const cards::Clip &clip : clips) {
        if (clip.selfContained()) {
            direct.append(clip.video.first());
            continue;
        }
        const QString output = out + "/" + clip.name + ".mov";
        if (rowOf(output) >= 0 || m_inFlight.contains(output))
            continue;
        m_inFlight.insert(output);
        ++m_pending;
        emit pendingChanged();
        QPointer<MediaPool> self(this);
        // Joins wait on ffmpeg: two at a time (processPool), not one per clip
        // of the card on the global pool.
        processPool()->start([self, clip, output, out, bin] {
            // Joined before and nothing newer since: used as it is.
            const QFileInfo joined(output); // statted once, not per source
            bool fresh = joined.exists();
            const QDateTime joinedAt = fresh ? joined.lastModified() : QDateTime();
            QStringList sources = clip.video;
            for (const QStringList &channel : clip.audio)
                sources += channel;
            for (const QString &source : sources)
                fresh = fresh && QFileInfo(source).lastModified() <= joinedAt;
            QString error;
            if (!fresh) {
                QDir().mkpath(out);
                const QStringList args = cards::joinArguments(clip, output + ".part", out);
                QProcess ffmpeg;
                if (!args.isEmpty()) {
                    ffmpeg.start("ffmpeg", args);
                    ffmpeg.waitForFinished(-1);
                }
                if (args.isEmpty() || ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
                    error = QString::fromLocal8Bit(ffmpeg.readAllStandardError()).trimmed();
                    QFile::remove(output + ".part");
                } else {
                    QFile::remove(output);
                    QFile::rename(output + ".part", output);
                }
                for (const QString &list : QDir(out).entryList({clip.name + "_*.txt"}, QDir::Files))
                    QFile::remove(out + "/" + list);
            }
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, clip, output, bin, error] {
                if (!self)
                    return;
                self->m_inFlight.remove(output);
                --self->m_pending;
                emit self->pendingChanged();
                if (!error.isEmpty() || !QFileInfo::exists(output)) {
                    emit self->message(tr("Couldn't join card clip %1: %2").arg(clip.name, error));
                    return;
                }
                self->importFiles({output}, bin, 0);
            });
        });
    }
    if (!direct.isEmpty())
        importFiles(direct, bin, 0);
}

void MediaPool::importFiles(const QVariantList &pathsOrUrls, int bin, int sequence)
{
    const bool asSequence = sequence < 0 ? m_importSequence : sequence > 0;
    // One QFileInfo per dropped path (each was statted three or four times).
    QVector<QFileInfo> dropped;
    dropped.reserve(pathsOrUrls.size());
    QSet<QString> seen;
    for (const QVariant &value : pathsOrUrls) {
        const QString text = value.toString();
        const QUrl url = value.toUrl();
        const QFileInfo info(url.isLocalFile() ? url.toLocalFile() : text.startsWith("file:") ? QUrl(text).toLocalFile() : text);
        const QString path = info.absoluteFilePath();
        if (path.isEmpty() || seen.contains(path) || rowOf(path) >= 0 || m_inFlight.contains(path))
            continue;
        seen.insert(path);
        dropped.append(info);
    }
    // Image Sequence: every dropped still's run, each folder listed once
    // (a listing and a regex pass over it per still made 500 stills slow).
    QHash<QString, QString> runOf;
    if (asSequence) {
        QStringList stills;
        for (const QFileInfo &info : std::as_const(dropped))
            if (!info.isDir())
                stills.append(info.absoluteFilePath());
        runOf = imageseq::patternsFor(stills);
    }
    QStringList paths;
    QSet<QString> queued;
    for (const QFileInfo &droppedInfo : std::as_const(dropped)) {
        QString path = droppedInfo.absoluteFilePath();
        if (path.isEmpty() || rowOf(path) >= 0 || m_inFlight.contains(path))
            continue;
        if (droppedInfo.isDir()) {
            // A camera card comes in as its clips, folder import or not.
            if (const QString root = cards::cardRoot(path); !root.isEmpty()) {
                importCard(root, newBin(QFileInfo(root).fileName(), bin));
                continue;
            }
            if (!m_importFolders) {
                emit message(tr("%1 is a folder; import the files inside it, or turn on folder import in Preferences.")
                                 .arg(QFileInfo(path).fileName()));
                continue;
            }
            m_inFlight.insert(path);
            // The folder tree is walked on a worker (a drive's worth of
            // folders froze the window); its bins and probes follow there.
            ++m_pending;
            emit pendingChanged();
            QPointer<MediaPool> self(this);
            ioPool()->start([self, path, bin, asSequence] {
                const FolderWalk walk = walkFolder(path, 0);
                QMetaObject::invokeMethod(QCoreApplication::instance(), [self, path, bin, asSequence, walk] {
                    if (!self)
                        return;
                    --self->m_pending;
                    self->importWalked(path, walk, bin, asSequence);
                    self->m_inFlight.remove(path);
                    if (self->m_pending <= 0)
                        self->flushArrived(); // says pendingChanged
                    else
                        emit self->pendingChanged();
                }, Qt::QueuedConnection);
            });
            continue;
        }
        // Image Sequence: a numbered still brings in its whole run, once.
        if (asSequence)
            if (const QString pattern = runOf.value(path); !pattern.isEmpty()) {
                if (rowOf(pattern) >= 0 || m_inFlight.contains(pattern) || queued.contains(pattern))
                    continue;
                path = pattern;
            }
        // A PSD with layers asks how to come in (Import Layered File), when
        // there's a window to ask in; otherwise its flattened picture does.
        // Counting its layers parses the layer section: on a worker.
        if (droppedInfo.suffix().compare("psd", Qt::CaseInsensitive) == 0
            && isSignalConnected(QMetaMethod::fromSignal(&MediaPool::layeredFileImport))) {
            m_inFlight.insert(path);
            ++m_pending;
            emit pendingChanged();
            QPointer<MediaPool> self(this);
            ioPool()->start([self, path, bin] {
                const int layers = psd::layerCount(path);
                QMetaObject::invokeMethod(QCoreApplication::instance(), [self, path, bin, layers] {
                    if (!self)
                        return;
                    self->m_inFlight.remove(path);
                    --self->m_pending;
                    if (layers > 1) {
                        emit self->layeredFileImport(path, bin);
                    } else {
                        if (bin)
                            self->m_arrivingBin.insert(path, bin);
                        self->startProbes({path});
                    }
                    if (self->m_pending <= 0)
                        self->flushArrived();
                    else
                        emit self->pendingChanged();
                }, Qt::QueuedConnection);
            });
            queued.insert(path);
            continue;
        }
        if (bin)
            m_arrivingBin.insert(path, bin);
        paths.append(path);
        queued.insert(path);
    }
    startProbes(paths);
}

void MediaPool::startProbes(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (m_inFlight.contains(path))
            continue;
        m_inFlight.insert(path);
        ++m_pending;
        QPointer<MediaPool> self(this);
        // Probes have threads of their own (ioPool): in the global pool
        // they queued behind card joins and caption extraction.
        ioPool()->start([self, path] {
            const MediaInfo info = MediaInfo::probe(path);
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, info] {
                if (self)
                    self->arrive(info);
            }, Qt::QueuedConnection);
            // Defer camera log metadata sniffing (which scans up to 8 MB) to
            // backgroundPool() after arrival so importing a clip appears instantly.
            if (info.valid && info.hasVideo && !info.isStill && colorpipe::options().manageLog.load()) {
                backgroundPool()->start([path] {
                    becomeBackgroundThread();
                    colorpipe::logTransferFor(path);
                });
            }
        });
    }
    if (!paths.isEmpty())
        emit pendingChanged();
}

// A probed file: kept with the others that come in within the next moment
// and added with them, so a big import is a few inserts and one `imported`,
// not four signals (and every listener and view) per file. The last one
// of an import goes in at once, so pending() reaching 0 means it's all in.
void MediaPool::arrive(const MediaInfo &info)
{
    --m_pending;
    if (!info.valid) {
        m_inFlight.remove(info.path);
        m_arrivingBin.remove(info.path);
        emit message(info.error);
    } else {
        m_arrived.append(info);
    }
    if (m_pending <= 0) {
        flushArrived();
        return;
    }
    if (!m_arriveTimer) {
        m_arriveTimer = new QTimer(this);
        m_arriveTimer->setSingleShot(true);
        m_arriveTimer->setInterval(25);
        connect(m_arriveTimer, &QTimer::timeout, this, &MediaPool::flushArrived);
    }
    if (!m_arriveTimer->isActive())
        m_arriveTimer->start();
}

void MediaPool::flushArrived()
{
    if (m_arriveTimer)
        m_arriveTimer->stop();
    const QVector<MediaInfo> arrived = std::exchange(m_arrived, {});
    if (arrived.isEmpty()) {
        emit pendingChanged();
        return;
    }
    QStringList paths;
    QVector<MediaInfo> fresh;
    for (const MediaInfo &info : arrived) {
        paths.append(info.path);
        if (const int row = rowOf(info.path); row >= 0) {
            m_items[row].info = info;
            emit dataChanged(index(row), index(row));
        } else {
            fresh.append(info);
        }
    }
    if (!fresh.isEmpty()) {
        const int first = int(m_items.size());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        qint64 lastStamp = m_items.isEmpty() ? 0 : m_items.last().importedAt;
        beginInsertRows({}, first, first + int(fresh.size()) - 1);
        for (const MediaInfo &info : std::as_const(fresh)) {
            Item entry{info};
            entry.importedAt = qMax(now, lastStamp + 1);
            lastStamp = entry.importedAt;
            const QFileInfo fi(info.path);
            entry.modifiedAt = fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : entry.importedAt;
            m_items.append(std::move(entry));
            m_rowCache.insert(info.path, int(m_items.size()) - 1);
        }
        endInsertRows();
        emit countChanged();
    }
    bump();
    // Each bin's files moved in one go.
    QMap<int, QStringList> byBin;
    for (const QString &path : std::as_const(paths))
        if (const int target = m_arrivingBin.take(path))
            byBin[target].append(path);
    for (auto it = byBin.cbegin(); it != byBin.cend(); ++it)
        moveToBin(it.value(), it.key());
    emit edited();
    // Keep successful probes reserved until the rows are visible. A drop
    // during the batching delay must not queue another copy.
    for (const QString &path : std::as_const(paths))
        m_inFlight.remove(path);
    emit pendingChanged();
    emit imported(paths);
}

bool MediaPool::addNow(const QString &path, int bin)
{
    return addProbed(MediaInfo::probe(path), bin);
}

void MediaPool::addBatchLater(const QVariantList &pathsOrUrls, int bin, const QJSValue &done)
{
    QStringList ordered;
    ordered.reserve(pathsOrUrls.size());
    QStringList missing;
    QSet<QString> missingSet;
    for (const QVariant &value : pathsOrUrls) {
        const QString text = value.toString();
        const QUrl url = value.toUrl();
        const QFileInfo info(url.isLocalFile() ? url.toLocalFile() : text.startsWith("file:") ? QUrl(text).toLocalFile() : text);
        const QString path = info.absoluteFilePath();
        if (path.isEmpty())
            continue;
        ordered.append(path);
        if (rowOf(path) < 0 && !missingSet.contains(path)) {
            missingSet.insert(path);
            missing.append(path);
        }
    }
    if (missing.isEmpty()) {
        if (done.isCallable()) {
            QStringList ready;
            for (const QString &p : std::as_const(ordered))
                if (const MediaInfo *mi = info(p); mi && mi->valid)
                    ready.append(p);
            QJSValue cb = done;
            cb.call({QJSValue(ready.join(QLatin1Char('\n')))});
        }
        return;
    }
    const int total = int(missing.size());
    m_pending += total;
    emit pendingChanged();
    const quint64 batchId = m_nextBatchId++;
    if (done.isCallable())
        m_batchCallbacks.insert(batchId, done);
    struct State {
        QMutex mutex;
        int remaining = 0;
        QHash<QString, MediaInfo> probed;
    };
    auto state = std::make_shared<State>();
    state->remaining = total;
    QPointer<MediaPool> self(this);
    for (const QString &path : std::as_const(missing)) {
        ioPool()->start([self, path, bin, ordered, state, batchId, total]() {
            const MediaInfo probed = MediaInfo::probe(path);
            bool finished = false;
            {
                QMutexLocker lock(&state->mutex);
                state->probed.insert(path, probed);
                finished = (--state->remaining == 0);
            }
            if (probed.valid && probed.hasVideo && !probed.isStill && colorpipe::options().manageLog.load()) {
                backgroundPool()->start([path] {
                    becomeBackgroundThread();
                    colorpipe::logTransferFor(path);
                });
            }
            if (!finished || !self)
                return;
            QMetaObject::invokeMethod(self, [self, bin, ordered, state, batchId, total]() {
                if (!self)
                    return;
                self->m_pending = qMax(0, self->m_pending - total);
                QStringList added;
                QVector<MediaInfo> fresh;
                for (const QString &p : std::as_const(ordered)) {
                    const auto it = state->probed.constFind(p);
                    if (it == state->probed.constEnd())
                        continue;
                    if (!it->valid) {
                        emit self->message(it->error);
                        continue;
                    }
                    if (self->rowOf(it->path) < 0) {
                        fresh.append(*it);
                        added.append(it->path);
                    }
                }
                if (!fresh.isEmpty()) {
                    const int first = int(self->m_items.size());
                    const qint64 now = QDateTime::currentMSecsSinceEpoch();
                    qint64 lastStamp = self->m_items.isEmpty() ? 0 : self->m_items.last().importedAt;
                    self->beginInsertRows({}, first, first + int(fresh.size()) - 1);
                    for (const MediaInfo &mi : std::as_const(fresh)) {
                        Item entry{mi};
                        entry.importedAt = qMax(now, lastStamp + 1);
                        lastStamp = entry.importedAt;
                        const QFileInfo fi(mi.path);
                        entry.modifiedAt = fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : entry.importedAt;
                        self->m_items.append(std::move(entry));
                        self->m_rowCache.insert(mi.path, int(self->m_items.size()) - 1);
                    }
                    self->endInsertRows();
                    emit self->countChanged();
                    self->bump();
                    if (bin)
                        self->moveToBin(added, bin);
                    emit self->edited();
                    emit self->imported(added);
                }
                emit self->pendingChanged();
                QJSValue cb = self->m_batchCallbacks.take(batchId);
                if (cb.isCallable()) {
                    QStringList ready;
                    for (const QString &p : std::as_const(ordered))
                        if (const MediaInfo *mi = self->info(p); mi && mi->valid)
                            ready.append(p);
                    cb.call({QJSValue(ready.join(QLatin1Char('\n')))});
                }
            }, Qt::QueuedConnection);
        });
    }
}

void MediaPool::addLater(const QString &path, int bin, const std::function<void(bool)> &done)
{
    QPointer<MediaPool> self(this);
    ioPool()->start([self, path, bin, done] {
        const MediaInfo info = MediaInfo::probe(path);
        QMetaObject::invokeMethod(qApp, [self, info, bin, done] {
            const bool ok = self && self->addProbed(info, bin);
            if (done)
                done(ok);
        }, Qt::QueuedConnection);
    });
}

bool MediaPool::addProbed(const MediaInfo &info, int bin)
{
    if (!info.valid) {
        emit message(info.error);
        return false;
    }
    add(info);
    if (bin)
        moveToBin({info.path}, bin);
    emit edited();
    emit imported({info.path});
    return true;
}

void MediaPool::remove(const QString &path)
{
    const int row = rowOf(path);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    m_rowsIndexed = false; // the rows after it moved up
    endRemoveRows();
    m_binOf.remove(path);
    m_labelOf.remove(path);
    m_layered.remove(path);
    // Nothing else of the file's stays behind to be saved forever.
    m_markers.remove(path);
    m_hidden.remove(path);
    m_audioFormats.remove(path);
    m_channelMaps.remove(path);
    m_masterSpeeds.remove(path);
    m_freeform.remove(path);
    m_offlineFiles.remove(path);
    if (m_colorOverrides.remove(path))
        colorpipe::setLogOverride(path, -1);
    if (m_inputLuts.remove(path))
        colorpipe::setInputLut(path, {});
    if (m_interpreted.remove(path))
        MediaInfo::setInterpretedRate(path, 0, 1);
    if (m_aspects.remove(path))
        MediaInfo::setInterpretedAspect(path, 0);
    if (m_fieldOrders.remove(path))
        MediaInfo::setInterpretedFieldOrder(path, QString());
    if (m_alphaModes.remove(path))
        MediaInfo::setInterpretedAlpha(path, QString());
    const qsizetype subclips = m_subclips.size();
    m_subclips.removeIf([&](const Subclip &subclip) { return subclip.path == path; });
    if (m_subclips.size() != subclips)
        emit organizationChanged();
    emit countChanged();
    emit edited();
    bump();
}

QVariantMap MediaPool::itemMap(int row) const
{
    const Item &item = m_items[row];
    const MediaInfo &info = item.info;
    const size_t tag = qHashMulti(1, info.durationUs, info.fpsNum, info.fpsDen, info.width, info.height, info.codedWidth, info.pixelAspect,
                                  info.videoCodec, info.audioCodec, info.isStill, info.sampleRate, info.channels, info.hasVideo, info.hasAudio);
    if (item.textsFor != tag) {
        item.textsFor = tag;
        item.durationText = info.isStill ? QString() : formatDuration(info.durationUs, info.fps());
        QStringList parts;
        if (!info.videoCodec.isEmpty())
            parts << info.videoCodec;
        if (!info.audioCodec.isEmpty())
            parts << info.audioCodec;
        item.codecText = parts.join(QStringLiteral(" / "));
        item.videoText = info.hasVideo ? (std::abs(info.pixelAspect - 1.0) > 0.001 && info.codedWidth > 0
                                              ? QString("%1 x %2 (%3)").arg(info.codedWidth).arg(info.height).arg(info.pixelAspect, 0, 'f', 4)
                                              : QString("%1 x %2").arg(info.width).arg(info.height))
                                             + (info.isStill ? QString() : QString(" (%1)").arg(info.videoCodec))
                                       : QString();
        item.audioText = info.hasAudio ? tr("%1 Hz - %2").arg(info.sampleRate)
                                             .arg(info.channels == 1 ? tr("Mono") : info.channels == 2 ? tr("Stereo") : tr("%1 channels").arg(info.channels))
                                       : QString();
    }
    static const QString kPath = QStringLiteral("path"), kName = QStringLiteral("name"),
                         kDurationUs = QStringLiteral("durationUs"), kDurationText = QStringLiteral("durationText"),
                         kHasVideo = QStringLiteral("hasVideo"), kHasAudio = QStringLiteral("hasAudio"),
                         kIsStill = QStringLiteral("isStill"), kWidth = QStringLiteral("mediaWidth"),
                         kHeight = QStringLiteral("mediaHeight"), kFps = QStringLiteral("fps"),
                         kSummary = QStringLiteral("summary"), kOffline = QStringLiteral("offline"),
                         kInUs = QStringLiteral("inUs"), kOutUs = QStringLiteral("outUs"),
                         kCodec = QStringLiteral("codec"), kVideoInfo = QStringLiteral("videoInfo"),
                         kAudioInfo = QStringLiteral("audioInfo"), kBin = QStringLiteral("bin"),
                         kLabel = QStringLiteral("label"), kPixelAspect = QStringLiteral("pixelAspect"),
                         kChannels = QStringLiteral("channels"), kHdr = QStringLiteral("hdr"),
                         kImportedAt = QStringLiteral("importedAt"), kModifiedAt = QStringLiteral("modifiedAt");
    QVariantMap map;
    map.insert(kPath, info.path);
    map.insert(kName, info.name);
    map.insert(kDurationUs, info.durationUs);
    map.insert(kDurationText, item.durationText);
    map.insert(kHasVideo, info.hasVideo);
    map.insert(kHasAudio, info.hasAudio);
    map.insert(kIsStill, info.isStill);
    map.insert(kWidth, info.width);
    map.insert(kHeight, info.height);
    map.insert(kFps, info.fps());
    map.insert(kSummary, info.valid ? info.summary() : info.error);
    map.insert(kOffline, !info.valid || m_forcedOffline.contains(info.path));
    map.insert(kInUs, item.inUs);
    map.insert(kOutUs, item.outUs);
    map.insert(kCodec, item.codecText);
    map.insert(kVideoInfo, item.videoText);
    map.insert(kAudioInfo, item.audioText);
    map.insert(kBin, m_binOf.value(info.path, 0));
    map.insert(kLabel, m_labelOf.value(info.path, -1));
    map.insert(kPixelAspect, info.pixelAspect);
    map.insert(kChannels, info.channels);
    map.insert(kHdr, info.hdr);
    map.insert(kImportedAt, item.importedAt);
    map.insert(kModifiedAt, item.modifiedAt);
    return map;
}

QVariantMap MediaPool::get(const QString &path) const
{
    const int row = rowOf(path);
    return row < 0 ? QVariantMap{} : itemMap(row);
}

double MediaPool::keyframeGap(const QString &path) const
{
    const MediaInfo *found = info(path);
    return found ? found->keyframeGapSec : 0;
}

double MediaPool::seekCost(const QString &path) const
{
    const MediaInfo *found = info(path);
    if (!found || !found->hasVideo || found->isStill)
        return 0;
    return found->keyframeGapSec * found->fps() * (double(found->width) * found->height / 1e6);
}

bool MediaPool::heavyForMachine(const QString &path) const
{
    const MediaInfo *found = info(path);
    if (!found || !found->hasVideo || found->isStill || Settings::machineClass() != QLatin1String("low"))
        return false;
    return found->videoCodec == QLatin1String("hevc") || found->videoCodec == QLatin1String("av1") || found->bitDepth > 8
           || qMin(found->width, found->height) > 1080;
}

double MediaPool::durationSeconds(const QString &path) const
{
    const MediaInfo *found = info(path);
    return found && found->durationUs > 0 ? found->durationUs / 1e6 : 0;
}

QVariantMap MediaPool::probe(const QString &path)
{
    const MediaInfo info = MediaInfo::probe(path);
    return {{"path", info.path}, {"valid", info.valid}, {"error", info.error}, {"durationUs", double(info.durationUs)},
            {"hasVideo", info.hasVideo}, {"isStill", info.isStill}, {"mediaWidth", info.width}, {"mediaHeight", info.height},
            {"fps", info.fps()}, {"videoCodec", info.videoCodec}, {"pixelAspect", info.pixelAspect},
            {"fieldOrder", info.fieldOrder}, {"bitDepth", info.bitDepth}, {"hdr", info.hdr},
            {"hasAudio", info.hasAudio}, {"sampleRate", info.sampleRate}, {"channels", info.channels},
            {"audioCodec", info.audioCodec}, {"keyframeGapSec", info.keyframeGapSec}};
}

QStringList MediaPool::offlinePaths() const
{
    QStringList list;
    for (const Item &item : m_items)
        if (!item.info.valid || m_forcedOffline.contains(item.info.path))
            list.append(item.info.path);
    return list;
}

void MediaPool::setGrowingRefresh(bool on, int seconds)
{
    if (!m_growTimer) {
        m_growTimer = new QTimer(this);
        connect(m_growTimer, &QTimer::timeout, this, &MediaPool::refreshGrowingLater);
    }
    // The same settings keep the timer's phase (preferences apply often).
    const int ms = qBound(1, seconds, 3600) * 1000;
    if (on == m_growTimer->isActive() && (!on || m_growTimer->interval() == ms))
        return;
    m_growTimer->stop();
    if (!on)
        return;
    m_growTimer->setInterval(ms);
    m_growTimer->start();
}

void MediaPool::refreshGrowingLater()
{
    // The timer's pass: the stats and the probes on an I/O thread. A USB
    // disk that had spun down held the interface for its whole spin-up
    // when they ran here.
    if (m_growBusy)
        return; // the last pass is still waiting on the disk
    const bool everyFile = m_growTick++ % 10 == 0;
    struct Seen {
        QString path;
        qint64 before = -1, size = -1, durationUs = 0;
        bool recent = false;
        MediaInfo info; // valid when the size changed and the probe worked
    };
    QList<Seen> files;
    for (const Item &item : std::as_const(m_items)) {
        const QString path = item.info.path;
        if (item.info.isStill || m_forcedOffline.contains(path))
            continue;
        if (!everyFile && !m_growCandidates.contains(path))
            continue;
        Seen seen;
        seen.path = path;
        seen.before = m_seenSize.value(path, -1);
        seen.durationUs = item.info.durationUs;
        files.append(seen);
    }
    if (files.isEmpty())
        return;
    m_growBusy = true;
    QPointer<MediaPool> self(this);
    ioPool()->start([self, files, everyFile]() mutable {
        const QDateTime recent = QDateTime::currentDateTime().addSecs(-300);
        for (Seen &seen : files) {
            const QFileInfo file(seen.path);
            seen.size = file.size();
            seen.recent = everyFile && file.lastModified() >= recent;
            if (seen.before >= 0 && seen.size != seen.before)
                seen.info = MediaInfo::probe(seen.path);
        }
        QMetaObject::invokeMethod(qApp, [self, files, everyFile] {
            if (!self)
                return;
            self->m_growBusy = false;
            int grew = 0;
            for (const Seen &seen : files) {
                const int row = self->rowOf(seen.path);
                if (row < 0)
                    continue; // removed while the disk was asked
                self->m_seenSize.insert(seen.path, seen.size);
                if (everyFile) {
                    if (seen.recent)
                        self->m_growCandidates.insert(seen.path);
                    else
                        self->m_growCandidates.remove(seen.path);
                }
                if (seen.before < 0 || seen.size == seen.before)
                    continue;
                self->m_growCandidates.insert(seen.path);
                if (!seen.info.valid || seen.info.durationUs == self->m_items[row].info.durationUs)
                    continue;
                self->m_items[row].info = seen.info;
                emit self->dataChanged(self->index(row), self->index(row));
                emit self->grown(seen.path, seen.info.durationUs);
                ++grew;
            }
            if (grew)
                self->bump();
        }, Qt::QueuedConnection);
    });
}

int MediaPool::refreshGrowing()
{
    int grew = 0;
    // Every file is looked at every tenth tick; in between only the ones
    // written lately (a stat of every file in the pool each tick was most
    // of the cost on a big project).
    const bool everyFile = m_growTick++ % 10 == 0;
    const QDateTime recent = QDateTime::currentDateTime().addSecs(-300);
    for (int row = 0; row < m_items.size(); ++row) {
        const QString path = m_items[row].info.path;
        if (m_items[row].info.isStill || m_forcedOffline.contains(path))
            continue;
        if (!everyFile && !m_growCandidates.contains(path))
            continue;
        const QFileInfo file(path);
        const qint64 size = file.size();
        const qint64 before = m_seenSize.value(path, -1);
        m_seenSize.insert(path, size);
        if (everyFile) {
            if (file.lastModified() >= recent)
                m_growCandidates.insert(path);
            else
                m_growCandidates.remove(path);
        }
        if (before < 0 || size == before)
            continue;
        m_growCandidates.insert(path);
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.valid || info.durationUs == m_items[row].info.durationUs)
            continue;
        m_items[row].info = info;
        emit dataChanged(index(row), index(row));
        emit grown(path, info.durationUs);
        ++grew;
    }
    if (grew)
        bump();
    return grew;
}

bool MediaPool::reprobe(const QString &path)
{
    if (rowOf(path) < 0)
        return false;
    return applyReprobe(path, MediaInfo::probe(path));
}

void MediaPool::reprobeLater(const QString &path)
{
    if (rowOf(path) < 0)
        return;
    QPointer<MediaPool> self(this);
    ioPool()->start([self, path] {
        const MediaInfo info = MediaInfo::probe(path);
        QMetaObject::invokeMethod(qApp, [self, path, info] {
            if (self)
                self->applyReprobe(path, info);
        }, Qt::QueuedConnection);
    });
}

bool MediaPool::applyReprobe(const QString &path, const MediaInfo &info)
{
    const int row = rowOf(path);
    if (row < 0 || !info.valid)
        return false;
    const qint64 before = m_items[row].info.durationUs;
    m_items[row].info = info;
    emit dataChanged(index(row), index(row));
    if (info.durationUs != before)
        emit grown(path, info.durationUs);
    bump();
    return true;
}

bool MediaPool::relink(const QString &from, const QString &toPath)
{
    const int row = rowOf(from);
    if (row < 0)
        return false;
    // An image sequence links to the run of whichever still is picked.
    QString to = toPath;
    if (imageseq::isPattern(from) && !imageseq::isPattern(to))
        if (const QString pattern = imageseq::patternFor(to); !pattern.isEmpty())
            to = pattern;
    return relinkProbed(from, MediaInfo::probe(to));
}

bool MediaPool::relinkProbed(const QString &from, const MediaInfo &info)
{
    const int row = rowOf(from);
    if (row < 0 || !info.valid)
        return false;
    // Relinked to a file the pool already has: the two rows become one (two
    // rows with one path can't be told apart). The existing row stays; this
    // one's subclips, bin and label go to it where it has none.
    if (const int other = from != info.path ? rowOf(info.path) : -1; other >= 0 && other != row) {
        if (m_binOf.contains(from) && !m_binOf.contains(info.path))
            m_binOf.insert(info.path, m_binOf.value(from));
        if (m_labelOf.contains(from) && !m_labelOf.contains(info.path))
            m_labelOf.insert(info.path, m_labelOf.value(from));
        repointSubclips(from, info.path);
        remove(from);
        return true;
    }
    m_items[row].info = info;
    if (from != info.path) {
        m_rowsIndexed = false;
        updateOffline(); // the old path leaves the offline set
    }
    m_offlineFiles.remove(from);
    if (m_forcedOffline.remove(from) || m_forcedOffline.remove(info.path))
        publishOffline();
    if (from != info.path)
        movePathState(from, info.path);
    emit dataChanged(index(row), index(row));
    emit edited();
    bump();
    return true;
}

// Everything kept per file follows it to its new path on relink: bin,
// label, markers, hidden, color override, input LUT, audio format, master
// speed, Interpret Footage, freeform position and the subclips made from it
// (only bin and label did; the rest stayed on the old path, lost).
void MediaPool::movePathState(const QString &from, const QString &to)
{
    const auto move = [&](auto &hash) {
        if (hash.contains(from))
            hash.insert(to, hash.take(from));
    };
    move(m_binOf);
    move(m_labelOf);
    move(m_markers);
    move(m_audioFormats);
    move(m_channelMaps);
    move(m_masterSpeeds);
    move(m_freeform);
    if (m_hidden.remove(from))
        m_hidden.insert(to);
    if (m_colorOverrides.contains(from)) {
        const int transfer = m_colorOverrides.take(from);
        m_colorOverrides.insert(to, transfer);
        colorpipe::setLogOverride(from, -1);
        colorpipe::setLogOverride(to, transfer);
    }
    if (m_inputLuts.contains(from)) {
        const QString lut = m_inputLuts.take(from);
        m_inputLuts.insert(to, lut);
        colorpipe::setInputLut(from, {});
        colorpipe::setInputLut(to, lut);
    }
    if (m_interpreted.contains(from)) {
        const auto rate = m_interpreted.take(from);
        m_interpreted.insert(to, rate);
        MediaInfo::setInterpretedRate(from, 0, 1);
        MediaInfo::setInterpretedRate(to, rate.first, rate.second);
    }
    if (m_aspects.contains(from)) {
        const double aspect = m_aspects.take(from);
        m_aspects.insert(to, aspect);
        MediaInfo::setInterpretedAspect(from, 0);
        MediaInfo::setInterpretedAspect(to, aspect);
    }
    if (m_fieldOrders.contains(from)) {
        const QString order = m_fieldOrders.take(from);
        m_fieldOrders.insert(to, order);
        MediaInfo::setInterpretedFieldOrder(from, QString());
        MediaInfo::setInterpretedFieldOrder(to, order);
    }
    if (m_alphaModes.contains(from)) {
        const QString mode = m_alphaModes.take(from);
        m_alphaModes.insert(to, mode);
        MediaInfo::setInterpretedAlpha(from, QString());
        MediaInfo::setInterpretedAlpha(to, mode);
    }
    for (Subclip &subclip : m_subclips)
        if (subclip.path == from)
            subclip.path = to;
}

int MediaPool::repointSubclips(const QString &from, const QString &to)
{
    int count = 0;
    for (Subclip &subclip : m_subclips)
        if (subclip.path == from) {
            subclip.path = to;
            ++count;
        }
    if (count) {
        emit organizationChanged();
        emit edited();
        bump();
    }
    return count;
}

void MediaPool::setMarks(const QString &path, qint64 inUs, qint64 outUs)
{
    const int row = rowOf(path);
    if (row < 0)
        return;
    Item &item = m_items[row];
    if (inUs >= 0 && outUs >= 0 && outUs <= inUs)
        outUs = -1;
    if (item.inUs == inUs && item.outUs == outUs)
        return;
    item.inUs = inUs;
    item.outUs = outUs;
    emit dataChanged(index(row), index(row), {InUsRole, OutUsRole});
    emit edited();
    bump();
}

void MediaPool::bump()
{
    ++m_revision;
    if (m_batch > 0) {
        m_bumpPending = true;
        return;
    }
    emit revisionChanged();
}

void MediaPool::endBatch()
{
    if (m_batch > 0 && --m_batch == 0 && m_bumpPending) {
        m_bumpPending = false;
        emit revisionChanged();
    }
}

QVariantList MediaPool::items() const
{
    if (m_itemsCacheRev == m_revision && m_itemsCacheOfflineRev == m_offlineRevision
        && m_itemsCacheCount == m_items.size())
        return m_itemsCache;
    QVariantList list;
    list.reserve(m_items.size());
    for (int i = 0; i < m_items.size(); ++i)
        list.append(itemMap(i));
    m_itemsCache = list;
    m_itemsCacheRev = m_revision;
    m_itemsCacheOfflineRev = m_offlineRevision;
    m_itemsCacheCount = m_items.size();
    return list;
}

QVariantList MediaPool::bins() const
{
    QVariantList list;
    for (const Bin &bin : m_bins)
        list.append(QVariantMap{{"id", bin.id}, {"name", bin.name}, {"parent", bin.parent}});
    return list;
}

const MediaPool::Bin *MediaPool::findBin(int id) const
{
    // By id (QML asks binName per bin tile and isInside walks parents
    // through it). Bins only come and go in clear/append/removeAt, which
    // drop the index; renames and moves edit a bin in place.
    if (m_binIndex.size() != m_bins.size()) {
        m_binIndex.clear();
        m_binIndex.reserve(m_bins.size());
        for (int i = 0; i < m_bins.size(); ++i)
            m_binIndex.insert(m_bins[i].id, i);
    }
    const auto it = m_binIndex.constFind(id);
    return it != m_binIndex.constEnd() && *it < m_bins.size() && m_bins[*it].id == id ? &m_bins[*it] : nullptr;
}

QString MediaPool::binName(int id) const
{
    const Bin *bin = findBin(id);
    return bin ? bin->name : QString();
}

int MediaPool::binParent(int id) const
{
    const Bin *bin = findBin(id);
    return bin ? bin->parent : 0;
}

bool MediaPool::isInside(int bin, int ancestor) const
{
    // Walks up; the guard stops a corrupt file with a cycle from hanging.
    for (int guard = 0; bin != 0 && guard < 1000; ++guard) {
        if (bin == ancestor)
            return true;
        bin = binParent(bin);
    }
    return ancestor == 0;
}

int MediaPool::newBin(const QString &name, int parent)
{
    int id = 1;
    for (const Bin &bin : m_bins)
        id = qMax(id, bin.id + 1);
    if (parent && binName(parent).isNull())
        parent = 0;
    // Premiere numbers new bins: Bin, Bin 01, Bin 02...
    QString unique = name.trimmed().isEmpty() ? tr("Bin") : name.trimmed();
    QSet<QString> taken;
    for (const Bin &bin : m_bins)
        if (bin.parent == parent)
            taken.insert(bin.name);
    for (int n = 1; taken.contains(unique); ++n)
        unique = QString("%1 %2").arg(name.trimmed().isEmpty() ? tr("Bin") : name.trimmed()).arg(n, 2, 10, QChar('0'));
    m_bins.append(Bin{id, unique, parent});
    m_binIndex.clear();
    // A folder import makes a bin per subfolder: announced once at its end.
    if (m_quietBins > 0) {
        m_binsPending = true;
        return id;
    }
    emit organizationChanged();
    emit edited();
    bump();
    return id;
}

bool MediaPool::renameBin(int id, const QString &name)
{
    for (Bin &bin : m_bins)
        if (bin.id == id && !name.trimmed().isEmpty() && bin.name != name.trimmed()) {
            bin.name = name.trimmed();
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

bool MediaPool::deleteBin(int id)
{
    const int index = [&] {
        for (int i = 0; i < m_bins.size(); ++i)
            if (m_bins[i].id == id)
                return i;
        return -1;
    }();
    if (index < 0)
        return false;
    const int parent = m_bins[index].parent;
    for (Bin &bin : m_bins)
        if (bin.parent == id)
            bin.parent = parent;
    for (auto it = m_binOf.begin(); it != m_binOf.end(); ++it)
        if (it.value() == id)
            it.value() = parent;
    m_bins.removeAt(index);
    m_binIndex.clear();
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

bool MediaPool::moveToBin(const QStringList &keys, int bin)
{
    if (bin && binName(bin).isNull())
        return false;
    bool changed = false;
    for (const QString &key : keys) {
        if (key.startsWith("bin:")) {
            changed |= moveBin(key.mid(4).toInt(), bin);
            continue;
        }
        if (m_binOf.value(key, 0) == bin)
            continue;
        if (bin)
            m_binOf.insert(key, bin);
        else
            m_binOf.remove(key);
        if (const int row = rowOf(key); row >= 0)
            emit dataChanged(index(row), index(row), {BinRole});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
    return changed;
}

bool MediaPool::moveBin(int id, int parent)
{
    // A bin can't go inside itself or its own children.
    if (id == parent || (parent && isInside(parent, id)))
        return false;
    for (Bin &bin : m_bins)
        if (bin.id == id && bin.parent != parent) {
            bin.parent = parent;
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

void MediaPool::setLabel(const QStringList &keys, int label)
{
    bool changed = false;
    for (const QString &key : keys) {
        if (m_labelOf.value(key, -1) == label)
            continue;
        if (label < 0)
            m_labelOf.remove(key);
        else
            m_labelOf.insert(key, label);
        if (const int row = rowOf(key); row >= 0)
            emit dataChanged(index(row), index(row), {LabelRole});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

void MediaPool::setHidden(const QStringList &keys, bool hidden)
{
    bool changed = false;
    for (const QString &key : keys)
        changed |= hidden ? (m_hidden.contains(key) ? false : (m_hidden.insert(key), true)) : m_hidden.remove(key);
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

void MediaPool::setAudioFormat(const QStringList &paths, int format)
{
    format = std::clamp(format, -1, 5);
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || audioFormat(path) == format)
            continue;
        if (format < 0)
            m_audioFormats.remove(path);
        else
            m_audioFormats.insert(path, format);
        if (format != 5)
            m_channelMaps.remove(path);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

QVariantMap MediaPool::setAudioChannelMap(const QStringList &paths, const QVariantList &map)
{
    int maxReq = 0;
    for (const QVariant &v : map) {
        const QVariantMap row = v.toMap();
        maxReq = std::max(maxReq, row.value("left").toInt() + 1);
        if (row.value("kind").toString() == QLatin1String("stereo"))
            maxReq = std::max(maxReq, row.value("right").toInt() + 1);
    }
    int applied = 0, skipped = 0;
    bool changed = false;
    for (const QString &path : paths) {
        const MediaInfo *inf = info(path);
        if (!inf || !inf->hasAudio || (!map.isEmpty() && inf->channels < maxReq)) {
            ++skipped;
            continue;
        }
        if (map.isEmpty()) {
            m_channelMaps.remove(path);
            if (m_audioFormats.value(path, -1) == 5)
                m_audioFormats.remove(path);
        } else {
            m_channelMaps.insert(path, map);
            m_audioFormats.insert(path, 5);
        }
        ++applied;
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
    return {{"applied", applied}, {"skipped", skipped}};
}

void MediaPool::setMasterSpeed(const QStringList &paths, double speed, bool reverse)
{
    speed = std::clamp(speed, 0.01, 100.0);
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || (std::abs(masterSpeed(path) - speed) < 1e-9 && masterReverse(path) == reverse))
            continue;
        if (std::abs(speed - 1) < 1e-9 && !reverse)
            m_masterSpeeds.remove(path);
        else
            m_masterSpeeds.insert(path, {speed, reverse});
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        bump();
    }
}

bool MediaPool::addMarker(const QString &path, qint64 us)
{
    if (path.isEmpty() || us < 0 || m_markersReadOnly)
        return false;
    QVariantList &list = m_markers[path];
    for (const QVariant &v : std::as_const(list))
        if (v.toMap().value("us").toLongLong() == us)
            return false;
    // In time order: inserted at its place (the sort copied two maps per
    // comparison).
    const auto at = std::find_if(list.begin(), list.end(), [us](const QVariant &v) { return v.toMap().value("us").toLongLong() > us; });
    list.insert(at, QVariantMap{{"us", us}, {"name", QString()}, {"comment", QString()}, {"color", 0}});
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

bool MediaPool::removeMarker(const QString &path, qint64 us)
{
    if (m_markersReadOnly)
        return false;
    auto it = m_markers.find(path);
    if (it == m_markers.end())
        return false;
    const qsizetype before = it->size();
    it->removeIf([us](const QVariant &v) { return v.toMap().value("us").toLongLong() == us; });
    if (it->size() == before)
        return false;
    if (it->isEmpty())
        m_markers.erase(it);
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

bool MediaPool::clearMarkers(const QString &path)
{
    if (m_markersReadOnly || !m_markers.remove(path))
        return false;
    ++m_markersRevision;
    emit markersChanged();
    emit edited();
    return true;
}

void MediaPool::setInputLut(const QStringList &paths, const QString &lut)
{
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || m_inputLuts.value(path) == lut)
            continue;
        if (lut.isEmpty())
            m_inputLuts.remove(path);
        else
            m_inputLuts.insert(path, lut);
        colorpipe::setInputLut(path, lut);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        emit sourceSettingsChanged();
        bump();
    }
}

void MediaPool::setColorOverride(const QStringList &paths, int transfer)
{
    bool changed = false;
    for (const QString &path : paths) {
        if (rowOf(path) < 0 || colorOverride(path) == transfer)
            continue;
        if (transfer < 0)
            m_colorOverrides.remove(path);
        else
            m_colorOverrides.insert(path, transfer);
        colorpipe::setLogOverride(path, transfer);
        changed = true;
    }
    if (changed) {
        emit organizationChanged();
        emit edited();
        emit sourceSettingsChanged();
        bump();
    }
}

int MediaPool::detectedLog(const QString &path) const
{
    // The import probe sniffs it beside the probe; this only reads that
    // answer (the file read, 8 MB from the head and 4 from the tail, ran on
    // the GUI thread from every Color Space cell). Not known yet: asked on
    // a worker once, logRevision says when it's in.
    const int known = colorpipe::cachedLogTransferFor(path);
    if (known >= 0 || path.isEmpty() || m_logPending.contains(path))
        return std::max(0, known);
    m_logPending.insert(path);
    QPointer<MediaPool> self(const_cast<MediaPool *>(this));
    ioPool()->start([self, path] {
        colorpipe::logTransferFor(path);
        QMetaObject::invokeMethod(qApp, [self, path] {
            if (!self)
                return;
            self->m_logPending.remove(path);
            ++self->m_logRevision;
            emit self->logRevisionChanged();
        }, Qt::QueuedConnection);
    });
    return 0;
}

QString MediaPool::logName(int transfer) const
{
    return transfer == 0 ? tr("Rec. 709") : colorpipe::logTransferName(transfer);
}

QVariantList MediaPool::colorSpaceChoices() const
{
    QVariantList list;
    for (int t : colorpipe::inputSpaces())
        list.append(t);
    return list;
}

QVariantList MediaPool::subclips() const
{
    QVariantList list;
    for (const Subclip &sub : m_subclips)
        list.append(QVariantMap{{"key", QString("subclip://%1").arg(sub.id)}, {"id", sub.id}, {"name", sub.name},
                                {"path", sub.path}, {"inUs", sub.inUs}, {"outUs", sub.outUs}});
    return list;
}

QString MediaPool::makeSubclip(const QString &path, const QString &name, qint64 inUs, qint64 outUs, int bin)
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    const MediaInfo &info = m_items[row].info;
    inUs = std::max<qint64>(0, inUs);
    if (outUs <= inUs)
        outUs = info.durationUs > 0 ? info.durationUs : inUs + 5'000'000;
    int id = 1;
    for (const Subclip &sub : m_subclips)
        id = std::max(id, sub.id + 1);
    m_subclips.append({id, name.trimmed().isEmpty() ? info.name + tr(".Subclip") : name.trimmed(), path, inUs, outUs});
    const QString key = QString("subclip://%1").arg(id);
    if (bin)
        m_binOf.insert(key, bin);
    emit organizationChanged();
    emit edited();
    bump();
    return key;
}

bool MediaPool::removeSubclip(const QString &key)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    const qsizetype before = m_subclips.size();
    m_subclips.removeIf([id](const Subclip &sub) { return sub.id == id; });
    if (m_subclips.size() == before)
        return false;
    m_binOf.remove(key);
    m_labelOf.remove(key);
    // Ids are reused (max + 1): a later subclip mustn't inherit this one's
    // hidden flag, freeform position or markers.
    m_hidden.remove(key);
    m_freeform.remove(key);
    m_markers.remove(key);
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

bool MediaPool::setSubclipRange(const QString &key, qint64 inUs, qint64 outUs)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    for (Subclip &sub : m_subclips) {
        if (sub.id != id)
            continue;
        const MediaInfo *media = info(sub.path);
        const qint64 length = media && media->durationUs > 0 ? media->durationUs : std::max(outUs, sub.outUs);
        inUs = std::clamp<qint64>(inUs, 0, std::max<qint64>(0, length - 1));
        outUs = std::clamp<qint64>(outUs, inUs + 1, length);
        if (inUs == sub.inUs && outUs == sub.outUs)
            return false;
        sub.inUs = inUs;
        sub.outUs = outUs;
        emit organizationChanged();
        emit edited();
        bump();
        return true;
    }
    return false;
}

bool MediaPool::renameSubclip(const QString &key, const QString &name)
{
    const int id = key.mid(QStringLiteral("subclip://").size()).toInt();
    for (Subclip &sub : m_subclips)
        if (sub.id == id && !name.trimmed().isEmpty()) {
            sub.name = name.trimmed();
            emit organizationChanged();
            emit edited();
            bump();
            return true;
        }
    return false;
}

void MediaPool::makeOffline(const QStringList &paths)
{
    QVector<int> rows;
    for (const QString &path : paths)
        if (const int row = rowOf(path); row >= 0 && !m_forcedOffline.contains(path)) {
            m_forcedOffline.insert(path);
            rows.append(row);
        }
    publishOffline();
    // Only the rows that went offline (every row was announced before).
    for (const int row : std::as_const(rows))
        emit dataChanged(index(row), index(row), {OfflineRole});
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::interpret(const QStringList &paths, int num, int den)
{
    for (const QString &path : paths) {
        const int row = rowOf(path);
        if (row < 0)
            continue;
        if (num > 0 && den > 0)
            m_interpreted.insert(path, {num, den});
        else
            m_interpreted.remove(path);
        MediaInfo::setInterpretedRate(path, num, den);
        add(MediaInfo::probe(path));
    }
    emit organizationChanged();
    emit edited();
    bump();
}

QVariantMap MediaPool::interpretation(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    const MediaInfo &info = m_items[row].info;
    const auto rate = m_interpreted.value(path, {0, 1});
    return {{"num", rate.first}, {"den", rate.second}, {"nativeNum", info.nativeFpsNum}, {"nativeDen", info.nativeFpsDen},
            {"pixelAspect", m_aspects.value(path, 0.0)}, {"nativePixelAspect", info.nativePixelAspect},
            {"fieldOrder", m_fieldOrders.value(path)}, {"nativeFieldOrder", info.nativeFieldOrder},
            {"alpha", m_alphaModes.value(path)}, {"hasAlpha", info.hasAlpha},
            {"hasVideo", info.hasVideo && !info.isStill}, {"isStill", info.isStill}};
}

void MediaPool::interpretFormat(const QStringList &paths, double pixelAspect, const QString &fieldOrder)
{
    for (const QString &path : paths) {
        if (rowOf(path) < 0)
            continue;
        if (pixelAspect > 0)
            m_aspects.insert(path, pixelAspect);
        else
            m_aspects.remove(path);
        if (fieldOrder.isEmpty())
            m_fieldOrders.remove(path);
        else
            m_fieldOrders.insert(path, fieldOrder);
        MediaInfo::setInterpretedAspect(path, pixelAspect);
        MediaInfo::setInterpretedFieldOrder(path, fieldOrder);
        add(MediaInfo::probe(path));
    }
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::interpretAlpha(const QStringList &paths, const QString &mode)
{
    for (const QString &path : paths) {
        if (rowOf(path) < 0)
            continue;
        if (mode == "ignore" || mode == "invert" || mode == "premultiplied")
            m_alphaModes.insert(path, mode);
        else
            m_alphaModes.remove(path);
        MediaInfo::setInterpretedAlpha(path, mode);
    }
    // Open decoders read the mode once; pictures decode again.
    emit sourceSettingsChanged();
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::clearInterpretations()
{
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        MediaInfo::setInterpretedRate(it.key(), 0, 1);
    m_interpreted.clear();
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        MediaInfo::setInterpretedAspect(it.key(), 0);
    m_aspects.clear();
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        MediaInfo::setInterpretedFieldOrder(it.key(), {});
    m_fieldOrders.clear();
    for (auto it = m_alphaModes.begin(); it != m_alphaModes.end(); ++it)
        MediaInfo::setInterpretedAlpha(it.key(), {});
    m_alphaModes.clear();
}

QVariantMap MediaPool::freeformPositions() const
{
    QVariantMap map;
    for (auto it = m_freeform.begin(); it != m_freeform.end(); ++it)
        map.insert(it.key(), QVariantMap{{"x", it->x()}, {"y", it->y()}});
    return map;
}

void MediaPool::setFreeformPositions(const QVariantMap &positions)
{
    bool changed = false;
    for (auto it = positions.begin(); it != positions.end(); ++it) {
        const QVariantMap p = it.value().toMap();
        // Tiles stay on the canvas: nothing left of or above its corner.
        const QPointF point(std::max(0.0, p.value("x").toDouble()), std::max(0.0, p.value("y").toDouble()));
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()))
            continue;
        if (m_freeform.value(it.key(), QPointF(-1, -1)) != point) {
            m_freeform.insert(it.key(), point);
            changed = true;
        }
    }
    if (!changed)
        return;
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::clearFreeformPositions(const QStringList &keys)
{
    bool changed = false;
    for (const QString &key : keys)
        changed |= m_freeform.remove(key) > 0;
    if (!changed)
        return;
    emit organizationChanged();
    emit edited();
    bump();
}

void MediaPool::alignFreeformToGrid(const QStringList &keys, double cellW, double cellH)
{
    if (cellW <= 0 || cellH <= 0)
        return;
    // Top-left items claim their cells first; anything that would land on a
    // taken cell moves along the row to the next free one, so aligning never
    // stacks two tiles on top of each other.
    QStringList ordered;
    for (const QString &key : keys)
        if (m_freeform.contains(key))
            ordered.append(key);
    std::sort(ordered.begin(), ordered.end(), [this](const QString &a, const QString &b) {
        const QPointF pa = m_freeform.value(a), pb = m_freeform.value(b);
        return pa.y() != pb.y() ? pa.y() < pb.y() : pa.x() < pb.x();
    });
    QSet<QPair<int, int>> taken;
    QVariantMap next;
    for (const QString &key : ordered) {
        const QPointF p = m_freeform.value(key);
        int column = std::max(0, int(std::lround(p.x() / cellW)));
        const int row = std::max(0, int(std::lround(p.y() / cellH)));
        while (taken.contains({column, row}))
            ++column;
        taken.insert({column, row});
        next.insert(key, QVariantMap{{"x", column * cellW}, {"y", row * cellH}});
    }
    setFreeformPositions(next);
}

void MediaPool::resetFreeformToGrid(const QStringList &keys, int columns, double cellW, double cellH)
{
    columns = std::max(1, columns);
    QVariantMap next;
    for (int i = 0; i < keys.size(); ++i)
        next.insert(keys[i], QVariantMap{{"x", (i % columns) * cellW}, {"y", (i / columns) * cellH}});
    setFreeformPositions(next);
}

void MediaPool::setViewState(const QString &key, const QVariant &value)
{
    // JS arrays and objects arrive wrapped in a QJSValue, which
    // QJsonValue doesn't read; unwrap them first.
    const QVariant plain = value.metaType() == QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    const QJsonValue next = QJsonValue::fromVariant(plain);
    if (m_viewState.value(key) == next)
        return;
    if (next.isNull() || next.isUndefined())
        m_viewState.remove(key);
    else
        m_viewState.insert(key, next);
    viewStateMoved(key);
    emit edited();
}

void MediaPool::viewStateMoved(const QString &key)
{
    ++m_viewStateRevision;
    emit viewStateRevisionChanged();
    emit viewStateChanged(key);
}

void MediaPool::setFreeformTileSize(double size)
{
    size = std::clamp(size, 60.0, 400.0);
    if (std::abs(size - m_freeformTileSize) < 0.5)
        return;
    m_freeformTileSize = size;
    viewStateMoved(QStringLiteral("freeformTileSize"));
    emit edited();
}

void MediaPool::publishOffline()
{
    Compositor::setForcedOffline(m_forcedOffline);
    updateOffline();
}

QJsonObject MediaPool::organization() const
{
    QJsonArray binArray;
    for (const Bin &bin : m_bins)
        binArray.append(QJsonObject{{"id", bin.id}, {"name", bin.name}, {"parent", bin.parent}});
    QJsonObject placement, labels;
    for (auto it = m_binOf.begin(); it != m_binOf.end(); ++it)
        placement.insert(it.key(), it.value());
    for (auto it = m_labelOf.begin(); it != m_labelOf.end(); ++it)
        labels.insert(it.key(), it.value());
    QJsonArray subclipArray;
    for (const Subclip &sub : m_subclips)
        subclipArray.append(QJsonObject{{"id", sub.id}, {"name", sub.name}, {"path", sub.path},
                                        {"in", double(sub.inUs)}, {"out", double(sub.outUs)}});
    QJsonArray offline;
    for (const QString &path : m_forcedOffline)
        offline.append(path);
    QJsonArray hidden;
    for (const QString &key : m_hidden)
        hidden.append(key);
    QJsonObject colorOverrides;
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorOverrides.insert(it.key(), it.value());
    QJsonObject audioFormats;
    for (auto it = m_audioFormats.begin(); it != m_audioFormats.end(); ++it)
        audioFormats.insert(it.key(), it.value());
    QJsonObject channelMaps;
    for (auto it = m_channelMaps.begin(); it != m_channelMaps.end(); ++it)
        channelMaps.insert(it.key(), QJsonArray::fromVariantList(it.value()));
    QJsonObject inputLuts;
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        inputLuts.insert(it.key(), it.value());
    QJsonObject markers;
    for (auto it = m_markers.begin(); it != m_markers.end(); ++it)
        markers.insert(it.key(), QJsonArray::fromVariantList(it.value()));
    QJsonObject masterSpeeds;
    for (auto it = m_masterSpeeds.begin(); it != m_masterSpeeds.end(); ++it)
        masterSpeeds.insert(it.key(), QJsonArray{it->first, it->second});
    QJsonObject interpret;
    for (auto it = m_interpreted.begin(); it != m_interpreted.end(); ++it)
        interpret.insert(it.key(), QJsonArray{it->first, it->second});
    QJsonObject aspects, fields;
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        aspects.insert(it.key(), it.value());
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        fields.insert(it.key(), it.value());
    QJsonObject alphas;
    for (auto it = m_alphaModes.begin(); it != m_alphaModes.end(); ++it)
        alphas.insert(it.key(), it.value());
    QJsonObject positions;
    for (auto it = m_freeform.begin(); it != m_freeform.end(); ++it)
        positions.insert(it.key(), QJsonArray{it->x(), it->y()});
    auto layeredJson = [this] {
        QJsonObject layered;
        for (auto it = m_layered.begin(); it != m_layered.end(); ++it)
            layered.insert(it.key(), it.value());
        return layered;
    };
    QJsonObject out{{"bins", binArray}, {"placement", placement}, {"labels", labels}, {"hidden", hidden}, {"colorOverride", colorOverrides}, {"audioFormat", audioFormats}, {"channelMaps", channelMaps}, {"masterSpeed", masterSpeeds}, {"inputLut", inputLuts}, {"mediaMarkers", markers},
                    {"subclips", subclipArray}, {"offline", offline}, {"interpret", interpret},
                    {"pixelAspect", aspects}, {"fieldOrder", fields}, {"alphaMode", alphas},
                    {"freeform", QJsonObject{{"positions", positions}, {"tileSize", m_freeformTileSize}}},
                    {"viewState", m_viewState}, {"offlineFiles", offlineFilesJson()}, {"imageEdits", imageedit::recipes()},
                    {"layered", layeredJson()}};
    for (auto it = m_unknownOrganization.begin(); it != m_unknownOrganization.end(); ++it)
        if (!out.contains(it.key()))
            out.insert(it.key(), it.value());
    return out;
}

void MediaPool::setOrganization(const QJsonObject &json, bool later)
{
    // Image editor recipes; a project without any has none.
    imageedit::setRecipes(json.value("imageEdits").toObject());
    m_bins.clear();
    m_binIndex.clear();
    m_binOf.clear();
    m_labelOf.clear();
    QSet<int> ids;
    for (const QJsonValue value : json.value("bins").toArray()) {
        const QJsonObject object = value.toObject();
        const int id = object.value("id").toInt();
        if (id <= 0 || ids.contains(id))
            continue;
        ids.insert(id);
        m_bins.append(Bin{id, object.value("name").toString(tr("Bin")), object.value("parent").toInt()});
        m_binIndex.clear();
    }
    // Parents that don't exist, or that loop back, fall to the root.
    for (Bin &bin : m_bins) {
        if (!ids.contains(bin.parent))
            bin.parent = 0;
        int walk = bin.parent;
        for (int guard = 0; walk && guard <= m_bins.size(); ++guard) {
            if (walk == bin.id) {
                bin.parent = 0;
                break;
            }
            walk = binParent(walk);
        }
    }
    const QJsonObject placement = json.value("placement").toObject();
    for (auto it = placement.begin(); it != placement.end(); ++it)
        if (ids.contains(it.value().toInt()))
            m_binOf.insert(it.key(), it.value().toInt());
    const QJsonObject labels = json.value("labels").toObject();
    for (auto it = labels.begin(); it != labels.end(); ++it)
        if (it.value().toInt(-1) >= 0)
            m_labelOf.insert(it.key(), it.value().toInt());
    m_subclips.clear();
    // A repeated id (a hand merge, a team merge's "keep both") is renumbered
    // past the highest, so each subclip keeps an address of its own.
    QSet<int> subclipIds;
    int topId = 0;
    for (const QJsonValue value : json.value("subclips").toArray())
        topId = std::max(topId, value.toObject().value("id").toInt());
    for (const QJsonValue value : json.value("subclips").toArray()) {
        const QJsonObject o = value.toObject();
        int id = o.value("id").toInt();
        if (id <= 0 || o.value("path").toString().isEmpty())
            continue;
        if (subclipIds.contains(id))
            id = ++topId;
        subclipIds.insert(id);
        m_subclips.append({id, o.value("name").toString(), o.value("path").toString(), qint64(o.value("in").toDouble()),
                           qint64(o.value("out").toDouble())});
    }
    m_forcedOffline.clear();
    for (const QJsonValue value : json.value("offline").toArray())
        m_forcedOffline.insert(value.toString());
    m_hidden.clear();
    for (const QJsonValue value : json.value("hidden").toArray())
        m_hidden.insert(value.toString());
    for (auto it = m_colorOverrides.begin(); it != m_colorOverrides.end(); ++it)
        colorpipe::setLogOverride(it.key(), -1);
    m_colorOverrides.clear();
    const QJsonObject colorOverrides = json.value("colorOverride").toObject();
    for (auto it = colorOverrides.begin(); it != colorOverrides.end(); ++it) {
        m_colorOverrides.insert(it.key(), it.value().toInt());
        colorpipe::setLogOverride(it.key(), it.value().toInt());
    }
    m_audioFormats.clear();
    const QJsonObject audioFormats = json.value("audioFormat").toObject();
    for (auto it = audioFormats.begin(); it != audioFormats.end(); ++it)
        m_audioFormats.insert(it.key(), std::clamp(it.value().toInt(), -1, 5));
    m_channelMaps.clear();
    const QJsonObject channelMaps = json.value("channelMaps").toObject();
    for (auto it = channelMaps.begin(); it != channelMaps.end(); ++it)
        m_channelMaps.insert(it.key(), it.value().toArray().toVariantList());
    for (auto it = m_inputLuts.begin(); it != m_inputLuts.end(); ++it)
        colorpipe::setInputLut(it.key(), {});
    m_inputLuts.clear();
    const QJsonObject inputLuts = json.value("inputLut").toObject();
    for (auto it = inputLuts.begin(); it != inputLuts.end(); ++it)
        if (!it.value().toString().isEmpty()) {
            m_inputLuts.insert(it.key(), it.value().toString());
            colorpipe::setInputLut(it.key(), it.value().toString());
        }
    m_markers.clear();
    const QJsonObject markers = json.value("mediaMarkers").toObject();
    for (auto it = markers.begin(); it != markers.end(); ++it)
        if (const QVariantList list = it.value().toArray().toVariantList(); !list.isEmpty())
            m_markers.insert(it.key(), list);
    ++m_markersRevision;
    emit markersChanged();
    m_masterSpeeds.clear();
    const QJsonObject masterSpeeds = json.value("masterSpeed").toObject();
    for (auto it = masterSpeeds.begin(); it != masterSpeeds.end(); ++it) {
        const QJsonArray pair = it.value().toArray();
        m_masterSpeeds.insert(it.key(), {std::clamp(pair.at(0).toDouble(1), 0.01, 100.0), pair.at(1).toBool()});
    }
    emit sourceSettingsChanged();
    publishOffline();
    QSet<QString> reprobe;
    for (auto it = m_aspects.begin(); it != m_aspects.end(); ++it)
        reprobe.insert(it.key());
    for (auto it = m_fieldOrders.begin(); it != m_fieldOrders.end(); ++it)
        reprobe.insert(it.key());
    clearInterpretations();
    const QJsonObject interpret = json.value("interpret").toObject();
    for (auto it = interpret.begin(); it != interpret.end(); ++it) {
        const QJsonArray rate = it.value().toArray();
        if (rate.at(0).toInt() > 0 && rate.at(1).toInt() > 0 && rowOf(it.key()) >= 0) {
            m_interpreted.insert(it.key(), {rate.at(0).toInt(), rate.at(1).toInt()});
            MediaInfo::setInterpretedRate(it.key(), rate.at(0).toInt(), rate.at(1).toInt());
            reprobe.insert(it.key());
        }
    }
    const QJsonObject aspects = json.value("pixelAspect").toObject();
    for (auto it = aspects.begin(); it != aspects.end(); ++it)
        if (it.value().toDouble() > 0 && rowOf(it.key()) >= 0) {
            m_aspects.insert(it.key(), it.value().toDouble());
            MediaInfo::setInterpretedAspect(it.key(), it.value().toDouble());
            reprobe.insert(it.key());
        }
    const QJsonObject fields = json.value("fieldOrder").toObject();
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (QStringList{"none", "upper", "lower"}.contains(it.value().toString()) && rowOf(it.key()) >= 0) {
            m_fieldOrders.insert(it.key(), it.value().toString());
            MediaInfo::setInterpretedFieldOrder(it.key(), it.value().toString());
            reprobe.insert(it.key());
        }
    const QJsonObject alphas = json.value("alphaMode").toObject();
    for (auto it = alphas.begin(); it != alphas.end(); ++it)
        if (QStringList{"ignore", "invert", "premultiplied"}.contains(it.value().toString()) && rowOf(it.key()) >= 0) {
            m_alphaModes.insert(it.key(), it.value().toString());
            MediaInfo::setInterpretedAlpha(it.key(), it.value().toString());
        }
    // Stills made from PSD layers: made again from the PSD when the cache
    // lost them or the PSD was saved since.
    m_layered.clear();
    const QJsonObject layered = json.value("layered").toObject();
    for (auto it = layered.begin(); it != layered.end(); ++it) {
        const QJsonObject spec = it.value().toObject();
        m_layered.insert(it.key(), spec);
        if (later) {
            // The stat, the PSD decode and the PNG write on a worker; the
            // still's row is probed again when it's made.
            QPointer<MediaPool> self(this);
            const QString still = it.key();
            ioPool()->start([self, still, spec] {
                const QFileInfo made(still), source(spec.value("psd").toString());
                if (!source.isFile() || (made.exists() && source.lastModified() <= made.lastModified()) || !renderLayered(still, spec))
                    return;
                const MediaInfo info = MediaInfo::probe(still);
                QMetaObject::invokeMethod(qApp, [self, still, info] {
                    if (self)
                        self->applyReprobe(still, info);
                }, Qt::QueuedConnection);
            });
            continue;
        }
        const QFileInfo still(it.key()), source(spec.value("psd").toString());
        if (source.isFile() && (!still.exists() || source.lastModified() > still.lastModified()) && renderLayered(it.key(), spec)
            && rowOf(it.key()) >= 0)
            reprobe.insert(it.key());
    }
    // Files that were interpreted before, or are now, probe again so their
    // rate and size match what the project says.
    for (const QString &path : reprobe)
        if (rowOf(path) >= 0) {
            if (later)
                reprobeLater(path);
            else
                add(MediaInfo::probe(path));
        }
    m_freeform.clear();
    const QJsonObject freeform = json.value("freeform").toObject();
    const QJsonObject positions = freeform.value("positions").toObject();
    for (auto it = positions.begin(); it != positions.end(); ++it) {
        const QJsonArray p = it.value().toArray();
        if (p.size() == 2)
            m_freeform.insert(it.key(), QPointF(std::max(0.0, p.at(0).toDouble()), std::max(0.0, p.at(1).toDouble())));
    }
    m_freeformTileSize = std::clamp(freeform.value("tileSize").toDouble(150), 60.0, 400.0);
    m_viewState = json.value("viewState").toObject();
    // Preserve unknown organization keys from newer A1Edit versions so saving never drops them.
    static const QSet<QString> knownOrgKeys{
        "bins", "placement", "labels", "hidden", "colorOverride", "audioFormat", "channelMaps",
        "masterSpeed", "inputLut", "mediaMarkers", "subclips", "offline", "interpret",
        "pixelAspect", "fieldOrder", "alphaMode", "freeform", "viewState", "offlineFiles",
        "imageEdits", "layered"
    };
    m_unknownOrganization = {};
    for (auto it = json.begin(); it != json.end(); ++it)
        if (!knownOrgKeys.contains(it.key()))
            m_unknownOrganization.insert(it.key(), it.value());
    restoreOfflineFiles(json.value("offlineFiles").toObject());
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(m_items.size() - 1), {BinRole, LabelRole, OfflineRole});
    emit organizationChanged();
    viewStateMoved({});
    bump();
}

QJsonObject MediaPool::remapOrganization(const QJsonObject &json, const QHash<QString, QString> &paths)
{
    QJsonObject result = json;
    for (const char *section : {"placement", "labels"}) {
        QJsonObject remapped;
        const QJsonObject object = json.value(section).toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            remapped.insert(paths.value(it.key(), it.key()), it.value());
        result.insert(section, remapped);
    }
    QJsonArray subclips;
    for (const QJsonValue value : json.value("subclips").toArray()) {
        QJsonObject o = value.toObject();
        o.insert("path", paths.value(o.value("path").toString(), o.value("path").toString()));
        subclips.append(o);
    }
    result.insert("subclips", subclips);
    QJsonArray offline;
    for (const QJsonValue value : json.value("offline").toArray())
        offline.append(paths.value(value.toString(), value.toString()));
    result.insert("offline", offline);
    QJsonObject interpret;
    const QJsonObject old = json.value("interpret").toObject();
    for (auto it = old.begin(); it != old.end(); ++it)
        interpret.insert(paths.value(it.key(), it.key()), it.value());
    result.insert("interpret", interpret);
    // Every per-file section follows the relocation (hidden items, color
    // overrides, input LUTs, audio formats, master speeds and layered PSD
    // stills stayed on the old paths).
    QJsonArray hidden;
    for (const QJsonValue value : json.value("hidden").toArray())
        hidden.append(paths.value(value.toString(), value.toString()));
    result.insert("hidden", hidden);
    for (const char *section : {"pixelAspect", "fieldOrder", "alphaMode", "offlineFiles", "imageEdits", "mediaMarkers",
                                "colorOverride", "inputLut", "audioFormat", "channelMaps", "masterSpeed", "layered"}) {
        QJsonObject remapped;
        const QJsonObject object = json.value(section).toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            remapped.insert(paths.value(it.key(), it.key()), it.value());
        result.insert(section, remapped);
    }
    QJsonObject freeform = json.value("freeform").toObject();
    QJsonObject positions;
    const QJsonObject oldPositions = freeform.value("positions").toObject();
    for (auto it = oldPositions.begin(); it != oldPositions.end(); ++it)
        positions.insert(paths.value(it.key(), it.key()), it.value());
    freeform.insert("positions", positions);
    result.insert("freeform", freeform);
    return result;
}

// ---- Offline files ----------------------------------------------------------------

MediaInfo MediaPool::offlineInfo(const QString &path, const QJsonObject &spec)
{
    MediaInfo info;
    info.path = path;
    info.name = QFileInfo(path).fileName();
    info.valid = true; // a placeholder the timeline can cut with; m_forcedOffline keeps it offline
    info.hasVideo = spec.value("hasVideo").toBool(true);
    info.hasAudio = spec.value("hasAudio").toBool(true);
    if (!info.hasVideo && !info.hasAudio)
        info.hasVideo = true;
    info.width = std::clamp(spec.value("width").toInt(1920), 16, 16384);
    info.height = std::clamp(spec.value("height").toInt(1080), 16, 16384);
    info.fpsNum = std::max(1, spec.value("fpsNum").toInt(30));
    info.fpsDen = std::max(1, spec.value("fpsDen").toInt(1));
    info.nativeFpsNum = info.fpsNum;
    info.nativeFpsDen = info.fpsDen;
    info.durationUs = std::max<qint64>(1000, qint64(spec.value("durationUs").toDouble(10e6)));
    info.sampleRate = info.hasAudio ? std::max(8000, spec.value("sampleRate").toInt(48000)) : 0;
    info.channels = info.hasAudio ? std::clamp(spec.value("channels").toInt(2), 1, 32) : 0;
    return info;
}

QString MediaPool::addOfflineFile(const QVariantMap &spec, int bin)
{
    QString name = spec.value("name").toString().trimmed();
    name.replace('/', '_');
    if (name.isEmpty())
        name = tr("Offline File");
    QString folder = spec.value("folder").toString();
    if (folder.isEmpty() || !QFileInfo(folder).isDir())
        folder = QDir::homePath();
    // Each needs a path of its own: Link Media matches by it.
    QString path = QDir(folder).filePath(name);
    for (int n = 2; rowOf(path) >= 0 || QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1 %2").arg(name).arg(n));
    QJsonObject json = QJsonObject::fromVariantMap(spec);
    json.remove("name");
    json.remove("folder");
    m_offlineFiles.insert(path, json);
    add(offlineInfo(path, json));
    m_forcedOffline.insert(path);
    publishOffline();
    if (bin > 0)
        m_binOf.insert(path, bin);
    emit dataChanged(index(rowOf(path)), index(rowOf(path)), {OfflineRole, BinRole});
    emit organizationChanged();
    emit edited();
    return path;
}

QVariantMap MediaPool::offlineSpec(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return {};
    QVariantMap spec = m_offlineFiles.value(path).toVariantMap();
    const MediaInfo &info = m_items[row].info;
    // Missing media without a spec of its own shows what the last probe knew.
    if (spec.isEmpty() && info.valid)
        spec = QVariantMap{{"width", info.width}, {"height", info.height}, {"fpsNum", info.fpsNum}, {"fpsDen", info.fpsDen},
                           {"durationUs", double(info.durationUs)}, {"hasVideo", info.hasVideo}, {"hasAudio", info.hasAudio},
                           {"sampleRate", info.sampleRate}, {"channels", info.channels}};
    spec.insert("name", info.name.isEmpty() ? QFileInfo(path).fileName() : info.name);
    spec.insert("path", path);
    spec.insert("offlineFile", m_offlineFiles.contains(path));
    return spec;
}

bool MediaPool::editOfflineFile(const QString &path, const QVariantMap &spec)
{
    const int row = rowOf(path);
    if (row < 0 || !offlinePaths().contains(path))
        return false;
    QJsonObject json = QJsonObject::fromVariantMap(spec);
    for (const char *key : {"name", "folder", "path", "offlineFile"})
        json.remove(key);
    m_offlineFiles.insert(path, json);
    m_items[row].info = offlineInfo(path, json);
    m_forcedOffline.insert(path);
    publishOffline();
    emit dataChanged(index(row), index(row));
    emit organizationChanged();
    emit edited();
    bump();
    return true;
}

QJsonObject MediaPool::offlineFilesJson() const
{
    QJsonObject json;
    for (auto it = m_offlineFiles.begin(); it != m_offlineFiles.end(); ++it)
        json.insert(it.key(), it.value());
    return json;
}

void MediaPool::restoreOfflineFiles(const QJsonObject &json)
{
    m_offlineFiles.clear();
    for (auto it = json.begin(); it != json.end(); ++it) {
        const int row = rowOf(it.key());
        if (row < 0)
            continue;
        m_offlineFiles.insert(it.key(), it.value().toObject());
        // Still offline: the placeholder's format stands in for the file's.
        if (m_forcedOffline.contains(it.key()) || !m_items[row].info.valid) {
            m_items[row].info = offlineInfo(it.key(), it.value().toObject());
            m_forcedOffline.insert(it.key());
        }
    }
    publishOffline();
}

bool MediaPool::findFaces(const QStringList &paths)
{
    if (m_findingFaces)
        return false;
    // What to look through: video and stills, with how long each runs.
    QVector<QPair<QString, qint64>> sources;
    for (const Item &item : m_items) {
        if (!item.info.hasVideo || (!paths.isEmpty() && !paths.contains(item.info.path)))
            continue;
        sources.append({item.info.path, item.info.durationUs});
    }
    m_findingFaces = true;
    m_findFacesDone = 0;
    m_findFacesCancel = std::make_shared<std::atomic<bool>>(false);
    emit findFacesProgress();
    QPointer<MediaPool> self(this);
    const auto cancel = m_findFacesCancel;
    QThread *worker = QThread::create([self, cancel, sources] {
        QStringList found;
        for (int i = 0; i < sources.size() && !cancel->load(); ++i) {
            const auto &[path, durationUs] = sources[i];
            VideoDecoder decoder(path, false);
            if (decoder.isOpen()) {
                // Seven looks spread through the clip (one for a still).
                const int looks = durationUs > 0 ? 7 : 1;
                for (int k = 0; k < looks && !cancel->load(); ++k) {
                    const qint64 at = durationUs > 0 ? qint64(durationUs * (k + 0.5) / looks) : 0;
                    if (!facefind::faces(decoder.frameAt(at, QSize(320, 320))).isEmpty()) {
                        found.append(path);
                        break;
                    }
                }
            } else if (const QImage still(path); !still.isNull() && !facefind::faces(still).isEmpty()) {
                found.append(path);
            }
            const double done = double(i + 1) / sources.size();
            QMetaObject::invokeMethod(self, [self, done] {
                if (self) {
                    self->m_findFacesDone = done;
                    emit self->findFacesProgress();
                }
            }, Qt::QueuedConnection);
        }
        const int searched = int(sources.size());
        QMetaObject::invokeMethod(self, [self, found, searched] {
            if (!self)
                return;
            self->m_findingFaces = false;
            emit self->findFacesProgress();
            emit self->facesFound(found, searched);
            emit self->message(found.isEmpty() ? tr("Find Faces: no faces in %n item(s)", "", searched)
                                               : tr("Find Faces: faces in %1 of %n item(s)", "", searched).arg(found.size()));
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

void MediaPool::cancelFindFaces()
{
    if (m_findFacesCancel)
        m_findFacesCancel->store(true);
}

QVariantMap MediaPool::rawSdkStatus() const
{
    QVariantMap out;
    for (const auto &[key, vendor] : {std::pair{"braw", rawsdk::Braw}, std::pair{"r3d", rawsdk::R3d}}) {
        QString error;
        const bool loaded = rawsdk::load(vendor, &error);
        out.insert(key, QVariantMap{{"built", rawsdk::built(vendor)}, {"loaded", loaded}, {"text", loaded ? rawsdk::status(vendor) : error}});
    }
    return out;
}

QVariantMap MediaPool::layeredFile(const QString &path)
{
    const psd::Document doc = psd::read(path, false);
    if (!doc.valid)
        return {{"valid", false}, {"error", doc.error}};
    QVariantList layers;
    for (int i = 0; i < doc.layers.size(); ++i) {
        const psd::Layer &layer = doc.layers[i];
        layers.append(QVariantMap{{"index", i}, {"name", layer.name}, {"folder", layer.folder}, {"visible", layer.visible},
                                  {"x", layer.rect.x()}, {"y", layer.rect.y()}, {"width", layer.rect.width()},
                                  {"height", layer.rect.height()}, {"opacity", layer.opacity}});
    }
    return {{"valid", true}, {"width", doc.size.width()}, {"height", doc.size.height()}, {"depth", doc.depth}, {"layers", layers}};
}

// The layers a spec names, found by index while the name still matches and
// by name when the PSD's layers moved.
static QList<int> specLayers(const psd::Document &doc, const QJsonObject &spec)
{
    QList<int> found;
    for (const QJsonValue value : spec.value("layers").toArray()) {
        const QJsonObject layer = value.toObject();
        const int index = layer.value("index").toInt(-1);
        const QString name = layer.value("name").toString();
        if (index >= 0 && index < doc.layers.size() && doc.layers[index].name == name) {
            found.append(index);
            continue;
        }
        for (int i = 0; i < doc.layers.size(); ++i)
            if (doc.layers[i].name == name) {
                found.append(i);
                break;
            }
    }
    return found;
}

bool MediaPool::renderLayered(const QString &still, const QJsonObject &spec)
{
    const psd::Document doc = psd::read(spec.value("psd").toString());
    if (!doc.valid)
        return false;
    const QList<int> layers = specLayers(doc, spec);
    if (layers.isEmpty())
        return false;
    const QImage image = psd::merge(doc, layers);
    QDir().mkpath(QFileInfo(still).absolutePath());
    return !image.isNull() && image.save(still, "PNG");
}

// The heavy half of a layered import, safe on a worker: the PSD read, the
// merges and the PNG writes. Every still with how to make it again.
struct LayeredWrite {
    QString error;
    QList<QPair<QString, QJsonObject>> stills; // path, layer spec
    QSize size;
    QString name;
    bool separate = false; // individual / sequence: a bin of their own
};

namespace {
LayeredWrite writeLayered(const QString &source, const QString &mode, const QVariantList &layers, const QString &cacheFolder)
{
    LayeredWrite out;
    const psd::Document doc = psd::read(source);
    if (!doc.valid) {
        out.error = doc.error;
        return out;
    }
    QList<int> chosen;
    for (const QVariant &value : layers)
        if (const int i = value.toInt(); i >= 0 && i < doc.layers.size() && !chosen.contains(i))
            chosen.append(i);
    std::sort(chosen.begin(), chosen.end());
    if (chosen.isEmpty()) {
        out.error = MediaPool::tr("Pick at least one layer.");
        return out;
    }
    // The stills live in the cache folder, one folder per PSD; the project
    // keeps how to make them again.
    const QFileInfo info(source);
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    QDir folder(cacheFolder + "/Layered Files/" + info.completeBaseName() + "-" + hash);
    folder.mkpath(".");
    auto safe = [](QString name) {
        static const QRegularExpression bad(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
        name.replace(bad, "_");
        name = name.trimmed();
        return name.isEmpty() ? QStringLiteral("Layer") : name.left(120);
    };
    auto layerSpec = [&](const QList<int> &list) {
        QJsonArray array;
        for (const int i : list)
            array.append(QJsonObject{{"index", i}, {"name", doc.layers[i].name}});
        return QJsonObject{{"psd", source}, {"layers", array}};
    };
    auto make = [&](const QString &name, const QList<int> &list) {
        const QString still = folder.filePath(name + ".png");
        const QImage image = psd::merge(doc, list);
        if (!image.isNull() && image.save(still, "PNG"))
            out.stills.append({still, layerSpec(list)});
    };
    if (mode == "merged") {
        make(info.completeBaseName() + " Merged", chosen);
    } else if (mode == "individual" || mode == "sequence") {
        out.separate = true;
        QSet<QString> used;
        for (const int i : chosen) {
            QString name = safe(doc.layers[i].name);
            for (int n = 2; used.contains(name.toLower()); ++n)
                name = safe(doc.layers[i].name) + QString(" %1").arg(n);
            used.insert(name.toLower());
            make(name, {i});
        }
    } else {
        out.error = MediaPool::tr("Unknown import mode %1.").arg(mode);
        return out;
    }
    out.size = doc.size;
    out.name = info.completeBaseName();
    return out;
}
}

QVariantMap MediaPool::importLayered(const QString &path, const QString &mode, const QVariantList &layers, int bin)
{
    const QString source = QFileInfo(path).absoluteFilePath();
    if (mode == "document") {
        if (!addNow(source, bin))
            return {{"error", tr("%1 can't be read.").arg(QFileInfo(source).fileName())}};
        return {{"paths", QStringList{source}}, {"bin", bin}};
    }
    return placeLayered(source, writeLayered(source, mode, layers, Compositor::cacheDirectoryPath()), bin);
}

bool MediaPool::importLayeredLater(const QString &path, const QString &mode, const QVariantList &layers, int bin)
{
    const QString source = QFileInfo(path).absoluteFilePath();
    if (mode == "document") {
        QVariantMap result = importLayered(source, mode, layers, bin);
        result.insert("source", source);
        emit layeredImported(result);
        return true;
    }
    ++m_pending;
    emit pendingChanged();
    QPointer<MediaPool> self(this);
    const QString cache = Compositor::cacheDirectoryPath();
    ioPool()->start([self, source, mode, layers, bin, cache] {
        const LayeredWrite written = writeLayered(source, mode, layers, cache);
        QMetaObject::invokeMethod(qApp, [self, source, written, bin] {
            if (!self)
                return;
            --self->m_pending;
            emit self->pendingChanged();
            emit self->layeredImported(self->placeLayered(source, written, bin));
        }, Qt::QueuedConnection);
    });
    return true;
}

QVariantMap MediaPool::placeLayered(const QString &source, const LayeredWrite &written, int bin)
{
    if (!written.error.isEmpty())
        return {{"error", written.error}, {"source", source}};
    const QFileInfo info(source);
    const int target = written.separate ? newBin(info.completeBaseName(), bin) : bin;
    QStringList imported;
    for (const auto &[still, spec] : written.stills) {
        m_layered.insert(still, spec);
        // A layer brought in again replaces its earlier still.
        if (rowOf(still) >= 0) {
            reprobe(still);
            moveToBin({still}, target);
            imported.append(still);
        } else if (addNow(still, target)) {
            imported.append(still);
        }
    }
    if (imported.isEmpty())
        return {{"error", tr("The layers of %1 can't be written to the cache folder.").arg(info.fileName())}, {"source", source}};
    emit organizationChanged();
    emit edited();
    return {{"paths", imported}, {"bin", target}, {"width", written.size.width()}, {"height", written.size.height()},
            {"name", written.name}, {"source", source}};
}

QString MediaPool::imageSequenceOf(const QString &file)
{
    return imageseq::patternFor(QFileInfo(file).absoluteFilePath());
}

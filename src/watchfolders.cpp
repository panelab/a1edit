#include "watchfolders.h"
#include "parallel.h"
#include <QCoreApplication>
#include <QPointer>

#include "apppaths.h"
#include "exporter.h"
#include "mediainfo.h"
#include "timelinestate.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace {

QString ledgerFile(const QString &folder)
{
    const QString dir = apppaths::writable(QStandardPaths::AppDataLocation) + "/watchfolders";
    QDir().mkpath(dir);
    return dir + "/" + QString::fromLatin1(QCryptographicHash::hash(folder.toUtf8(), QCryptographicHash::Sha1).toHex()) + ".json";
}

QString keyOf(const QFileInfo &info)
{
    return info.fileName() + "|" + QString::number(info.size()) + "|" + QString::number(info.lastModified().toMSecsSinceEpoch());
}

bool writeJson(const QString &path, const QJsonDocument &doc)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(doc.toJson(QJsonDocument::Compact));
    return file.commit();
}

}

WatchFolders::WatchFolders(Exporter *exporter, QObject *parent)
    : QObject(parent)
    , m_exporter(exporter)
    , m_watcher(new QFileSystemWatcher(this))
{
    m_settle.setInterval(1000);
    connect(&m_settle, &QTimer::timeout, this, &WatchFolders::check);
    // Handled files are written to the ledger a moment later, together (a
    // whole rewrite per file made 1,000 arrivals O(n^2) bytes).
    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(300);
    connect(&m_rescanTimer, &QTimer::timeout, this, &WatchFolders::rescanChanged);
    m_ledgerTimer.setSingleShot(true);
    m_ledgerTimer.setInterval(2000);
    connect(&m_ledgerTimer, &QTimer::timeout, this, &WatchFolders::saveDirtyLedgers);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &WatchFolders::folderChanged);
    if (m_exporter)
        connect(m_exporter, &Exporter::finished, this, &WatchFolders::finished);
    load();
    watchAll();
    // What arrived while the app was closed, scanned off the GUI thread so
    // large or network-mounted folders don't block startup.
    for (const Folder &f : std::as_const(m_folders))
        if (f.enabled)
            startAsyncScan(f.folder);
}

WatchFolders::~WatchFolders()
{
    saveDirtyLedgers();
}

void WatchFolders::saveDirtyLedgers()
{
    m_ledgerTimer.stop();
    for (const QString &folder : std::as_const(m_dirtyLedgers))
        saveLedger(folder);
    m_dirtyLedgers.clear();
}

QString WatchFolders::configFile()
{
    return apppaths::writable(QStandardPaths::GenericConfigLocation) + "/a1edit/watchfolders.json";
}

bool WatchFolders::isMedia(const QString &path)
{
    static const QSet<QString> extensions{"mp4", "mov", "m4v", "mkv", "webm", "avi", "mxf", "mts", "m2ts", "ts", "mpg", "mpeg",
                                          "wmv", "flv", "3gp", "dv", "gif", "wav", "aif", "aiff", "mp3", "m4a", "aac", "flac",
                                          "ogg", "opus", "png", "jpg", "jpeg", "webp", "bmp", "tif", "tiff", "svg", "exr", "dpx", "jp2", "psd", "braw", "r3d", "dng", "cine",
                                          "m2t", "vob", "wma", "caf", "bwf", "heic", "heif", "avif", "jxl", "tga", "ico", "icns"};
    const QFileInfo info(path);
    return !info.fileName().startsWith('.') && extensions.contains(info.suffix().toLower());
}

QString WatchFolders::outputPath(const QString &file, const QString &output, const QString &ext)
{
    const QString base = QFileInfo(file).completeBaseName();
    QString path = QDir(output).filePath(base + "." + ext);
    for (int n = 1; QFileInfo::exists(path); ++n)
        path = QDir(output).filePath(QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(ext));
    return path;
}

QVariantList WatchFolders::folders() const
{
    QVariantList out;
    for (const Folder &f : m_folders)
        out.append(QVariantMap{{"folder", f.folder}, {"output", f.output}, {"presetId", f.presetId},
                               {"presetName", f.presetName.isEmpty() ? Exporter::presetById(f.presetId).label : f.presetName},
                               {"settings", f.settings}, {"enabled", f.enabled}});
    return out;
}

const WatchFolders::Folder *WatchFolders::find(const QString &folder) const
{
    const QString clean = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    for (const Folder &f : m_folders)
        if (f.folder == clean)
            return &f;
    return nullptr;
}

bool WatchFolders::add(const QString &folder, const QString &presetId, const QVariantMap &settings, const QString &presetName,
                       const QString &output)
{
    const QString clean = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    if (!QFileInfo(clean).isDir() || find(clean) || Exporter::presetById(presetId).id.isEmpty())
        return false;
    Folder f;
    f.folder = clean;
    f.output = output.isEmpty() ? clean + "/Output" : QDir::cleanPath(QFileInfo(output).absoluteFilePath());
    f.presetId = presetId;
    f.presetName = presetName;
    f.settings = settings;
    // Encoding into the watched folder itself would encode the results again.
    if (f.output == clean)
        return false;
    QDir().mkpath(f.output);
    m_folders.append(f);
    // What is there already is left alone (marked as skipped, for Encode
    // Existing to find).
    loadLedger(clean);
    for (const QFileInfo &info : QDir(clean).entryInfoList(QDir::Files))
        if (isMedia(info.filePath()))
            m_ledger[clean].insert("skip:" + keyOf(info));
    saveLedger(clean);
    save();
    watchAll();
    emit foldersChanged();
    return true;
}

bool WatchFolders::remove(const QString &folder)
{
    const QString clean = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    const auto before = m_folders.size();
    m_folders.removeIf([&](const Folder &f) { return f.folder == clean; });
    if (m_folders.size() == before)
        return false;
    for (auto it = m_waiting.begin(); it != m_waiting.end();)
        it = it->folder == clean ? m_waiting.erase(it) : std::next(it);
    QFile::remove(ledgerFile(clean));
    m_ledger.remove(clean);
    save();
    watchAll();
    emit foldersChanged();
    emit activityChanged();
    return true;
}

bool WatchFolders::setEnabled(const QString &folder, bool enabled)
{
    for (Folder &f : m_folders)
        if (f.folder == QDir::cleanPath(QFileInfo(folder).absoluteFilePath())) {
            if (f.enabled == enabled)
                return false;
            f.enabled = enabled;
            save();
            watchAll();
            if (enabled)
                scan(f, false);
            emit foldersChanged();
            return true;
        }
    return false;
}

bool WatchFolders::setPreset(const QString &folder, const QString &presetId, const QVariantMap &settings, const QString &presetName)
{
    if (Exporter::presetById(presetId).id.isEmpty())
        return false;
    for (Folder &f : m_folders)
        if (f.folder == QDir::cleanPath(QFileInfo(folder).absoluteFilePath())) {
            f.presetId = presetId;
            f.settings = settings;
            f.presetName = presetName;
            save();
            emit foldersChanged();
            return true;
        }
    return false;
}

int WatchFolders::encodeExisting(const QString &folder)
{
    const Folder *f = find(folder);
    return f ? scan(*f, true) : 0;
}

int WatchFolders::rescan()
{
    int found = 0;
    for (const Folder &f : std::as_const(m_folders))
        if (f.enabled)
            found += scan(f, false);
    return found;
}

void WatchFolders::load()
{
    QFile file(configFile());
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue v : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Folder f;
        f.folder = o.value("folder").toString();
        f.output = o.value("output").toString();
        f.presetId = o.value("presetId").toString();
        f.presetName = o.value("presetName").toString();
        f.settings = o.value("settings").toObject().toVariantMap();
        f.enabled = o.value("enabled").toBool(true);
        if (!f.folder.isEmpty() && !f.presetId.isEmpty()) {
            m_folders.append(f);
            loadLedger(f.folder);
        }
    }
}

void WatchFolders::save() const
{
    QJsonArray list;
    for (const Folder &f : m_folders)
        list.append(QJsonObject{{"folder", f.folder}, {"output", f.output}, {"presetId", f.presetId}, {"presetName", f.presetName},
                                {"settings", QJsonObject::fromVariantMap(f.settings)}, {"enabled", f.enabled}});
    writeJson(configFile(), QJsonDocument(list));
}

void WatchFolders::loadLedger(const QString &folder)
{
    QFile file(ledgerFile(folder));
    QSet<QString> &set = m_ledger[folder];
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue v : QJsonDocument::fromJson(file.readAll()).array())
        set.insert(v.toString());
}

void WatchFolders::saveLedger(const QString &folder) const
{
    QJsonArray list;
    for (const QString &key : m_ledger.value(folder))
        list.append(key);
    writeJson(ledgerFile(folder), QJsonDocument(list));
}

void WatchFolders::markHandled(const QString &file)
{
    const QFileInfo info(file);
    const QString folder = QDir::cleanPath(info.absolutePath());
    m_ledger[folder].remove("skip:" + keyOf(info));
    m_ledger[folder].insert(keyOf(info));
    m_dirtyLedgers.insert(folder);
    if (!m_ledgerTimer.isActive())
        m_ledgerTimer.start();
}

void WatchFolders::watchAll()
{
    if (!m_watcher->directories().isEmpty())
        m_watcher->removePaths(m_watcher->directories());
    QStringList paths;
    for (const Folder &f : std::as_const(m_folders))
        if (f.enabled && QFileInfo(f.folder).isDir())
            paths.append(f.folder);
    if (!paths.isEmpty())
        m_watcher->addPaths(paths);
}

void WatchFolders::folderChanged(const QString &folder)
{
    // A copy of many files notifies once per file: one scan after they
    // settle a moment, not a whole-folder scan per notification.
    m_changedFolders.insert(folder);
    if (!m_rescanTimer.isActive())
        m_rescanTimer.start();
}

void WatchFolders::rescanChanged()
{
    const QSet<QString> folders = std::exchange(m_changedFolders, {});
    for (const QString &folder : folders) {
        if (const Folder *f = find(folder); f && f->enabled)
            startAsyncScan(folder);
    }
}

void WatchFolders::startAsyncScan(const QString &folder)
{
    // Move directory enumeration off the GUI thread and coalesce per folder (#124).
    if (m_scanningFolders.contains(folder)) {
        m_rescanAgain.insert(folder);
        return;
    }
    m_scanningFolders.insert(folder);
    QPointer<WatchFolders> self(this);
    ioPool()->start([self, folder] {
        lowerThisThreadPriority();
        QVector<ScannedFile> files;
        if (!shuttingDown()) {
            const QFileInfoList entries = QDir(folder).entryInfoList(QDir::Files);
            files.reserve(entries.size());
            for (const QFileInfo &info : entries)
                files.append({info.absoluteFilePath(), info.fileName(), info.size(), info.lastModified()});
        }
        QMetaObject::invokeMethod(qApp, [self, folder, files = std::move(files)] {
            if (self)
                self->applyScanResults(folder, files);
        }, Qt::QueuedConnection);
    });
}

void WatchFolders::applyScanResults(const QString &folder, const QVector<ScannedFile> &files)
{
    m_scanningFolders.remove(folder);
    const bool again = m_rescanAgain.remove(folder);
    const Folder *f = find(folder);
    if (!f || !f->enabled)
        return;

    int found = 0;
    const QList<QString> queuedList = m_queued.values();
    const QSet<QString> queuedSources(queuedList.begin(), queuedList.end());
    const QSet<QString> ledger = m_ledger.value(folder);
    for (const ScannedFile &entry : files) {
        const QString &path = entry.path;
        if (!isMedia(path) || m_waiting.contains(path) || queuedSources.contains(path))
            continue;
        const QString key = entry.fileName + "|" + QString::number(entry.size) + "|" + QString::number(entry.modified.toMSecsSinceEpoch());
        if (ledger.contains(key) || ledger.contains("skip:" + key))
            continue;
        Seen seen;
        seen.size = entry.size;
        seen.modified = entry.modified;
        seen.folder = folder;
        m_waiting.insert(path, seen);
        ++found;
    }
    if (found) {
        if (!m_settle.isActive())
            m_settle.start();
        emit activityChanged();
    }
    if (again)
        startAsyncScan(folder);
}

int WatchFolders::scan(const Folder &folder, bool queueOld)
{
    int found = 0;
    // Sources already queued, as a set (a search of the queue per file).
    const QList<QString> queuedList = m_queued.values();
    const QSet<QString> queuedSources(queuedList.begin(), queuedList.end());
    const auto ledgerIt = m_ledger.constFind(folder.folder);
    const QSet<QString> *ledger = ledgerIt == m_ledger.constEnd() ? nullptr : &ledgerIt.value();
    // The folder's top level only: Output (and anything else in it) is left alone.
    for (const QFileInfo &info : QDir(folder.folder).entryInfoList(QDir::Files)) {
        const QString path = info.absoluteFilePath();
        if (!isMedia(path) || m_waiting.contains(path) || queuedSources.contains(path))
            continue;
        if (ledger) {
            const QString key = keyOf(info);
            // Encode Existing: the files skipped when the folder was added,
            // not the ones already encoded.
            if (ledger->contains(key))
                continue;
            if (!queueOld && ledger->contains("skip:" + key))
                continue;
        }
        Seen seen;
        seen.size = info.size();
        seen.modified = info.lastModified();
        seen.folder = folder.folder;
        m_waiting.insert(path, seen);
        ++found;
    }
    if (found) {
        if (!m_settle.isActive())
            m_settle.start();
        emit activityChanged();
    }
    return found;
}

void WatchFolders::check()
{
    // The stats on a worker (a watched network share stalled the GUI
    // thread once a second per waiting file); the answers come back here.
    if (m_statting || m_waiting.isEmpty()) {
        if (m_waiting.isEmpty())
            m_settle.stop();
        return;
    }
    m_statting = true;
    const QStringList paths = m_waiting.keys();
    QPointer<WatchFolders> self(this);
    ioPool()->start([self, paths] {
        QHash<QString, FileStat> stats;
        for (const QString &path : paths) {
            const QFileInfo info(path);
            stats.insert(path, info.exists() ? FileStat{true, info.size(), info.lastModified()} : FileStat{});
        }
        QMetaObject::invokeMethod(qApp, [self, stats] {
            if (!self)
                return;
            self->m_statting = false;
            self->applyStats(stats);
        }, Qt::QueuedConnection);
    });
}

void WatchFolders::applyStats(const QHash<QString, FileStat> &stats)
{
    QStringList ready;
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        const auto found = stats.constFind(it.key());
        if (found == stats.constEnd()) { // came in since: next time
            ++it;
            continue;
        }
        const FileStat &info = *found;
        if (!info.exists) {
            it = m_waiting.erase(it);
            continue;
        }
        if (info.size == it->size && info.modified == it->modified && info.size > 0) {
            if (++it->steady >= 2)
                ready.append(it.key());
        } else if (info.size == 0 && it->size == 0 && ++it->steady >= 30) {
            // Still empty after half a minute: not coming (it kept the settle
            // timer running for the life of the app). A later write is seen
            // as a change of the folder again.
            it = m_waiting.erase(it);
            continue;
        } else {
            it->size = info.size;
            it->modified = info.modified;
            it->steady = 0;
        }
        ++it;
    }
    for (const QString &file : ready) {
        const Seen seen = m_waiting.take(file);
        if (const Folder *f = find(seen.folder); f && f->enabled)
            probeAndQueue(f->folder, file);
    }
    if (m_waiting.isEmpty())
        m_settle.stop();
    if (!ready.isEmpty())
        emit activityChanged();
}

void WatchFolders::probeAndQueue(const QString &folderPath, const QString &file)
{
    markHandled(file);
    // Probing reads the file (a network share, a big MXF): on a worker; the
    // folder is looked up again when it's done (it may have been removed).
    QPointer<WatchFolders> self(this);
    ioPool()->start([self, folderPath, file] {
        const MediaInfo info = MediaInfo::probe(file);
        QMetaObject::invokeMethod(qApp, [self, folderPath, file, info] {
            if (!self)
                return;
            if (const Folder *f = self->find(folderPath); f && f->enabled)
                self->queueProbed(*f, file, info);
        }, Qt::QueuedConnection);
    });
}

bool WatchFolders::queue(const Folder &folder, const QString &file)
{
    markHandled(file);
    return queueProbed(folder, file, MediaInfo::probe(file));
}

bool WatchFolders::queueProbed(const Folder &folder, const QString &file, const MediaInfo &info)
{
    markHandled(file);
    const Exporter::Preset preset = Exporter::presetById(folder.presetId);
    auto fail = [&](const QString &message) {
        // Not handled after all: a file still locked by the app copying it
        // (or a probe that failed for now) is tried again on Rescan.
        const QFileInfo info(file);
        m_ledger[QDir::cleanPath(info.absolutePath())].remove(keyOf(info));
        m_dirtyLedgers.insert(QDir::cleanPath(info.absolutePath()));
        if (!m_ledgerTimer.isActive())
            m_ledgerTimer.start();
        m_recent.prepend(QVariantMap{{"file", file}, {"output", QString()}, {"status", "failed"}, {"message", message}});
        while (m_recent.size() > 20)
            m_recent.removeLast();
        emit encoded(file, {}, false, message);
        return false;
    };
    if (!m_exporter)
        return fail(tr("No exporter"));
    if (!info.valid || (!info.hasVideo && !info.hasAudio))
        return fail(tr("Not media A1Edit can read: %1").arg(info.error));
    if (preset.kind != "audio" && !info.hasVideo)
        return fail(tr("No picture to encode with %1").arg(preset.label));
    // The file alone on a sequence of its own frame and rate.
    TimelineState state = TimelineState::makeDefault();
    if (info.hasVideo)
        state.setFormat(info.width, info.height, info.isStill ? 30 : info.fpsNum, info.isStill ? 1 : info.fpsDen);
    state.place(info, -1, -1, 0, 0, -1, false);
    if (state.duration() <= 0)
        return fail(tr("Nothing to encode"));
    SequenceSet scene;
    scene.root = 0;
    scene.sequences.insert(0, state);
    QDir().mkpath(folder.output);
    // A name already promised to an encode still running counts as taken
    // (clip.mov and clip.mxf arriving together both got Output/clip.mp4).
    QString out = outputPath(file, folder.output, preset.extension);
    for (int n = 1; m_queued.contains(out); ++n)
        out = QDir(folder.output).filePath(QStringLiteral("%1_q%2.%3").arg(QFileInfo(file).completeBaseName()).arg(n).arg(preset.extension));
    m_exporter->enqueueScene(scene, 0, state.duration(), out, folder.presetId, folder.settings,
                             tr("%1 (Watch Folder)").arg(QFileInfo(file).fileName()));
    m_queued.insert(out, file);
    m_exporter->startQueue();
    return true;
}

void WatchFolders::finished(bool ok, const QString &path, const QString &message)
{
    const auto it = m_queued.find(path);
    if (it == m_queued.end())
        return;
    const QString file = it.value();
    m_queued.erase(it);
    if (!ok) {
        // A failed encode is tried again on Rescan, not marked done.
        const QFileInfo info(file);
        const QString folder = QDir::cleanPath(info.absolutePath());
        m_ledger[folder].remove(keyOf(info));
        m_dirtyLedgers.insert(folder);
        if (!m_ledgerTimer.isActive())
            m_ledgerTimer.start();
    }
    m_recent.prepend(QVariantMap{{"file", file}, {"output", path}, {"status", ok ? "done" : "failed"}, {"message", message}});
    while (m_recent.size() > 20)
        m_recent.removeLast();
    emit encoded(file, path, ok, message);
    emit activityChanged();
}

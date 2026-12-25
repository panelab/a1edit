#include "production.h"

#include "mediapool.h"
#include "project.h"
#include "settings.h"
#include "timeline.h"
#include "parallel.h"

#include <QCoreApplication>
#include <QPointer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QTimeZone>
#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace {

// Poll only size and modification time. Keep timestamps in UTC throughout
// the listing, avoiding a round trip through local time for every project.
struct FileStamp {
    qint64 size = -1;
    QDateTime modified;
};

FileStamp fileStamp(const QString &path)
{
#ifdef Q_OS_UNIX
    struct stat st;
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
        return {};
#ifdef Q_OS_MACOS
    const auto &time = st.st_mtimespec;
#else
    const auto &time = st.st_mtim;
#endif
    const qint64 ms = qint64(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
    return {st.st_size, QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC)};
#else
    const QFileInfo file(path);
    return {file.size(), file.lastModified().toUTC()};
#endif
}

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeJson(const QString &path, const QJsonObject &json)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(json).toJson(QJsonDocument::Indented));
    return file.commit();
}

QString inUseName(QString relative)
{
    // Encode the folder too, so projects of the same name have distinct notes;
    // a literal % first, so "a%b" and "a/b" don't share one.
    return relative.replace('%', "%25").replace('/', "%2F") + ".json";
}

QString manifestPath(const QString &folder) { return QDir(folder).filePath("production.json"); }

QString uniquePath(const QString &folder, const QString &base)
{
    QString path = QDir(folder).filePath(base + ".a1edit");
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = QDir(folder).filePath(QString("%1 %2.a1edit").arg(base).arg(i));
    return path;
}

// How deep production folders go, and how many are listed.
constexpr int kFolderDepth = 3;
constexpr int kMaxFolders = 512;

int maxId(const QJsonArray &array)
{
    int top = 0;
    for (const QJsonValue v : array)
        top = std::max(top, v.toObject().value("id").toInt());
    return top;
}

// Every media path a sequence's clips use.
QSet<QString> mediaOfSequence(const QJsonObject &entry)
{
    QSet<QString> set;
    for (const QJsonValue v : entry.value("sequence").toObject().value("clips").toArray())
        if (v.toObject().value("kind").toString() == "media" || v.toObject().value("kind").toString().isEmpty())
            if (const QString p = v.toObject().value("path").toString(); !p.isEmpty())
                set.insert(p);
    return set;
}

} // namespace

Production::Production(Project *project, Timeline *timeline, MediaPool *pool, Settings *prefs, QObject *parent)
    : QObject(parent), m_project(project), m_timeline(timeline), m_pool(pool), m_prefs(prefs)
{
    m_project->addSection(
        "production",
        [this]() -> QJsonValue {
            if (m_references.isEmpty())
                return QJsonValue::Undefined;
            return QJsonObject{{"references", m_references}};
        },
        [this](const QJsonValue &value) {
            m_references = value.toObject().value("references").toObject();
            m_seen.clear();
        });
    connect(m_project, &Project::opened, this, &Production::projectOpened);
    connect(m_project, &Project::settingsEdited, this, &Production::storeSharedSettings);
    connect(m_project, &Project::pathChanged, this, [this] {
        if (m_project->path().isEmpty())
            projectOpened({});
    });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
        m_entries.remove(path);
        refresh();
    });
    m_poll.setInterval(5000);
    connect(&m_poll, &QTimer::timeout, this, &Production::refresh);
}

Production::~Production()
{
    clearInUse();
}

bool Production::isProduction(const QString &folder)
{
    return !folder.isEmpty() && readJson(manifestPath(folder)).value("app").toString() == "a1edit-production";
}

QString Production::rootOf(const QString &folder)
{
    if (folder.isEmpty())
        return {};
    QDir dir(QFileInfo(folder).absoluteFilePath());
    for (int up = 0; up <= kFolderDepth; ++up) {
        if (isProduction(dir.absolutePath()))
            return dir.absolutePath();
        if (!dir.cdUp())
            break;
    }
    return {};
}

const Production::DirectoryEntries &Production::entries(const QString &path)
{
    const QDateTime modified = fileStamp(path).modified;
    auto &entry = m_entries[path];
    if (modified.isValid() && modified == entry.modified)
        return entry;
    const QDir dir(path);
    // Two edits can share a millisecond before watcher events arrive.
    entry.modified = modified.msecsTo(QDateTime::currentDateTimeUtc()) > 10 ? modified : QDateTime();
    entry.folders = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::IgnoreCase);
    entry.projects = dir.entryList({"*.a1edit"}, QDir::Files, QDir::Name);
    return entry;
}

QStringList Production::scanFolders()
{
    QStringList out;
    if (!active())
        return out;
    const QString cache = QFileInfo(cacheFolder()).absoluteFilePath();
    const QDir root(m_folder);
    // Breadth first: the top folders are listed even when a deep tree
    // reaches the cap.
    QStringList level{QString()};
    for (int depth = 1; depth <= kFolderDepth && !level.isEmpty() && out.size() < kMaxFolders; ++depth) {
        QStringList next;
        for (const QString &rel : std::as_const(level)) {
            const QDir dir(rel.isEmpty() ? m_folder : root.filePath(rel));
            for (const QString &name : entries(dir.absolutePath()).folders) {
                const QFileInfo sub(dir, name);
                if (name.startsWith('.') || (rel.isEmpty() && name == QLatin1String("Removed Projects"))
                    || sub.absoluteFilePath() == cache || QFileInfo::exists(manifestPath(sub.absoluteFilePath())))
                    continue;
                const QString child = rel.isEmpty() ? name : rel + '/' + name;
                next.append(child);
                if (out.size() + next.size() >= kMaxFolders)
                    break;
            }
            // The cap holds across parents too, not only within one.
            if (out.size() + next.size() >= kMaxFolders)
                break;
        }
        out += next;
        level = next;
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return out;
}

QString Production::relativeProject(const QString &projectPath) const
{
    return QDir(m_folder).relativeFilePath(QFileInfo(projectPath).absoluteFilePath());
}

QString Production::inUsePath(const QString &projectPath) const
{
    return QDir(m_folder).filePath(".inuse/" + inUseName(relativeProject(projectPath)));
}

QString Production::resolveProject(const QString &relative) const
{
    const QString path = QDir(m_folder).filePath(relative);
    if (QFileInfo::exists(path))
        return path;
    // Moved: found by its name, only when one project has it (two Edit
    // projects in different folders, and the other would be imported).
    const QString name = QFileInfo(relative).fileName();
    QString match;
    for (const QVariant &v : m_projects) {
        const QString candidate = v.toMap().value("path").toString();
        if (QFileInfo(candidate).fileName() != name)
            continue;
        if (!match.isEmpty())
            return path;
        match = candidate;
    }
    return match.isEmpty() ? path : match;
}

bool Production::folderHoldsOpenProject(const QString &folder) const
{
    const QString open = m_project->path();
    if (open.isEmpty())
        return false;
    const QString rel = relativeProject(open);
    return rel.startsWith(folder + '/');
}

QJsonObject Production::manifest() const
{
    // name and cacheFolder are properties read by bindings: the manifest is
    // parsed again only when the file changed (a stat, not a read and parse).
    const QString path = manifestPath(m_folder);
    const QFileInfo file(path);
    const qint64 modified = file.exists() ? file.lastModified().toMSecsSinceEpoch() : -1;
    if (path != m_manifestPath || modified != m_manifestModified) {
        m_manifest = readJson(path);
        m_manifestPath = path;
        m_manifestModified = modified;
    }
    return m_manifest;
}

QString Production::name() const
{
    const QString saved = manifest().value("name").toString();
    return saved.isEmpty() ? QFileInfo(m_folder).fileName() : saved;
}

QString Production::cacheFolder() const
{
    if (!active())
        return {};
    const QString cache = manifest().value("mediaCache").toString("Media Cache");
    return QDir::isAbsolutePath(cache) ? cache : QDir(m_folder).filePath(cache);
}

QString Production::author() const
{
    if (!m_author.trimmed().isEmpty())
        return m_author.trimmed();
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    return user.isEmpty() ? tr("Editor") : user;
}

void Production::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit changed();
}

QVariantMap Production::references() const
{
    return m_references.toVariantMap();
}

QString Production::create(const QString &parentFolder, const QString &name)
{
    const QString clean = name.trimmed().isEmpty() ? tr("Production") : name.trimmed();
    QString folder = QDir(parentFolder).filePath(clean);
    for (int i = 2; QFileInfo::exists(folder); ++i)
        folder = QDir(parentFolder).filePath(QString("%1 %2").arg(clean).arg(i));
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't make %1").arg(folder));
        return {};
    }
    QDir(folder).mkpath("Media Cache");
    m_manifestModified = -2; // written: read it afresh
    writeJson(manifestPath(folder), {{"app", "a1edit-production"}, {"version", 1}, {"name", clean},
                                     {"mediaCache", "Media Cache"}, {"createdBy", author()}});
    const QString first = uniquePath(folder, tr("Project 01"));
    QString error;
    if (!Project::writeFile(first, {}, {}, TimelineState::makeDefault(), &error)) {
        emit message(tr("Couldn't make the first project: %1").arg(error));
        return {};
    }
    activate(folder);
    m_project->open(first);
    emit message(tr("Created production %1").arg(clean));
    return m_folder;
}

bool Production::openProduction(const QString &path)
{
    const QString folder = QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath();
    if (!isProduction(folder)) {
        emit message(tr("%1 isn't a production folder.").arg(QFileInfo(folder).fileName()));
        return false;
    }
    activate(QFileInfo(folder).absoluteFilePath());
    QFileInfo newest;
    for (const QVariant &v : std::as_const(m_projects)) {
        const QFileInfo file(v.toMap().value("path").toString());
        if (!newest.exists() || file.lastModified() > newest.lastModified())
            newest = file;
    }
    if (newest.exists())
        return m_project->open(newest.absoluteFilePath());
    const QString first = newProject(tr("Project 01"));
    return !first.isEmpty() && m_project->open(first);
}

void Production::activate(const QString &folder)
{
    const QString absolute = QFileInfo(folder).absoluteFilePath();
    if (absolute == m_folder)
        return;
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_entries.clear();
    m_folder = absolute;
    QDir(m_folder).mkpath(".inuse");
    m_watcher.addPaths({m_folder, QDir(m_folder).filePath(".inuse")});
    m_poll.start();
    // The production's media cache, shared by its projects; my own
    // setting comes back when I leave the production.
    if (m_prefs) {
        QDir().mkpath(cacheFolder());
        if (m_prefs->get("productionSavedCache").toString().isEmpty())
            m_prefs->set("productionSavedCache", m_prefs->get("mediaCacheLocation"));
        m_prefs->set("mediaCacheLocation", cacheFolder());
    }
    refresh();
    emit changed();
}

void Production::close()
{
    if (!active())
        return;
    clearInUse();
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_poll.stop();
    m_entries.clear();
    m_folders.clear();
    m_folder.clear();
    m_projects.clear();
    if (m_prefs && !m_prefs->get("productionSavedCache").toString().isEmpty()) {
        m_prefs->set("mediaCacheLocation", m_prefs->get("productionSavedCache"));
        m_prefs->set("productionSavedCache", QString());
    }
    emit changed();
}

const QStringList &Production::sharedSettingKeys()
{
    static const QStringList keys{"hdrGraphicsWhite", "lutInterpolation", "viewerGamma", "colorManageLogRaw",
                                  "colorManagementOff", "colorSpaceAwareEffects", "scratchCapturedVideo",
                                  "scratchCapturedAudio", "scratchVideoPreviews", "scratchAudioPreviews",
                                  "scratchAutoSave", "scratchTemplates"};
    return keys;
}

QVariantMap Production::sharedSettings() const
{
    return active() ? manifest().value("settings").toObject().toVariantMap() : QVariantMap();
}

void Production::storeSharedSettings()
{
    if (!active())
        return;
    const QVariantMap current = m_project->settings();
    QJsonObject shared;
    for (const QString &key : sharedSettingKeys())
        if (current.contains(key))
            shared.insert(key, QJsonValue::fromVariant(current.value(key)));
    QJsonObject json = manifest();
    if (json.isEmpty() || json.value("settings").toObject() == shared)
        return;
    json.insert("settings", shared);
    m_manifestModified = -2; // written: read it afresh
    writeJson(manifestPath(m_folder), json);
}

void Production::projectOpened(const QString &path)
{
    // A project in one of the production's folders belongs to it too.
    const QString folder = path.isEmpty() ? QString() : rootOf(QFileInfo(path).absolutePath());
    if (!folder.isEmpty()) {
        activate(folder);
        // The Production's shared settings over the project's own; a
        // Production made before they were kept takes this project's.
        const QJsonObject shared = manifest().value("settings").toObject();
        if (shared.isEmpty()) {
            storeSharedSettings();
        } else {
            m_project->adoptSettings(shared.toVariantMap());
        }
        markInUse(path);
        updateReferences();
        refresh();
    } else if (active()) {
        close();
    }
}

void Production::markInUse(const QString &path)
{
    clearInUse();
    const QString file = inUsePath(path);
    writeJson(file, {{"author", author()}, {"host", QSysInfo::machineHostName()},
                     {"pid", QCoreApplication::applicationPid()}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}});
    m_inUseFile = file;
}

void Production::clearInUse()
{
    if (!m_inUseFile.isEmpty())
        QFile::remove(m_inUseFile);
    m_inUseFile.clear();
}

void Production::refresh()
{
    if (!active())
        return;
    m_mediaListed.clear(); // read again on the next expand
    const QString current = QFileInfo(m_project->path()).absoluteFilePath();
    QVariantList list;
    const QStringList folders = scanFolders();
    const QDir notes(QDir(m_folder).filePath(".inuse"));
    const auto noteNames = notes.entryList({"*.json"}, QDir::Files);
    const QSet<QString> locks(noteNames.cbegin(), noteNames.cend());
    for (const QString &folder : QStringList{QString()} + folders) {
        const QString dir = folder.isEmpty() ? m_folder : QDir(m_folder).filePath(folder);
        const QString prefix = folder.isEmpty() ? QString() : folder + '/';
        for (const QString &name : entries(dir).projects) {
            const QString path = dir + '/' + name;
            const FileStamp stamp = fileStamp(path);
            if (!stamp.modified.isValid())
                continue;
            // Each project is read and parsed again only when it changed on
            // disk: this runs every 5 s, and a production's projects can be
            // megabytes each.
            Summary &summary = m_summaries[path];
            const qint64 modified = stamp.modified.toMSecsSinceEpoch();
            if (summary.size != stamp.size || summary.modified != modified) {
                const QJsonObject json = readJson(path);
                summary = Summary{stamp.size, modified, {}, {}, int(json.value("media").toArray().size())};
                const QJsonObject refs = json.value("production").toObject().value("references").toObject();
                for (const QJsonValue v : json.value("sequences").toArray()) {
                    const QJsonObject o = v.toObject();
                    summary.sequences.append(QVariantMap{{"id", o.value("id").toInt()}, {"name", o.value("name").toString()},
                                                         {"referenced", refs.contains(QString::number(o.value("id").toInt()))}});
                }
                for (const QJsonValue v : json.value("organization").toObject().value("bins").toArray())
                    summary.bins.append(QVariantMap{{"id", v.toObject().value("id").toInt()}, {"name", v.toObject().value("name").toString()}});
            }
            const QVariantList &sequences = summary.sequences, &bins = summary.bins;
            QString inUseBy;
            if (path != current && !locks.isEmpty()) {
                const QString note = inUseName(prefix + name);
                if (locks.contains(note)) {
                    const QJsonObject use = readJson(notes.filePath(note));
                    // A note left by a window that's gone (it crashed) on this
                    // machine says nothing.
                    const bool here = use.value("host").toString() == QSysInfo::machineHostName();
                    if (!here || QFileInfo::exists(QString("/proc/%1").arg(use.value("pid").toInt())) || !QFileInfo::exists("/proc"))
                        inUseBy = use.value("author").toString();
                }
            }
            list.append(QVariantMap{{"name", QFileInfo(name).completeBaseName()},
                                    {"path", path},
                                    {"folder", folder},
                                    {"current", path == current},
                                    {"inUseBy", inUseBy},
                                    {"modified", stamp.modified},
                                    {"sequences", sequences},
                                    {"bins", bins},
                                    {"media", summary.media}});
        }
    }
    // Folders made or renamed in a file browser show up at once.
    QStringList watch;
    for (const QString &folder : folders)
        watch.append(QDir(m_folder).filePath(folder));
    const QStringList now = m_watcher.directories();
    QStringList stale;
    for (const QString &dir : now) {
        if (watch.contains(dir))
            m_lostWatches.remove(dir); // back on disk: removable again
        else if (dir != m_folder && !dir.endsWith("/.inuse") && !m_lostWatches.contains(dir))
            stale.append(dir);
    }
    for (const QString &dir : std::as_const(stale))
        m_entries.remove(dir);
    if (!stale.isEmpty())
        for (const QString &dir : m_watcher.removePaths(stale))
            m_lostWatches.insert(dir);
    QStringList fresh;
    for (const QString &dir : std::as_const(watch))
        if (!now.contains(dir))
            fresh.append(dir);
    if (!fresh.isEmpty())
        m_watcher.addPaths(fresh);
    if (list != m_projects || folders != m_folders) {
        m_projects = list;
        m_folders = folders;
        emit changed();
    }
    updateReferences();
}

QString Production::newProject(const QString &name, const QString &folder)
{
    if (!active() || folder.contains("..") || QDir::isAbsolutePath(folder))
        return {};
    const QString where = folder.isEmpty() ? m_folder : QDir(m_folder).filePath(folder);
    QDir().mkpath(where);
    const QString path = uniquePath(where, name.trimmed().isEmpty() ? tr("Project") : name.trimmed());
    QString error;
    if (!Project::writeFile(path, {}, {}, TimelineState::makeDefault(), &error)) {
        emit message(tr("Couldn't make the project: %1").arg(error));
        return {};
    }
    m_entries.remove(where);
    refresh();
    return path;
}

QString Production::addProject(const QString &path)
{
    if (!active())
        return {};
    Project::Document doc;
    QString error;
    if (!Project::readFile(path, &doc, &error)) {
        emit message(tr("Couldn't read %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    // Already in the production (at its top or in one of its folders). One
    // in a folder the panel skips (Removed Projects) is added back.
    if (const QString rel = relativeProject(path); !rel.startsWith("..") && !QDir::isAbsolutePath(rel)) {
        const QString folder = QFileInfo(rel).path();
        if (folder == QLatin1String(".") || m_folders.contains(folder))
            return path;
    }
    const QString target = uniquePath(m_folder, QFileInfo(path).completeBaseName());
    // Written again rather than copied, so its media paths relative to
    // the project are right in the new place.
    if (!Project::writeFile(target, doc, &error)) {
        emit message(tr("Couldn't add %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    m_entries.remove(m_folder);
    refresh();
    emit message(tr("Added %1 to the production").arg(QFileInfo(target).completeBaseName()));
    return target;
}

bool Production::removeProject(const QString &path)
{
    if (!active() || QFileInfo(path).absoluteFilePath() == QFileInfo(m_project->path()).absoluteFilePath()) {
        emit message(tr("Open another project before removing this one."));
        return false;
    }
    const QString removed = QDir(m_folder).filePath("Removed Projects");
    QDir().mkpath(removed);
    QString target = QDir(removed).filePath(QFileInfo(path).fileName());
    for (int i = 2; QFileInfo::exists(target); ++i)
        target = QDir(removed).filePath(QString("%1 %2.a1edit").arg(QFileInfo(path).completeBaseName()).arg(i));
    if (!QFile::rename(path, target)) {
        emit message(tr("Couldn't remove %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    m_entries.remove(QFileInfo(path).absolutePath());
    refresh();
    return true;
}

bool Production::renameProject(const QString &path, const QString &name)
{
    if (name.trimmed().isEmpty() || name.contains('/'))
        return false;
    const bool open = QFileInfo(path).absoluteFilePath() == QFileInfo(m_project->path()).absoluteFilePath();
    if (open) {
        emit message(tr("Rename a project while it's closed."));
        return false;
    }
    const QString target = QDir(QFileInfo(path).absolutePath()).filePath(name.trimmed() + ".a1edit");
    if (QFileInfo::exists(target) || !QFile::rename(path, target))
        return false;
    m_entries.remove(QFileInfo(path).absolutePath());
    refresh();
    return true;
}

QString Production::newFolder(const QString &name, const QString &parent)
{
    const QString clean = name.trimmed();
    if (!active() || clean.isEmpty() || clean.contains('/') || clean.contains('\\') || clean.startsWith('.')
        || parent.contains("..") || QDir::isAbsolutePath(parent) || (parent.isEmpty() ? 0 : int(parent.count('/')) + 1) >= kFolderDepth) {
        emit message(tr("Folders go up to %1 levels deep, with a name that doesn't start with a dot or hold a slash.").arg(kFolderDepth));
        return {};
    }
    if (parent.isEmpty() && clean.compare(QLatin1String("Removed Projects"), Qt::CaseInsensitive) == 0) {
        emit message(tr("“Removed Projects” is kept for removed projects: choose another name."));
        return {};
    }
    const QString base = parent.isEmpty() ? clean : parent + '/' + clean;
    QString rel = base;
    for (int i = 2; QFileInfo::exists(QDir(m_folder).filePath(rel)); ++i)
        rel = QString("%1 %2").arg(base).arg(i);
    if (!QDir(m_folder).mkpath(rel)) {
        emit message(tr("Couldn't make the folder %1").arg(rel));
        return {};
    }
    m_entries.remove(QFileInfo(QDir(m_folder), rel).absolutePath());
    refresh();
    return rel;
}

void Production::unwatchTree(const QString &folder)
{
    // Windows keeps watched descendants open, blocking a parent rename.
    const QString root = QDir(m_folder).filePath(folder);
    const auto watched = m_watcher.directories();
    for (const QString &path : watched)
        if (path == root || path.startsWith(root + '/'))
            m_watcher.removePath(path);
    m_entries.clear();
}

bool Production::renameFolder(const QString &folder, const QString &name)
{
    const QString clean = name.trimmed();
    if (!active() || !m_folders.contains(folder) || clean.isEmpty() || clean.contains('/') || clean.contains('\\') || clean.startsWith('.'))
        return false;
    if (folderHoldsOpenProject(folder)) {
        emit message(tr("Rename a folder while its projects are closed."));
        return false;
    }
    const int slash = folder.lastIndexOf('/');
    // A top folder named Removed Projects would drop out of the panel.
    if (slash < 0 && clean.compare(QLatin1String("Removed Projects"), Qt::CaseInsensitive) == 0) {
        emit message(tr("“Removed Projects” is kept for removed projects: choose another name."));
        return false;
    }
    const QString target = (slash < 0 ? QString() : folder.left(slash + 1)) + clean;
    if (target == folder)
        return true;
    unwatchTree(folder);
    const bool renamed = !QFileInfo::exists(QDir(m_folder).filePath(target)) && QDir(m_folder).rename(folder, target);
    refresh(); // Restore the watches even if the operation failed.
    if (!renamed) {
        emit message(tr("Couldn't rename %1").arg(folder));
        return false;
    }
    return true;
}

bool Production::removeFolder(const QString &folder)
{
    if (!active() || !m_folders.contains(folder))
        return false;
    // Its own empty folders go with it; any file keeps it.
    QDirIterator it(QDir(m_folder).filePath(folder), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    if (it.hasNext()) {
        emit message(tr("%1 isn't empty: move its projects out first.").arg(folder));
        return false;
    }
    unwatchTree(folder);
    const bool removed = QDir(QDir(m_folder).filePath(folder)).removeRecursively();
    refresh();
    return removed;
}

QString Production::moveProject(const QString &path, const QString &folder)
{
    if (!active() || folder.contains("..") || QDir::isAbsolutePath(folder) || (!folder.isEmpty() && !m_folders.contains(folder)))
        return {};
    if (QFileInfo(path).absoluteFilePath() == QFileInfo(m_project->path()).absoluteFilePath()) {
        emit message(tr("Move a project while it's closed."));
        return {};
    }
    const QString where = folder.isEmpty() ? m_folder : QDir(m_folder).filePath(folder);
    if (QFileInfo(path).absolutePath() == QFileInfo(where).absoluteFilePath())
        return path;
    Project::Document doc;
    QString error;
    if (!Project::readFile(path, &doc, &error)) {
        emit message(tr("Couldn't read %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    const QString target = uniquePath(where, QFileInfo(path).completeBaseName());
    // Written again rather than renamed, so its media paths relative to the
    // project are right in the new place; the old file goes after.
    if (!Project::writeFile(target, doc, &error)) {
        emit message(tr("Couldn't move %1: %2").arg(QFileInfo(path).fileName(), error));
        return {};
    }
    QFile::remove(path);
    m_summaries.remove(path);
    m_entries.remove(where);
    m_entries.remove(QFileInfo(path).absolutePath());
    refresh();
    return target;
}

bool Production::openProject(const QString &path)
{
    for (const QVariant &v : m_projects) {
        const QVariantMap p = v.toMap();
        if (p.value("path").toString() == path && !p.value("inUseBy").toString().isEmpty())
            emit message(tr("%1 also has %2 open; changes made in both places overwrite each other.")
                             .arg(p.value("inUseBy").toString(), p.value("name").toString()));
    }
    return m_project->open(path);
}

QVariantList Production::mediaOf(const QString &projectPath) const
{
    QVariantList list;
    for (const QJsonValue v : readJson(projectPath).value("media").toArray()) {
        const QString path = v.toObject().value("path").toString();
        list.append(QVariantMap{{"path", path}, {"name", QFileInfo(path).fileName()}, {"online", QFileInfo::exists(path)}});
    }
    return list;
}

QVariant Production::mediaListed(const QString &projectPath)
{
    if (const auto it = m_mediaListed.constFind(projectPath); it != m_mediaListed.constEnd())
        return *it;
    if (!m_mediaReading.contains(projectPath)) {
        m_mediaReading.insert(projectPath);
        QPointer<Production> self(this);
        ioPool()->start([self, projectPath] {
            QVariantList list;
            for (const QJsonValue v : readJson(projectPath).value("media").toArray()) {
                const QString path = v.toObject().value("path").toString();
                list.append(QVariantMap{{"path", path}, {"name", QFileInfo(path).fileName()}, {"online", QFileInfo::exists(path)}});
            }
            QMetaObject::invokeMethod(qApp, [self, projectPath, list] {
                if (!self)
                    return;
                self->m_mediaReading.remove(projectPath);
                self->m_mediaListed.insert(projectPath, list);
                ++self->m_mediaRevision;
                emit self->mediaRead();
            }, Qt::QueuedConnection);
        });
    }
    return {};
}

const QStringList &Production::mediaPathsOf(const QString &projectPath) const
{
    const QDateTime modified = QFileInfo(projectPath).lastModified();
    MediaList &list = m_mediaLists[projectPath];
    if (list.modified != modified) {
        list.modified = modified;
        list.paths.clear();
        for (const QJsonValue mv : readJson(projectPath).value("media").toArray())
            list.paths.append(mv.toObject().value("path").toString());
    }
    return list.paths;
}

QString Production::projectHoldingMedia(const QString &mediaPath) const
{
    if (!active() || mediaPath.isEmpty())
        return {};
    for (const QVariant &v : m_projects) {
        const QVariantMap p = v.toMap();
        if (p.value("current").toBool())
            continue;
        const QString projectPath = p.value("path").toString();
        if (mediaPathsOf(projectPath).contains(mediaPath))
            return projectPath;
    }
    return {};
}

QVariantList Production::search(const QString &needle, int limit) const
{
    QVariantList out;
    const QString q = needle.trimmed();
    if (!active() || q.isEmpty() || limit <= 0)
        return out;
    for (const QVariant &v : m_projects) {
        const QVariantMap p = v.toMap();
        if (p.value("current").toBool())
            continue;
        const QString projectPath = p.value("path").toString(), project = p.value("name").toString();
        for (const QVariant &sv : p.value("sequences").toList()) {
            const QVariantMap seq = sv.toMap();
            if (!seq.value("name").toString().contains(q, Qt::CaseInsensitive))
                continue;
            out.append(QVariantMap{{"kind", "sequence"}, {"name", seq.value("name")}, {"project", project},
                                   {"projectPath", projectPath}, {"id", seq.value("id")}});
            if (out.size() >= limit)
                return out;
        }
        for (const QString &path : mediaPathsOf(projectPath)) {
            const QString name = QFileInfo(path).fileName();
            if (!name.contains(q, Qt::CaseInsensitive))
                continue;
            out.append(QVariantMap{{"kind", "media"}, {"name", name}, {"project", project}, {"projectPath", projectPath}, {"path", path}});
            if (out.size() >= limit)
                return out;
        }
    }
    return out;
}

QString Production::convertProject(const QString &parentFolder, const QString &name)
{
    const QString source = m_project->path();
    if (source.isEmpty()) {
        emit message(tr("Save the project first, then convert it."));
        return {};
    }
    Project::Document doc;
    QString error;
    if (!Project::readFile(source, &doc, &error)) {
        emit message(tr("Couldn't read %1: %2").arg(QFileInfo(source).fileName(), error));
        return {};
    }
    const QString clean = name.trimmed().isEmpty() ? QFileInfo(source).completeBaseName() : name.trimmed();
    QString folder = QDir(parentFolder).filePath(clean);
    for (int i = 2; QFileInfo::exists(folder); ++i)
        folder = QDir(parentFolder).filePath(QString("%1 %2").arg(clean).arg(i));
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't make %1").arg(folder));
        return {};
    }
    QDir(folder).mkpath("Media Cache");
    m_manifestModified = -2; // written: read it afresh
    writeJson(manifestPath(folder), {{"app", "a1edit-production"}, {"version", 1}, {"name", clean},
                                     {"mediaCache", "Media Cache"}, {"createdBy", author()}});
    // Written again rather than copied, so its media paths relative to the
    // project are right in the new place; the original stays where it was.
    const QString target = uniquePath(folder, QFileInfo(source).completeBaseName());
    if (!Project::writeFile(target, doc, &error)) {
        emit message(tr("Couldn't copy the project into the production: %1").arg(error));
        return {};
    }
    activate(folder);
    m_project->open(target);
    emit message(tr("Converted %1 to the production %2").arg(QFileInfo(source).completeBaseName(), clean));
    return m_folder;
}

bool Production::importMedia(const QString &projectPath, const QString &mediaPath)
{
    Q_UNUSED(projectPath)
    if (!QFileInfo::exists(mediaPath)) {
        emit message(tr("%1 is offline.").arg(QFileInfo(mediaPath).fileName()));
        return false;
    }
    if (m_pool->paths().contains(mediaPath))
        return true;
    return m_pool->addNow(mediaPath);
}

bool Production::moveBin(int binId, const QString &targetProject)
{
    const QString currentPath = m_project->path();
    if (!active() || currentPath.isEmpty() || QFileInfo(targetProject).absoluteFilePath() == QFileInfo(currentPath).absoluteFilePath())
        return false;
    if (m_project->dirty() && !m_project->save())
        return false;
    QJsonObject cur = Project::toJson(currentPath, m_project->document());
    QJsonObject target = readJson(targetProject);
    const QString targetApp = target.value("app").toString();
    if (targetApp != QLatin1String("a1edit") && targetApp != QLatin1String("premiercro")) {
        emit message(tr("Couldn't read %1").arg(QFileInfo(targetProject).fileName()));
        return false;
    }
    QJsonObject curOrg = cur.value("organization").toObject(), tgtOrg = target.value("organization").toObject();
    const QJsonArray curBins = curOrg.value("bins").toArray();

    // The bin and every bin inside it.
    QSet<int> moving{binId};
    for (bool grew = true; grew;) {
        grew = false;
        for (const QJsonValue v : curBins) {
            const QJsonObject b = v.toObject();
            if (moving.contains(b.value("parent").toInt()) && !moving.contains(b.value("id").toInt())) {
                moving.insert(b.value("id").toInt());
                grew = true;
            }
        }
    }
    bool found = false;
    for (const QJsonValue v : curBins)
        found |= v.toObject().value("id").toInt() == binId;
    if (!found)
        return false;

    // New bin ids in the target.
    QJsonArray tgtBins = tgtOrg.value("bins").toArray(), keepBins;
    int nextBin = maxId(tgtBins);
    QHash<int, int> binMap;
    for (const QJsonValue v : curBins)
        if (moving.contains(v.toObject().value("id").toInt()))
            binMap.insert(v.toObject().value("id").toInt(), ++nextBin);
    for (const QJsonValue v : curBins) {
        QJsonObject b = v.toObject();
        const int id = b.value("id").toInt();
        if (!moving.contains(id)) {
            keepBins.append(b);
            continue;
        }
        b.insert("id", binMap.value(id));
        b.insert("parent", id == binId ? 0 : binMap.value(b.value("parent").toInt()));
        tgtBins.append(b);
    }

    // What's in those bins.
    QJsonObject curPlacement = curOrg.value("placement").toObject(), tgtPlacement = tgtOrg.value("placement").toObject();
    QStringList keys;
    for (auto it = curPlacement.begin(); it != curPlacement.end(); ++it)
        if (moving.contains(it.value().toInt()))
            keys.append(it.key());

    // Sequences move with new ids in the target.
    QJsonArray curSeqs = cur.value("sequences").toArray(), keepSeqs, tgtSeqs = target.value("sequences").toArray();
    int nextSeq = maxId(tgtSeqs);
    QHash<int, int> seqMap;
    for (const QString &key : keys)
        if (key.startsWith("sequence:"))
            seqMap.insert(key.section(':', 1).remove('/').toInt(), 0);
    if (seqMap.size() >= curSeqs.size()) {
        emit message(tr("A project keeps at least one sequence; move the bin without its last sequence."));
        return false;
    }
    for (auto it = seqMap.begin(); it != seqMap.end(); ++it)
        it.value() = ++nextSeq;
    QSet<QString> movedMedia;
    for (const QString &key : keys)
        if (!key.startsWith("sequence:") && !key.startsWith("subclip://") && !key.startsWith("bin:"))
            movedMedia.insert(key);
    QSet<QString> neededByTarget;
    for (const QJsonValue v : curSeqs) {
        QJsonObject entry = v.toObject();
        const int id = entry.value("id").toInt();
        if (!seqMap.contains(id)) {
            keepSeqs.append(entry);
            continue;
        }
        neededByTarget += mediaOfSequence(entry);
        entry.insert("id", seqMap.value(id));
        tgtSeqs.append(entry);
    }
    // Nested sequences inside moved ones point at the new ids.
    for (int i = 0; i < tgtSeqs.size(); ++i) {
        QJsonObject entry = tgtSeqs[i].toObject();
        QJsonObject seq = entry.value("sequence").toObject();
        QJsonArray clips = seq.value("clips").toArray();
        bool touched = false;
        for (int c = 0; c < clips.size(); ++c) {
            QJsonObject clip = clips[c].toObject();
            if (seqMap.contains(clip.value("sequenceId").toInt()) && seqMap.value(clip.value("sequenceId").toInt())) {
                clip.insert("sequenceId", seqMap.value(clip.value("sequenceId").toInt()));
                clips[c] = clip;
                touched = true;
            }
        }
        if (touched) {
            seq.insert("clips", clips);
            entry.insert("sequence", seq);
            tgtSeqs[i] = entry;
        }
    }
    QSet<QString> stillUsedHere;
    for (const QJsonValue v : keepSeqs)
        stillUsedHere += mediaOfSequence(v.toObject());

    // Media: into the target (once), out of here unless still used.
    QJsonArray curMedia = cur.value("media").toArray(), keepMedia, tgtMedia = target.value("media").toArray();
    QSet<QString> inTarget;
    for (const QJsonValue v : tgtMedia)
        inTarget.insert(v.toObject().value("path").toString());
    const QDir tgtDir = QFileInfo(targetProject).absoluteDir();
    for (const QJsonValue v : curMedia) {
        QJsonObject m = v.toObject();
        const QString path = m.value("path").toString();
        const bool moved = movedMedia.contains(path);
        if ((moved || neededByTarget.contains(path)) && !inTarget.contains(path)) {
            m.insert("relative", tgtDir.relativeFilePath(path));
            tgtMedia.append(m);
            inTarget.insert(path);
        }
        if (!moved || stillUsedHere.contains(path))
            keepMedia.append(v);
    }

    // Subclips get new ids there.
    QJsonArray curSubs = curOrg.value("subclips").toArray(), keepSubs, tgtSubs = tgtOrg.value("subclips").toArray();
    int nextSub = maxId(tgtSubs);
    QHash<QString, QString> keyMap;
    for (const QJsonValue v : curSubs) {
        QJsonObject s = v.toObject();
        const QString key = QString("subclip://%1").arg(s.value("id").toInt());
        if (!keys.contains(key)) {
            keepSubs.append(s);
            continue;
        }
        s.insert("id", ++nextSub);
        keyMap.insert(key, QString("subclip://%1").arg(nextSub));
        tgtSubs.append(s);
        const QString path = s.value("path").toString();
        if (!inTarget.contains(path)) {
            for (const QJsonValue m : curMedia)
                if (m.toObject().value("path").toString() == path)
                    tgtMedia.append(m);
            inTarget.insert(path);
        }
    }
    for (auto it = seqMap.begin(); it != seqMap.end(); ++it)
        for (const QString &key : keys)
            if (key.startsWith("sequence:") && key.section(':', 1).remove('/').toInt() == it.key())
                keyMap.insert(key, key.left(key.indexOf(':') + 1) + (key.contains("://") ? "//" : "") + QString::number(it.value()));

    QJsonObject curLabels = curOrg.value("labels").toObject(), tgtLabels = tgtOrg.value("labels").toObject();
    for (const QString &key : keys) {
        const QString newKey = keyMap.value(key, key);
        tgtPlacement.insert(newKey, binMap.value(curPlacement.value(key).toInt()));
        curPlacement.remove(key);
        if (curLabels.contains(key)) {
            tgtLabels.insert(newKey, curLabels.value(key));
            curLabels.remove(key);
        }
    }
    // Media kept here (still used) stays visible at the top of the bin.
    tgtOrg.insert("bins", tgtBins);
    tgtOrg.insert("placement", tgtPlacement);
    tgtOrg.insert("labels", tgtLabels);
    tgtOrg.insert("subclips", tgtSubs);
    target.insert("organization", tgtOrg);
    target.insert("media", tgtMedia);
    target.insert("sequences", tgtSeqs);

    curOrg.insert("bins", keepBins);
    curOrg.insert("placement", curPlacement);
    curOrg.insert("labels", curLabels);
    curOrg.insert("subclips", keepSubs);
    cur.insert("organization", curOrg);
    cur.insert("media", keepMedia);
    cur.insert("sequences", keepSeqs);
    QJsonArray open;
    for (const QJsonValue v : cur.value("openSequences").toArray())
        if (!seqMap.contains(v.toInt()))
            open.append(v);
    if (open.isEmpty())
        open.append(keepSeqs.first().toObject().value("id"));
    cur.insert("openSequences", open);
    if (seqMap.contains(cur.value("activeSequence").toInt()))
        cur.insert("activeSequence", open.first());

    if (!writeJson(targetProject, target) || !writeJson(currentPath, cur)) {
        emit message(tr("Couldn't write the projects."));
        return false;
    }
    m_project->open(currentPath);
    refresh();
    emit message(tr("Moved the bin to %1").arg(QFileInfo(targetProject).completeBaseName()));
    return true;
}

int Production::referenceSequence(const QString &projectPath, int sequenceId)
{
    const QString currentPath = m_project->path();
    if (!active() || currentPath.isEmpty())
        return 0;
    if (QFileInfo(projectPath).absoluteFilePath() == QFileInfo(currentPath).absoluteFilePath()) {
        emit message(tr("That sequence is already in this project."));
        return 0;
    }
    const QJsonObject source = readJson(projectPath);
    QJsonObject entry;
    for (const QJsonValue v : source.value("sequences").toArray())
        if (v.toObject().value("id").toInt() == sequenceId)
            entry = v.toObject();
    if (entry.isEmpty())
        return 0;
    for (auto it = m_references.begin(); it != m_references.end(); ++it) {
        const QJsonObject r = it.value().toObject();
        if (QFileInfo(resolveProject(r.value("project").toString())).absoluteFilePath() == QFileInfo(projectPath).absoluteFilePath()
            && r.value("id").toInt() == sequenceId) {
            emit message(tr("%1 is already referenced here.").arg(entry.value("name").toString()));
            return it.key().toInt();
        }
    }
    if (m_project->dirty() && !m_project->save())
        return 0;
    QJsonObject cur = Project::toJson(currentPath, m_project->document());
    QJsonArray seqs = cur.value("sequences").toArray();
    const int id = maxId(seqs) + 1;
    entry.insert("id", id);
    seqs.append(entry);
    cur.insert("sequences", seqs);
    // Its media, the same files, in this project's bin too.
    QJsonArray media = cur.value("media").toArray();
    QSet<QString> have;
    for (const QJsonValue v : media)
        have.insert(v.toObject().value("path").toString());
    const QDir dir = QFileInfo(currentPath).absoluteDir();
    for (const QString &path : mediaOfSequence(entry))
        if (!have.contains(path)) {
            media.append(QJsonObject{{"path", path}, {"relative", dir.relativeFilePath(path)}, {"in", -1.0}, {"out", -1.0}});
            have.insert(path);
        }
    cur.insert("media", media);
    m_references.insert(QString::number(id), QJsonObject{{"project", relativeProject(projectPath)}, {"id", sequenceId},
                                                         {"name", entry.value("name").toString()}});
    cur.insert("production", QJsonObject{{"references", m_references}});
    if (!writeJson(currentPath, cur))
        return 0;
    m_project->open(currentPath);
    refresh();
    emit message(tr("Referenced %1 from %2").arg(entry.value("name").toString(), QFileInfo(projectPath).completeBaseName()));
    return id;
}

bool Production::breakReference(int localId)
{
    if (!m_references.contains(QString::number(localId)))
        return false;
    m_references.remove(QString::number(localId));
    m_project->markChanged();
    emit changed();
    return true;
}

void Production::updateReferences()
{
    if (!active() || m_references.isEmpty() || m_referencesBusy)
        return;
    // The stats, the reads and parses of referenced projects that changed,
    // and the probes of their media, on a worker (each 5 s poll could read
    // and parse a whole project on the GUI thread); applied here after.
    struct Ref { QString key, path; int sourceId; };
    QVector<Ref> refs;
    for (auto it = m_references.constBegin(); it != m_references.constEnd(); ++it) {
        const QJsonObject ref = it.value().toObject();
        refs.append(Ref{it.key(), resolveProject(ref.value("project").toString()), ref.value("id").toInt()});
    }
    struct Found { QString key, path; QDateTime modified; bool parsed = false; TimelineState state; };
    m_referencesBusy = true;
    QPointer<Production> self(this);
    ioPool()->start([self, refs, seen = m_seen] {
        QVector<Found> found;
        QHash<QString, MediaInfo> probes;
        for (const Ref &ref : refs) {
            const QFileInfo info(ref.path);
            if (!info.exists() || seen.value(ref.path) == info.lastModified())
                continue;
            Found f{ref.key, ref.path, info.lastModified()};
            for (const QJsonValue v : readJson(ref.path).value("sequences").toArray()) {
                const QJsonObject o = v.toObject();
                if (o.value("id").toInt() != ref.sourceId)
                    continue;
                QString error;
                f.state = TimelineState::fromJson(o.value("sequence").toObject(), &error);
                f.parsed = error.isEmpty();
                if (f.parsed)
                    for (const Clip &clip : std::as_const(f.state.clips))
                        if (clip.kind == "media" && !clip.path.isEmpty() && !probes.contains(clip.path))
                            probes.insert(clip.path, MediaInfo::probe(clip.path));
                break;
            }
            found.append(f);
        }
        QMetaObject::invokeMethod(qApp, [self, found, probes] {
            if (!self)
                return;
            self->m_referencesBusy = false;
            if (!self->active())
                return;
            QVector<SequenceEntry> library;
            bool copied = false, changedAny = false;
            for (const Found &f : found) {
                self->m_seen.insert(f.path, f.modified);
                if (!f.parsed || !self->m_references.contains(f.key))
                    continue;
                if (!copied) {
                    library = self->m_timeline->library(); // only once something changed
                    copied = true;
                }
                for (SequenceEntry &entry : library)
                    if (entry.id == f.key.toInt() && !(entry.state == f.state)) {
                        entry.state = f.state;
                        changedAny = true;
                        for (const Clip &clip : std::as_const(f.state.clips))
                            if (clip.kind == "media" && !clip.path.isEmpty() && !self->m_pool->info(clip.path))
                                self->m_pool->addProbed(probes.value(clip.path), 0);
                    }
            }
            if (changedAny) {
                self->m_timeline->applyLibrary(library, self->m_timeline->activeSequence());
                self->m_project->markChanged();
                emit self->message(tr("Updated referenced sequences from their projects."));
                emit self->referencesUpdated();
            }
        }, Qt::QueuedConnection);
    });
}

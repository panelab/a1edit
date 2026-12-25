#include "teamproject.h"
#include "mediapool.h"

#include "project.h"
#include "teammerge.h"
#include "parallel.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QPointer>
#include <QSet>
#include <QUuid>

namespace {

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

// Creates `path` only if nobody else has: two people sharing at once both
// try for the same version number, and one of them has to go again.
// Written whole under a temporary name first (a full or dropped share then
// leaves no truncated version, and a teammate polling mid-write sees none),
// then renamed into place: QFile::rename never replaces an existing file.
bool writeNew(const QString &path, const QJsonObject &json)
{
    if (QFileInfo::exists(path))
        return false;
    const QString temporary = QStringLiteral("%1.part-%2").arg(path).arg(QCoreApplication::applicationPid());
    QFile file(temporary);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray data = QJsonDocument(json).toJson(QJsonDocument::Indented);
    bool ok = file.write(data) == data.size() && file.flush();
    file.close();
    ok = ok && file.error() == QFileDevice::NoError;
    if (!ok || !QFile::rename(temporary, path)) {
        QFile::remove(temporary);
        return false;
    }
    return true;
}

// What's only about this copy: the team link, the production link, open
// tabs and bin views.
QJsonObject forSharing(QJsonObject json)
{
    json.remove("team");
    json.remove("production");
    return json;
}

QJsonObject comparable(QJsonObject json)
{
    json = forSharing(json);
    for (const char *key : {"app", "version", "minVersion", "schemaVersion", "appVersion", "activeSequence", "openSequences"})
        json.remove(key);
    QJsonObject org = json.value("organization").toObject();
    org.remove("viewState");
    org.remove("freeform");
    json.insert("organization", org);
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        o.remove("relative");
        o.remove("meta");
        media[i] = o;
    }
    json.insert("media", media);
    return json;
}

// Media paths for this machine: a file missing at its absolute path but
// found by its path relative to `from` moves there, clips with it.
QJsonObject localize(QJsonObject json, const QString &from)
{
    const QDir dir(from);
    QHash<QString, QString> moved;
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        const QString path = o.value("path").toString(), relative = o.value("relative").toString();
        if (QFileInfo::exists(path) || relative.isEmpty())
            continue;
        const QString found = QFileInfo(dir.filePath(relative)).absoluteFilePath();
        if (!QFileInfo::exists(found))
            continue;
        moved.insert(path, found);
        o.insert("path", found);
        media[i] = o;
    }
    if (moved.isEmpty())
        return json;
    json.insert("media", media);
    QJsonArray sequences = json.value("sequences").toArray();
    for (int i = 0; i < sequences.size(); ++i) {
        QJsonObject entry = sequences[i].toObject();
        QJsonObject seq = entry.value("sequence").toObject();
        QJsonArray clips = seq.value("clips").toArray();
        for (int c = 0; c < clips.size(); ++c) {
            QJsonObject clip = clips[c].toObject();
            if (moved.contains(clip.value("path").toString())) {
                clip.insert("path", moved.value(clip.value("path").toString()));
                clips[c] = clip;
            }
        }
        seq.insert("clips", clips);
        entry.insert("sequence", seq);
        sequences[i] = entry;
    }
    json.insert("sequences", sequences);
    return json;
}

// Each media file's path relative to where the JSON is being written.
QJsonObject rebase(QJsonObject json, const QString &to)
{
    const QDir dir(to);
    QJsonArray media = json.value("media").toArray();
    for (int i = 0; i < media.size(); ++i) {
        QJsonObject o = media[i].toObject();
        o.insert("relative", dir.relativeFilePath(o.value("path").toString()));
        media[i] = o;
    }
    json.insert("media", media);
    return json;
}

QString userName()
{
    QString name = qEnvironmentVariable("USER");
    if (name.isEmpty())
        name = qEnvironmentVariable("USERNAME");
    return name.isEmpty() ? QStringLiteral("Editor") : name;
}

QString safeName(QString name)
{
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 ._-]")), "_");
    return name.trimmed().isEmpty() ? QStringLiteral("Editor") : name.trimmed();
}

} // namespace

TeamProject::TeamProject(Project *project, QObject *parent) : QObject(parent), m_project(project)
{
    m_member = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_project->addSection(
        "team",
        [this]() -> QJsonValue {
            if (!shared())
                return QJsonValue::Undefined;
            return QJsonObject{{"folder", m_folder}, {"base", m_base}, {"member", m_member}};
        },
        [this](const QJsonValue &value) { loadSection(value); });
    m_poll.setInterval(4000);
    connect(&m_poll, &QTimer::timeout, this, &TeamProject::refreshLater);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &TeamProject::refreshLater);
    m_liveTimer.setSingleShot(true);
    connect(&m_liveTimer, &QTimer::timeout, this, &TeamProject::liveSave);
    // outgoing() is worked out once per change, not on every read.
    connect(m_project, &Project::opened, this, [this] { m_outgoingKnown = false; });
    connect(m_project, &Project::pathChanged, this, [this] { m_outgoingKnown = false; });
    connect(m_project, &Project::dirtyChanged, this, [this] {
        m_outgoingKnown = false;
        if (shared() && m_autoSaveSeconds > 0 && m_project->dirty() && !m_applying)
            m_liveTimer.start(m_autoSaveSeconds * 1000);
        emit stateChanged();
    });
}

QString TeamProject::versionFile(const QString &folder, int n)
{
    return QDir(folder).filePath(QString("versions/%1.a1edit").arg(n, 6, 10, QChar('0')));
}

QString TeamProject::name() const
{
    if (!shared())
        return {};
    // team.json on the share, read once per folder (it was parsed on every
    // read of the property).
    if (m_nameFolder != m_folder) {
        m_name = readJson(QDir(m_folder).filePath("team.json")).value("name").toString();
        m_nameFolder = m_folder;
    }
    return m_name.isEmpty() ? QFileInfo(m_folder).completeBaseName() : m_name;
}

QString TeamProject::author() const
{
    return m_author.trimmed().isEmpty() ? userName() : m_author.trimmed();
}

void TeamProject::setAuthor(const QString &author)
{
    if (author == m_author)
        return;
    m_author = author;
    emit authorChanged();
}

void TeamProject::setAutoSaveSeconds(int seconds)
{
    seconds = qBound(0, seconds, 3600);
    if (seconds == m_autoSaveSeconds)
        return;
    m_autoSaveSeconds = seconds;
    if (seconds == 0)
        m_liveTimer.stop();
    emit stateChanged();
}

QStringList TeamProject::collaborators() const
{
    QStringList list;
    QSet<QString> seen;
    const auto add = [&](const QVariant &v) {
        const QString who = v.toMap().value("author").toString();
        if (!who.isEmpty() && !seen.contains(who)) {
            seen.insert(who);
            list.append(who);
        }
    };
    for (const QVariant &v : m_versions)
        add(v);
    for (const QVariant &v : m_locks)
        add(v);
    return list;
}

QJsonObject TeamProject::currentJson() const
{
    return Project::toJson(m_project->path().isEmpty() ? QStringLiteral("untitled.a1edit") : m_project->path(),
                           m_project->document());
}

QJsonObject TeamProject::versionJson(int n) const
{
    if (!shared() || n <= 0)
        return {};
    // A published version never changes: the last one read is kept (the
    // base is read again and again, often from a network share).
    const QString file = versionFile(m_folder, n);
    if (file == m_versionJsonFile && !m_versionJson.isEmpty())
        return m_versionJson;
    const QJsonObject json = localize(readJson(file), QFileInfo(file).absolutePath());
    if (!json.isEmpty()) {
        m_versionJsonFile = file;
        m_versionJson = json;
    }
    return json;
}

bool TeamProject::outgoing() const
{
    if (!shared())
        return false;
    if (m_project->dirty())
        return true;
    // A clean project only differs from its base after a save, an open or a
    // new base: worked out then, not on each of QML's reads.
    if (m_outgoingKnown && m_outgoingBase == m_base && m_outgoingFolder == m_folder)
        return m_outgoing;
    m_outgoing = comparable(currentJson()) != comparable(versionJson(m_base));
    m_outgoingKnown = true;
    m_outgoingBase = m_base;
    m_outgoingFolder = m_folder;
    return m_outgoing;
}

QString TeamProject::lockedBy(int id) const
{
    const QVariantMap lock = m_locks.value(QString::number(id)).toMap();
    // My own lock reads as my current name, whatever name it was taken under.
    if (!lock.value("owner").toString().isEmpty() && lock.value("owner").toString() == m_member)
        return author();
    return lock.value("author").toString();
}

void TeamProject::loadSection(const QJsonValue &value)
{
    if (m_applying)
        return;
    const QJsonObject o = value.toObject();
    m_folder = o.value("folder").toString();
    m_base = o.value("base").toInt();
    if (const QString member = o.value("member").toString(); !member.isEmpty())
        m_member = member;
    m_latest = m_base;
    m_conflicts.clear();
    emit conflictsChanged();
    watch();
    refresh();
    emit stateChanged();
}

void TeamProject::watch()
{
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    if (!shared()) {
        m_poll.stop();
        return;
    }
    QDir(m_folder).mkpath("versions");
    QDir(m_folder).mkpath("locks");
    m_watcher.addPaths({QDir(m_folder).filePath("versions"), QDir(m_folder).filePath("locks")});
    // Network and synced folders don't always report changes.
    m_poll.start();
}

// What the team folder holds now: the newest version, the sequence locks,
// and the notes of versions not read before (any thread).
TeamProject::Scan TeamProject::scanFolder(const QString &folder, const QSet<int> &known)
{
    Scan scan;
    scan.folder = folder;
    const QDir versionsDir(QDir(folder).filePath("versions"));
    for (const QString &file : versionsDir.entryList({"*.a1edit"}, QDir::Files)) {
        const int n = QFileInfo(file).completeBaseName().toInt();
        scan.latest = std::max(scan.latest, n);
        scan.present.insert(n);
    }
    for (const QFileInfo &file : QDir(QDir(folder).filePath("locks")).entryInfoList({"seq-*.json"}, QDir::Files)) {
        QVariantMap o = readJson(file.absoluteFilePath()).toVariantMap();
        // Being written or unreadable: still a lock (it was read as none,
        // so a teammate's locked sequence could be shared over).
        if (o.value("author").toString().isEmpty())
            o.insert("author", tr("someone"));
        scan.locks.insert(file.completeBaseName().mid(4), o);
    }
    for (const int n : std::as_const(scan.present))
        if (!known.contains(n))
            scan.metas.insert(n, readJson(versionsDir.filePath(QString("%1.json").arg(n, 6, 10, QChar('0')))).toVariantMap());
    return scan;
}

void TeamProject::refresh()
{
    if (!shared())
        return;
    QSet<int> known;
    if (m_versionMetaFolder == m_folder)
        for (auto it = m_versionMeta.cbegin(); it != m_versionMeta.cend(); ++it)
            known.insert(it.key());
    applyScan(scanFolder(m_folder, known));
}

void TeamProject::refreshLater()
{
    // The poll and the folder watch: the listing and lock reads on a worker
    // (a slow network or synced folder stalled the window every 4 s).
    if (!shared())
        return;
    if (m_scanning) {
        m_rescan = true;
        return;
    }
    m_scanning = true;
    QSet<int> known;
    if (m_versionMetaFolder == m_folder)
        for (auto it = m_versionMeta.cbegin(); it != m_versionMeta.cend(); ++it)
            known.insert(it.key());
    QPointer<TeamProject> self(this);
    ioPool()->start([self, folder = m_folder, known] {
        const Scan scan = scanFolder(folder, known);
        QMetaObject::invokeMethod(qApp, [self, scan] {
            if (!self)
                return;
            self->m_scanning = false;
            if (scan.folder == self->m_folder && self->shared())
                self->applyScan(scan);
            if (std::exchange(self->m_rescan, false))
                self->refreshLater();
        }, Qt::QueuedConnection);
    });
}

void TeamProject::applyScan(const Scan &scan)
{
    const int latest = scan.latest;
    const QVariantMap &locks = scan.locks;
    // Also when a listed version's notes were missing (a peer writes them
    // just after the version): they're read again until they arrive.
    const bool newVersions = latest != m_latest || m_versions.isEmpty() || m_versionMetaMissing;
    if (newVersions)
        m_versionMetaMissing = false;
    const bool changed = newVersions || locks != m_locks;
    m_latest = latest;
    m_locks = locks;
    if (m_versionMetaFolder != m_folder) {
        m_versionMeta.clear();
        m_versionMetaFolder = m_folder;
    }
    // Published versions never change: each one's notes are read once.
    for (auto it = scan.metas.cbegin(); it != scan.metas.cend(); ++it)
        if (!it.value().isEmpty()) // written just after the version: maybe not there yet
            m_versionMeta.insert(it.key(), it.value());
        else
            m_versionMetaMissing = true;
    if (newVersions) {
        QVariantList list;
        for (int n = latest; n >= 1; --n) {
            if (!scan.present.contains(n))
                continue;
            QVariantMap meta = m_versionMeta.value(n);
            meta.insert("version", n);
            if (!meta.contains("author"))
                meta.insert("author", tr("Unknown"));
            meta.insert("current", n == m_base);
            list.append(meta);
        }
        m_versions = list;
        emit versionsChanged();
    }
    if (changed)
        emit stateChanged();
}

QString TeamProject::shareProject(const QString &parentFolder)
{
    if (m_project->path().isEmpty()) {
        emit message(tr("Save the project before sharing it."));
        return {};
    }
    if (parentFolder.isEmpty() || !QDir().mkpath(parentFolder)) {
        emit message(tr("Choose a team folder I can write to."));
        return {};
    }
    QString folder = QDir(parentFolder).filePath(m_project->title() + ".a1team");
    for (int i = 2; QFileInfo::exists(folder); ++i)
        folder = QDir(parentFolder).filePath(QString("%1 %2.a1team").arg(m_project->title()).arg(i));
    if (!QDir().mkpath(QDir(folder).filePath("versions")) || !QDir().mkpath(QDir(folder).filePath("locks"))) {
        emit message(tr("Couldn't make %1").arg(folder));
        return {};
    }
    if (!writeJson(QDir(folder).filePath("team.json"),
                   {{"app", "a1edit-team"}, {"name", m_project->title()}, {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                    {"createdBy", author()}})) {
        QDir(folder).removeRecursively();
        emit message(tr("Couldn't write the team project file in %1").arg(folder));
        return {};
    }
    m_folder = QFileInfo(folder).absoluteFilePath();
    m_nameFolder.clear(); // team.json was just written
    m_base = 0;
    m_latest = 0;
    m_versions.clear();
    if (!publish(currentJson(), tr("Shared the project"), {})) {
        m_folder.clear();
        return {};
    }
    watch();
    refresh();
    m_project->save(); // my copy remembers the team folder
    emit stateChanged();
    emit message(tr("Shared %1 to %2").arg(m_project->title(), parentFolder));
    return m_folder;
}

bool TeamProject::join(const QString &teamFolder, const QString &localPath)
{
    QString folder = teamFolder;
    if (folder.endsWith("team.json"))
        folder = QFileInfo(folder).absolutePath();
    int latest = 0;
    for (const QString &file : QDir(QDir(folder).filePath("versions")).entryList({"*.a1edit"}, QDir::Files))
        latest = std::max(latest, QFileInfo(file).completeBaseName().toInt());
    if (latest == 0) {
        emit message(tr("%1 isn't a team project.").arg(QFileInfo(folder).fileName()));
        return false;
    }
    const QString file = versionFile(folder, latest);
    QJsonObject json = localize(readJson(file), QFileInfo(file).absolutePath());
    // A version that doesn't read as a project (partial, corrupt) must not
    // be written over whatever is at the local path.
    const QString joinApp = json.value("app").toString();
    if ((joinApp != QLatin1String("a1edit") && joinApp != QLatin1String("premiercro")) || !json.contains("sequences")) {
        emit message(tr("Version %1 of the team project can't be read; nothing was written.").arg(latest));
        return false;
    }
    const QString target = Project::isProjectFile(localPath) ? localPath : localPath + ".a1edit";
    QDir().mkpath(QFileInfo(target).absolutePath());
    json.insert("team", QJsonObject{{"folder", QFileInfo(folder).absoluteFilePath()}, {"base", latest},
                                    {"member", QUuid::createUuid().toString(QUuid::WithoutBraces)}});
    if (!writeJson(target, rebase(json, QFileInfo(target).absolutePath()))) {
        emit message(tr("Couldn't write %1").arg(target));
        return false;
    }
    return m_project->open(target);
}

void TeamProject::leave()
{
    if (!shared())
        return;
    m_folder.clear();
    m_base = m_latest = 0;
    m_versions.clear();
    m_locks.clear();
    watch();
    m_project->markChanged();
    emit versionsChanged();
    emit stateChanged();
}

bool TeamProject::apply(const QJsonObject &json, int base)
{
    const QString path = m_project->path();
    if (path.isEmpty())
        return false;
    QJsonObject out = json;
    out.insert("team", QJsonObject{{"folder", m_folder}, {"base", base}, {"member", m_member}});
    out = rebase(out, QFileInfo(path).absolutePath());
    // Checked before it replaces the project on disk: a merge that doesn't
    // load must leave the file (and the document on screen) as they were.
    const QString candidate = path + ".merge";
    QString error;
    Project::Document check;
    if (!writeJson(candidate, out) || !Project::readFile(candidate, &check, &error)) {
        QFile::remove(candidate);
        emit message(error.isEmpty() ? tr("Couldn't write %1").arg(candidate) : tr("The merged project doesn't open: %1").arg(error));
        return false;
    }
    // The file it replaces stays beside it until the new one has opened.
    const QString backup = path + ".before-merge";
    QFile::remove(backup);
    const bool backedUp = QFile::copy(path, backup);
    QFile::remove(path);
    if (!QFile::rename(candidate, path)) {
        if (backedUp)
            QFile::copy(backup, path);
        QFile::remove(candidate);
        emit message(tr("Couldn't write %1").arg(path));
        return false;
    }
    m_applying = true;
    const bool ok = m_project->open(path);
    m_applying = false;
    if (!ok && backedUp) {
        QFile::remove(path);
        QFile::copy(backup, path);
    }
    if (ok)
        QFile::remove(backup);
    return ok;
}

QJsonObject TeamProject::readVersion(const QString &folder, int n)
{
    if (folder.isEmpty() || n <= 0)
        return {};
    const QString file = versionFile(folder, n);
    return localize(readJson(file), QFileInfo(file).absolutePath());
}

TeamProject::MergeWork TeamProject::computeMerge(const QString &folder, int latest, int baseVersion, const QJsonObject &mine,
                                                 const QHash<QString, QString> &choices)
{
    MergeWork w;
    w.latest = latest;
    w.mine = mine;
    w.theirs = readVersion(folder, latest);
    if (w.theirs.isEmpty())
        return w;
    w.base = readVersion(folder, baseVersion);
    teammerge::Result result = teammerge::merge(w.base, mine, w.theirs, choices);
    w.conflicts = result.conflicts;
    if (!w.conflicts.isEmpty() && choices.isEmpty())
        return w;
    const QJsonObject base = comparable(w.base);
    w.changes = teammerge::describeChanges(base, comparable(w.theirs));
    // Unchanged on my side: theirs as it is.
    w.fastForward = comparable(mine) == base;
    w.merged = w.fastForward ? w.theirs : result.merged;
    w.merged.insert("activeSequence", mine.value("activeSequence"));
    w.merged.insert("openSequences", mine.value("openSequences"));
    if (mine.contains("production"))
        w.merged.insert("production", mine.value("production"));
    return w;
}

bool TeamProject::showConflicts(const QList<teammerge::Conflict> &conflicts, int latest)
{
    m_pendingLatest = latest;
    QVariantList list;
    auto summary = [](const QJsonValue &v) {
        if (v.isUndefined())
            return tr("(deleted)");
        if (v.isObject()) {
            const QJsonObject o = v.toObject();
            QStringList bits;
            for (const char *key : {"name", "start", "duration", "track", "text"})
                if (o.contains(key))
                    bits.append(QString("%1 %2").arg(key, o.value(key).isString() ? o.value(key).toString()
                                                                              : QString::number(o.value(key).toDouble())));
            return bits.isEmpty() ? tr("changed") : bits.join(", ");
        }
        return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1).left(80);
    };
    for (const teammerge::Conflict &c : conflicts)
        list.append(QVariantMap{{"path", c.path}, {"label", c.label}, {"kind", c.kind},
                                {"mine", summary(c.mine)}, {"theirs", summary(c.theirs)}});
    m_conflicts = list;
    emit conflictsChanged();
    emit message(tr("%n change(s) conflict with version %1. Choose which to keep.", "", int(list.size())).arg(latest));
    return false;
}

void TeamProject::afterMerge(int latest, bool keepDirty, const QStringList &changes)
{
    m_base = latest;
    m_pendingLatest = 0;
    if (!m_conflicts.isEmpty()) {
        m_conflicts.clear();
        emit conflictsChanged();
    }
    if (keepDirty)
        m_project->markChanged();
    refresh();
    emit stateChanged();
    QString who;
    for (const QVariant &v : m_versions)
        if (v.toMap().value("version").toInt() == latest)
            who = v.toMap().value("author").toString();
    emit message(changes.isEmpty() ? tr("Got version %1 from %2").arg(latest).arg(who)
                                   : tr("Got version %1 from %2: %3").arg(latest).arg(who, changes.join("; ")));
}

bool TeamProject::mergeLatest(const QHash<QString, QString> &choices)
{
    const int latest = m_pendingLatest > 0 ? m_pendingLatest : m_latest;
    const MergeWork w = computeMerge(m_folder, latest, m_base, currentJson(), choices);
    if (w.theirs.isEmpty()) {
        emit message(tr("Couldn't read version %1 of the team project.").arg(latest));
        return false;
    }
    if (!w.conflicts.isEmpty() && choices.isEmpty())
        return showConflicts(w.conflicts, latest);
    // My copy is based on `latest` only once the merge is really in it: a
    // failed apply must not let the next share skip their changes.
    if (!apply(w.merged, latest))
        return false;
    afterMerge(latest, !w.fastForward, w.changes);
    return true;
}

void TeamProject::setBusy(bool on)
{
    if (m_busy == on)
        return;
    m_busy = on;
    emit busyChanged();
}

void TeamProject::mergeLatestLater(const QHash<QString, QString> &choices, const std::function<void(bool)> &then)
{
    const int latest = m_pendingLatest > 0 ? m_pendingLatest : m_latest;
    // The document is the GUI's snapshot; serializing it, reading both
    // versions and merging happen on a worker.
    const Project::Document doc = m_project->document();
    const QString path = m_project->path().isEmpty() ? QStringLiteral("untitled.a1edit") : m_project->path();
    setBusy(true);
    QPointer<TeamProject> self(this);
    ioPool()->start([self, doc, path, folder = m_folder, latest, base = m_base, choices, then] {
        const MergeWork w = computeMerge(folder, latest, base, Project::toJson(path, doc), choices);
        QMetaObject::invokeMethod(qApp, [self, w, choices, then] {
            if (!self)
                return;
            if (w.theirs.isEmpty()) {
                self->setBusy(false);
                emit self->message(tr("Couldn't read version %1 of the team project.").arg(w.latest));
                then(false);
                return;
            }
            if (!w.conflicts.isEmpty() && choices.isEmpty()) {
                self->setBusy(false);
                self->showConflicts(w.conflicts, w.latest);
                then(false);
                return;
            }
            self->applyLater(w.merged, w.latest, [self, w, then](bool ok) {
                if (!self)
                    return;
                self->setBusy(false);
                if (ok)
                    self->afterMerge(w.latest, !w.fastForward, w.changes);
                then(ok);
            });
        }, Qt::QueuedConnection);
    });
}

void TeamProject::applyLater(const QJsonObject &json, int base, const std::function<void(bool)> &then)
{
    const QString path = m_project->path();
    if (path.isEmpty()) {
        then(false);
        return;
    }
    QJsonObject out = json;
    out.insert("team", QJsonObject{{"folder", m_folder}, {"base", base}, {"member", m_member}});
    struct Written {
        bool ok = false;
        QString error, backup;
        bool backedUp = false;
        std::shared_ptr<Project::Document> doc;
        QList<MediaInfo> probed;
    };
    // Rebased, written, checked by reading it back, its media probed and
    // swapped in on a worker; opened on the GUI thread from that reading
    // (apply() re-read and re-probed it all there).
    QPointer<TeamProject> self(this);
    ioPool()->start([self, out, path, then] {
        Written w;
        const QJsonObject rebased = rebase(out, QFileInfo(path).absolutePath());
        const QString candidate = path + ".merge";
        w.doc = std::make_shared<Project::Document>();
        if (!writeJson(candidate, rebased) || !Project::readFile(candidate, w.doc.get(), &w.error)) {
            QFile::remove(candidate);
            w.error = w.error.isEmpty() ? tr("Couldn't write %1").arg(candidate) : tr("The merged project doesn't open: %1").arg(w.error);
        } else {
            w.probed = MediaPool::probeAll(w.doc->media);
            // The file it replaces stays beside it until the new one has opened.
            w.backup = path + ".before-merge";
            QFile::remove(w.backup);
            w.backedUp = QFile::copy(path, w.backup);
            QFile::remove(path);
            if (!QFile::rename(candidate, path)) {
                if (w.backedUp)
                    QFile::copy(w.backup, path);
                QFile::remove(candidate);
                w.error = tr("Couldn't write %1").arg(path);
            } else {
                w.ok = true;
            }
        }
        QMetaObject::invokeMethod(qApp, [self, w, path, then] {
            if (!self)
                return;
            if (!w.ok) {
                emit self->message(w.error);
                then(false);
                return;
            }
            self->m_applying = true;
            const bool ok = self->m_project->openDocument(path, *w.doc, &w.probed);
            self->m_applying = false;
            if (!ok && w.backedUp) {
                QFile::remove(path);
                QFile::copy(w.backup, path);
            }
            if (ok)
                QFile::remove(w.backup);
            then(ok);
        }, Qt::QueuedConnection);
    });
}

void TeamProject::getLatestLater()
{
    if (!shared() || m_busy)
        return;
    refresh();
    if (m_latest <= m_base) {
        emit message(tr("Already up to date (version %1).").arg(m_base));
        return;
    }
    m_pendingLatest = 0;
    mergeLatestLater({}, [](bool) {});
}

void TeamProject::resolveLater(const QVariantMap &choices)
{
    if (m_conflicts.isEmpty() || m_busy)
        return;
    QHash<QString, QString> map;
    for (const QVariant &v : m_conflicts) {
        const QString path = v.toMap().value("path").toString();
        map.insert(path, choices.value(path, "mine").toString());
    }
    QPointer<TeamProject> self(this);
    mergeLatestLater(map, [self](bool ok) {
        if (!self || !ok || !self->m_shareAfterResolve)
            return;
        self->m_shareAfterResolve = false;
        self->shareRestLater(self->m_pendingComment);
    });
}

void TeamProject::shareChangesLater(const QString &comment)
{
    if (!shared() || m_busy)
        return;
    refresh();
    if (m_latest > m_base) {
        m_shareAfterResolve = true;
        m_pendingComment = comment;
        m_pendingLatest = 0;
        QPointer<TeamProject> self(this);
        mergeLatestLater({}, [self, comment](bool ok) {
            if (!self || !ok)
                return; // the conflict dialog finishes it
            self->m_shareAfterResolve = false;
            self->shareRestLater(comment);
        });
        return;
    }
    shareRestLater(comment);
}

void TeamProject::shareRestLater(const QString &comment)
{
    // Serializing mine, reading the base and comparing them on a worker.
    const Project::Document doc = m_project->document();
    const QString path = m_project->path().isEmpty() ? QStringLiteral("untitled.a1edit") : m_project->path();
    setBusy(true);
    QPointer<TeamProject> self(this);
    ioPool()->start([self, doc, path, folder = m_folder, baseVersion = m_base, comment] {
        const QJsonObject mine = Project::toJson(path, doc);
        const QJsonObject base = readVersion(folder, baseVersion);
        const QJsonObject mineComparable = comparable(mine), baseComparable = comparable(base);
        const bool same = mineComparable == baseComparable;
        const QList<int> changed = same ? QList<int>() : teammerge::changedSequences(baseComparable, mineComparable);
        QMetaObject::invokeMethod(qApp, [self, mine, base, same, changed, comment] {
            if (!self)
                return;
            self->setBusy(false);
            if (same) {
                if (self->m_project->dirty())
                    self->m_project->save();
                emit self->message(tr("No changes to share."));
                return;
            }
            for (const int id : changed) {
                const QString who = self->lockedBy(id);
                if (!who.isEmpty() && who != self->author()) {
                    emit self->message(tr("%1 has locked a sequence I changed; it can't be shared until they unlock it.").arg(who));
                    return;
                }
            }
            if (!self->publish(mine, comment, base))
                return;
            // My copy remembers the version it now matches.
            self->m_project->save();
            self->refresh();
            emit self->stateChanged();
            emit self->message(tr("Shared version %1").arg(self->m_base));
        }, Qt::QueuedConnection);
    });
}

bool TeamProject::getLatest()
{
    if (!shared())
        return false;
    refresh();
    if (m_latest <= m_base) {
        emit message(tr("Already up to date (version %1).").arg(m_base));
        return true;
    }
    m_pendingLatest = 0;
    return mergeLatest({});
}

bool TeamProject::resolve(const QVariantMap &choices)
{
    if (m_conflicts.isEmpty())
        return false;
    QHash<QString, QString> map;
    for (const QVariant &v : m_conflicts) {
        const QString path = v.toMap().value("path").toString();
        map.insert(path, choices.value(path, "mine").toString());
    }
    if (!mergeLatest(map))
        return false;
    if (m_shareAfterResolve) {
        m_shareAfterResolve = false;
        return shareChanges(m_pendingComment);
    }
    return true;
}

void TeamProject::cancelResolve()
{
    m_shareAfterResolve = false;
    m_pendingLatest = 0;
    m_conflicts.clear();
    emit conflictsChanged();
}

bool TeamProject::shareChanges(const QString &comment)
{
    if (!shared())
        return false;
    refresh();
    if (m_latest > m_base) {
        m_shareAfterResolve = true;
        m_pendingComment = comment;
        m_pendingLatest = 0;
        if (!mergeLatest({}))
            return false; // the conflict dialog finishes it
        m_shareAfterResolve = false;
    }
    const QJsonObject mine = currentJson();
    const QJsonObject base = versionJson(m_base);
    if (comparable(mine) == comparable(base)) {
        if (m_project->dirty())
            m_project->save();
        emit message(tr("No changes to share."));
        return true;
    }
    for (const int id : teammerge::changedSequences(comparable(base), comparable(mine))) {
        const QString who = lockedBy(id);
        if (!who.isEmpty() && who != author()) {
            emit message(tr("%1 has locked a sequence I changed; it can't be shared until they unlock it.").arg(who));
            return false;
        }
    }
    if (!publish(mine, comment, base))
        return false;
    // My copy remembers the version it now matches.
    m_project->save();
    refresh();
    emit stateChanged();
    emit message(tr("Shared version %1").arg(m_base));
    return true;
}

bool TeamProject::publish(const QJsonObject &json, const QString &comment, const QJsonObject &previous)
{
    const QString versions = QDir(m_folder).filePath("versions");
    QDir().mkpath(versions);
    const QJsonObject shared = rebase(forSharing(json), versions);
    int n = std::max(m_latest, m_base) + 1;
    // Another copy took this number first: their version has to be merged
    // before mine can follow it.
    if (!writeNew(versionFile(m_folder, n), shared)) {
        refresh();
        emit message(tr("Someone shared at the same moment. Get Latest, then share again."));
        return false;
    }
    const QStringList changes = previous.isEmpty() ? QStringList{tr("Created the team project")}
                                                   : teammerge::describeChanges(comparable(previous), comparable(json));
    if (!writeJson(QDir(versions).filePath(QString("%1.json").arg(n, 6, 10, QChar('0'))),
                   {{"version", n}, {"author", author()}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                    {"comment", comment}, {"changes", QJsonArray::fromStringList(changes)}}))
        emit message(tr("Version %1 was shared, but its author and comment couldn't be written.").arg(n));
    m_base = n;
    m_latest = n;
    m_versions.clear(); // re-read
    return true;
}

bool TeamProject::restoreVersion(int n)
{
    const QJsonObject json = versionJson(n);
    if (json.isEmpty()) {
        emit message(tr("Couldn't read version %1.").arg(n));
        return false;
    }
    refresh();
    // Restored on top of the newest version, so sharing makes it the next
    // (once the restore has really happened).
    const int base = std::max(m_base, m_latest);
    QJsonObject restored = json;
    const QJsonObject mine = currentJson();
    restored.insert("activeSequence", mine.value("activeSequence"));
    restored.insert("openSequences", mine.value("openSequences"));
    if (mine.contains("production"))
        restored.insert("production", mine.value("production"));
    if (!apply(restored, base))
        return false;
    m_base = base;
    m_project->markChanged();
    emit message(tr("Restored version %1. Share My Changes to make it the newest version.").arg(n));
    emit stateChanged();
    return true;
}

bool TeamProject::lockSequence(int id)
{
    if (!shared())
        return false;
    const QString who = lockedBy(id);
    if (!who.isEmpty()) {
        if (who != author())
            emit message(tr("%1 has already locked this sequence.").arg(who));
        return who == author();
    }
    QDir(m_folder).mkpath("locks");
    const QString file = QDir(m_folder).filePath(QString("locks/seq-%1.json").arg(id));
    if (!writeNew(file, {{"author", author()}, {"owner", m_member}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}})) {
        refresh();
        return false;
    }
    refresh();
    return true;
}

bool TeamProject::unlockSequence(int id)
{
    if (!shared() || lockedBy(id).isEmpty())
        return false;
    if (lockedBy(id) != author()) {
        emit message(tr("Only %1 can unlock this sequence.").arg(lockedBy(id)));
        return false;
    }
    QFile::remove(QDir(m_folder).filePath(QString("locks/seq-%1.json").arg(id)));
    refresh();
    return true;
}

void TeamProject::liveSave()
{
    if (!shared() || !m_project->dirty() || m_project->path().isEmpty())
        return;
    // A copy of my work in progress beside the versions, so it survives
    // this machine; others see it in the history only once I share.
    // Both files are serialized and written on workers (from one copy of
    // the document for the shared one), not on the GUI thread.
    const QString dir = QDir(m_folder).filePath("autosave");
    const QString file = QDir(dir).filePath(safeName(author()) + ".a1edit");
    const QString path = m_project->path();
    QPointer<TeamProject> self(this);
    ioPool()->start([self, doc = m_project->document(), dir, file, path] {
        QDir().mkpath(dir);
        if (!writeJson(file, rebase(forSharing(Project::toJson(path, doc)), dir)))
            QMetaObject::invokeMethod(qApp, [self, file] {
                if (self)
                    emit self->message(tr("Couldn't save the team copy of my work to %1").arg(file));
            }, Qt::QueuedConnection);
    });
    m_project->saveInBackground();
}

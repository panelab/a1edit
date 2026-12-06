#include "projectlock.h"

#include "project.h"
#include "settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSysInfo>
#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#endif

namespace {
// Whether a process on this machine is still running.
bool processAlive(qint64 pid)
{
    if (pid <= 0)
        return false;
#if defined(Q_OS_WIN)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return GetLastError() == ERROR_ACCESS_DENIED; // there, but not ours to open
    DWORD code = 0;
    const bool running = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return running;
#else
    // Signal 0 checks without sending; EPERM means it's there under
    // another user.
    return pid <= qint64(INT32_MAX) && (::kill(pid_t(pid), 0) == 0 || errno == EPERM);
#endif
}
}

ProjectLock::ProjectLock(Project *project, Settings *prefs, QObject *parent)
    : QObject(parent), m_project(project), m_prefs(prefs)
{
    connect(m_project, &Project::opened, this, &ProjectLock::opened);
    connect(m_project, &Project::pathChanged, this, [this] {
        if (m_project->path().isEmpty())
            evaluate({}, false);
    });
    if (m_prefs)
        connect(m_prefs, &Settings::changed, this, [this](const QString &key) {
            if (key == "projectLocking") {
                // Turning it on takes the lock of the project already open
                // (or opens it read-only if someone holds it); off lets it go.
                if (!m_path.isEmpty())
                    evaluate(m_path, m_readOnly && m_lockedBy.isEmpty());
                emit changed();
            } else if (key == "collabAuthor") {
                if (m_held)
                    take(); // the note says the new name
                emit changed();
            }
        });
    // Changes to the project or its lock arrive in bursts (a save writes a
    // temporary file and renames it): looked at once they settle.
    m_settle.setSingleShot(true);
    m_settle.setInterval(300);
    connect(&m_settle, &QTimer::timeout, this, &ProjectLock::diskChanged);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
}

ProjectLock::~ProjectLock()
{
    release();
}

bool ProjectLock::enabled() const
{
    return m_prefs && m_prefs->get("projectLocking").toBool();
}

QString ProjectLock::state() const
{
    if (m_path.isEmpty())
        return QStringLiteral("closed");
    return m_readOnly ? QStringLiteral("readOnly") : QStringLiteral("readWrite");
}

QString ProjectLock::userName() const
{
    const QString set = m_prefs ? m_prefs->get("collabAuthor").toString().trimmed() : QString();
    if (!set.isEmpty())
        return set;
    const QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    return user.isEmpty() ? tr("Editor") : user;
}

QString ProjectLock::lockFileFor(const QString &projectPath)
{
    return projectPath.isEmpty() ? QString() : projectPath + QStringLiteral(".lock");
}

QVariantMap ProjectLock::holder(const QString &projectPath)
{
    QFile file(lockFileFor(projectPath));
    if (projectPath.isEmpty() || !file.open(QIODevice::ReadOnly))
        return {};
    const QVariantMap note = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    if (note.isEmpty())
        return {};
    // A lock left by a window on this machine that's gone (it crashed) holds
    // nothing. Another machine's can't be checked, so it stands until that
    // editor closes the project.
    const bool here = note.value("host").toString() == QSysInfo::machineHostName();
    if (here && !processAlive(note.value("pid").toLongLong()))
        return {};
    return note;
}

bool ProjectLock::mine(const QVariantMap &note) const
{
    return note.value("host").toString() == QSysInfo::machineHostName()
        && note.value("pid").toLongLong() == QCoreApplication::applicationPid();
}

void ProjectLock::opened(const QString &path)
{
    // Saving emits opened too: the same file, already mine, stays as it is.
    if (!m_nextReadOnly && path == m_path && (m_held || (!enabled() && !m_readOnly)))
        return;
    const bool readOnly = m_nextReadOnly;
    m_nextReadOnly = false;
    evaluate(path, readOnly);
}

void ProjectLock::evaluate(const QString &path, bool wantReadOnly)
{
    if (path != m_path || !enabled())
        release();
    m_path = path;
    m_lockedBy.clear();
    m_savedElsewhere = false;
    m_openedModified = path.isEmpty() ? 0 : QFileInfo(path).lastModified().toMSecsSinceEpoch();
    if (path.isEmpty()) {
        m_readOnly = false;
    } else if (!enabled()) {
        m_readOnly = wantReadOnly;
    } else {
        const QVariantMap note = holder(path);
        if (!note.isEmpty() && !mine(note)) {
            m_readOnly = true;
            m_lockedBy = note.value("user").toString();
            emit message(tr("%1 has %2 open, so it opened read-only.").arg(m_lockedBy, QFileInfo(path).completeBaseName()));
        } else if (wantReadOnly) {
            release();
            m_readOnly = true;
        } else {
            m_readOnly = !take();
        }
    }
    watch();
    emit changed();
}

bool ProjectLock::take()
{
    if (m_path.isEmpty())
        return false;
    QSaveFile file(lockFileFor(m_path));
    if (!file.open(QIODevice::WriteOnly)) {
        emit message(tr("Couldn't lock %1: %2").arg(QFileInfo(m_path).completeBaseName(), file.errorString()));
        return false;
    }
    const QJsonObject note{{"user", userName()}, {"host", QSysInfo::machineHostName()},
                           {"pid", QCoreApplication::applicationPid()},
                           {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                           {"app", QCoreApplication::applicationName()}};
    file.write(QJsonDocument(note).toJson(QJsonDocument::Indented));
    m_held = file.commit();
    return m_held;
}

void ProjectLock::release()
{
    if (!m_held)
        return;
    m_held = false;
    // Only my own note: someone may have taken it over since.
    const auto note = holder(m_path); // read once (a network round trip each)
    if (mine(note) || note.isEmpty())
        QFile::remove(lockFileFor(m_path));
}

bool ProjectLock::setWritable(bool writable)
{
    if (m_path.isEmpty())
        return false;
    if (!writable) {
        release();
        m_readOnly = true;
        watch();
        emit changed();
        return true;
    }
    if (enabled()) {
        const QVariantMap note = holder(m_path);
        if (!note.isEmpty() && !mine(note)) {
            m_lockedBy = note.value("user").toString();
            emit message(tr("%1 still has %2 open; it stays read-only until they close it.").arg(m_lockedBy, QFileInfo(m_path).completeBaseName()));
            emit changed();
            return false;
        }
        if (!take())
            return false;
    }
    if (m_savedElsewhere)
        emit message(tr("%1 changed on disk since it opened; reopen it before editing to keep those changes.").arg(QFileInfo(m_path).completeBaseName()));
    m_readOnly = false;
    m_lockedBy.clear();
    watch();
    emit changed();
    return true;
}

bool ProjectLock::openReadOnly(const QString &path)
{
    m_nextReadOnly = true;
    // A reopen of the file already open emits opened for the same path.
    if (QFileInfo(path).absoluteFilePath() == m_path)
        release();
    const bool ok = m_project->open(path);
    if (!ok)
        m_nextReadOnly = false;
    return ok;
}

void ProjectLock::recheck()
{
    diskChanged();
}

void ProjectLock::watch()
{
    // Watched only while read-only (to hear the holder save or let go); a
    // writable project has nothing to hear.
    const QStringList old = m_watcher.files() + m_watcher.directories();
    if (!old.isEmpty())
        m_watcher.removePaths(old);
    if (m_path.isEmpty() || !m_readOnly)
        return;
    m_watcher.addPath(m_path);
    m_watcher.addPath(QFileInfo(m_path).absolutePath());
}

void ProjectLock::diskChanged()
{
    if (m_path.isEmpty() || !m_readOnly)
        return;
    bool changedAny = false;
    // A save replaces the file: watch the new one.
    if (!m_watcher.files().contains(m_path) && QFileInfo::exists(m_path))
        m_watcher.addPath(m_path);
    const qint64 modified = QFileInfo(m_path).lastModified().toMSecsSinceEpoch();
    if (!m_savedElsewhere && modified != m_openedModified && QFileInfo::exists(m_path)) {
        m_savedElsewhere = true;
        changedAny = true;
        const QString who = m_lockedBy.isEmpty() ? tr("Someone") : m_lockedBy;
        emit message(tr("%1 saved %2. Reopen it to see their changes.").arg(who, QFileInfo(m_path).completeBaseName()));
    }
    if (enabled()) {
        const QVariantMap note = holder(m_path);
        const QString by = !note.isEmpty() && !mine(note) ? note.value("user").toString() : QString();
        if (by != m_lockedBy) {
            if (by.isEmpty())
                emit message(tr("%1 closed %2; you can make it writable now.").arg(m_lockedBy, QFileInfo(m_path).completeBaseName()));
            m_lockedBy = by;
            changedAny = true;
        }
    }
    if (changedAny)
        emit changed();
}

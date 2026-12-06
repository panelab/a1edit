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

#include <cstdlib>
#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#endif
#if defined(Q_OS_MACOS)
#include <sys/sysctl.h>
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

// When a process started, as an opaque number (0: unknown). A pid is reused
// after a crash and restart; the start time tells the new process from the
// one that wrote the lock.
qint64 processStarted(qint64 pid)
{
    if (pid <= 0)
        return 0;
#if defined(Q_OS_WIN)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    const bool ok = GetProcessTimes(h, &created, &exited, &kernel, &user);
    CloseHandle(h);
    return ok ? qint64((quint64(created.dwHighDateTime) << 32 | created.dwLowDateTime) / 10000) : 0;
#elif defined(Q_OS_MACOS)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, int(pid)};
    struct kinfo_proc info{};
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0 || size == 0)
        return 0;
    return qint64(info.kp_proc.p_starttime.tv_sec) * 1000 + info.kp_proc.p_starttime.tv_usec / 1000;
#elif defined(Q_OS_LINUX)
    QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!stat.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray text = stat.readAll();
    // Field 22 (start time in clock ticks), counted after the ")" that ends
    // the command name (which may hold spaces).
    const QList<QByteArray> fields = text.mid(text.lastIndexOf(')') + 2).split(' ');
    return fields.size() > 19 ? fields[19].toLongLong() : 0;
#else
    return 0;
#endif
}

// This machine: its unique id where the system has one (two workstations
// cloned from one image share a host name), else the host name.
QString machineId()
{
    static const QString id = [] {
        const QByteArray unique = QSysInfo::machineUniqueId();
        return unique.isEmpty() ? QSysInfo::machineHostName() : QString::fromLatin1(unique);
    }();
    return id;
}

// Whether a lock note was written on this machine.
bool writtenHere(const QVariantMap &note)
{
    if (note.contains("machine"))
        return note.value("machine").toString() == machineId();
    return note.value("host").toString() == QSysInfo::machineHostName();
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
    if (writtenHere(note)) {
        const qint64 pid = note.value("pid").toLongLong();
        if (!processAlive(pid))
            return {};
        // The pid is running, but a different process (reused after a crash).
        const qint64 started = note.value("started").toLongLong(), now = processStarted(pid);
        if (started > 0 && now > 0 && std::abs(now - started) > 2000)
            return {};
    }
    return note;
}

bool ProjectLock::mine(const QVariantMap &note) const
{
    return writtenHere(note) && note.value("pid").toLongLong() == QCoreApplication::applicationPid();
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
    const QString lockFile = lockFileFor(m_path);
    const QJsonObject note{{"user", userName()}, {"host", QSysInfo::machineHostName()}, {"machine", machineId()},
                           {"pid", QCoreApplication::applicationPid()},
                           {"started", processStarted(QCoreApplication::applicationPid())},
                           {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                           {"app", QCoreApplication::applicationName()}};
    const QByteArray bytes = QJsonDocument(note).toJson(QJsonDocument::Indented);
    auto heldBySomeoneElse = [&] {
        const QVariantMap other = holder(m_path);
        if (other.isEmpty() || mine(other))
            return false;
        m_lockedBy = other.value("user").toString();
        emit message(tr("%1 has %2 open, so it opened read-only.").arg(m_lockedBy, QFileInfo(m_path).completeBaseName()));
        return true;
    };
    // No lock yet: created exclusively, so of two editors opening at the same
    // moment only one gets it (the other sees it and opens read-only).
    QFile fresh(lockFile);
    if (fresh.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        m_held = fresh.write(bytes) == bytes.size() && fresh.flush();
        fresh.close();
        if (!m_held)
            QFile::remove(lockFile);
        return m_held;
    }
    // One is there: replaced only when it's mine or stale.
    if (heldBySomeoneElse())
        return false;
    QSaveFile file(lockFile);
    if (!file.open(QIODevice::WriteOnly)) {
        emit message(tr("Couldn't lock %1: %2").arg(QFileInfo(m_path).completeBaseName(), file.errorString()));
        return false;
    }
    file.write(bytes);
    m_held = file.commit();
    // Two editors replacing the same stale lock: whoever's note is there now
    // has it.
    if (m_held && heldBySomeoneElse())
        m_held = false;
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
    // The lock note read again only when the lock file itself changed (the
    // folder watch fires for every render or export written beside the
    // project; each re-read is a network round trip).
    const QFileInfo lockInfo(lockFileFor(m_path));
    const QString lockStamp = lockInfo.exists() ? QStringLiteral("%1|%2").arg(lockInfo.lastModified().toMSecsSinceEpoch()).arg(lockInfo.size())
                                                : QString();
    const bool lockMoved = lockStamp != m_lockStamp;
    m_lockStamp = lockStamp;
    if (enabled() && lockMoved) {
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
    m_lockStamp = QStringLiteral("?"); // the first look reads the note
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

#include "gpuguard.h"
#include "apppaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QWaitCondition>

#include <atomic>
#include <deque>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace gpuguard {

namespace {

QMutex &lock()
{
    static QMutex mutex;
    return mutex;
}

QString &stateFileOverride()
{
    static QString path;
    return path;
}

// What this process knows of each step: whether it marked the step in the
// state file (only the first begin does) and whether that mark is cleared.
struct StepState {
    bool begun = false;
    bool marked = false;
    bool blocked = false;
    QString why;
};

QHash<QString, StepState> &steps()
{
    static QHash<QString, StepState> map;
    return map;
}

qint64 currentPid()
{
    return QCoreApplication::applicationPid();
}

bool processAlive(qint64 pid)
{
    if (pid <= 0)
        return false;
#if defined(Q_OS_WIN)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!process)
        return GetLastError() == ERROR_ACCESS_DENIED; // someone else's, but alive
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
#else
    return ::kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
}

// A crash in the export device costs one CPU export, so one is enough to
// stop trying; the interface retries once, so a start the user cut short
// isn't mistaken for a driver crash. That holds for every backend the
// interface is drawn with ("ui", "ui-vulkan"), since closing a window that
// is still starting looks the same whichever one is in use.
int crashesToBlock(const QString &step)
{
    // Hardware decoding gets a second try too: the guard is open from the
    // first device to the first frame, and A1Edit can be killed in that
    // window for reasons that have nothing to do with the decoder.
    return step.startsWith(QLatin1String("ui")) || step == QLatin1String("decode") ? 2 : 1;
}

QJsonObject readState()
{
    QFile file(stateFile());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void writeState(const QJsonObject &state)
{
    const QString path = stateFile();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

QString &driverSignature()
{
    static QString signature;
    return signature;
}

std::atomic<int> g_busy{0};

// Whether `entry` blocks its step for this version of A1Edit and these
// drivers. A block from before signatures were stored (no "driver") holds
// for the version, as it always did.
bool entryBlocks(const QJsonObject &entry, QString *why)
{
    const QString reason = entry.value("blocked").toString();
    if (reason.isEmpty() || entry.value("version").toString() != QCoreApplication::applicationVersion())
        return false;
    const QString driver = entry.value("driver").toString();
    if (!driver.isEmpty() && !driverSignature().isEmpty() && driver != driverSignature())
        return false;
    if (why)
        *why = reason;
    return true;
}

}

bool isProcessAlive(qint64 pid)
{
    return processAlive(pid);
}

Mode mode()
{
    const QString value = qEnvironmentVariable("A1EDIT_GPU").trimmed().toLower();
    if (value == QLatin1String("off") || value == QLatin1String("0") || value == QLatin1String("cpu"))
        return Mode::Off;
    if (value == QLatin1String("on") || value == QLatin1String("1") || value == QLatin1String("force"))
        return Mode::On;
    return Mode::Auto;
}

bool isSoftwareDevice(const QString &deviceName, bool cpuType)
{
    static const QRegularExpression software(
        QStringLiteral("llvmpipe|softpipe|lavapipe|swrast|swiftshader|basic render driver|microsoft basic|\\bwarp\\b|software rasterizer"),
        QRegularExpression::CaseInsensitiveOption);
    return cpuType || software.match(deviceName).hasMatch();
}

bool isVirtualDevice(const QString &deviceName)
{
    static const QRegularExpression virtualGpu(
        QStringLiteral("svga3d|vmware|virtualbox|vboxsvga|vboxvga|virgl|venus|parallels|paravirtual|hyper-v|qxl|bochs"),
        QRegularExpression::CaseInsensitiveOption);
    return virtualGpu.match(deviceName).hasMatch();
}

bool isUnfitDevice(const QString &deviceName, bool cpuType)
{
    return isSoftwareDevice(deviceName, cpuType) || isVirtualDevice(deviceName);
}

void setDriverSignature(const QString &signature)
{
    QMutexLocker locker(&lock());
    driverSignature() = signature;
}

void clearBlocks()
{
    QMutexLocker locker(&lock());
    QJsonObject state = readState();
    for (auto it = state.begin(); it != state.end(); ++it) {
        QJsonObject entry = it.value().toObject();
        entry.remove("blocked");
        entry.remove("version");
        entry.remove("driver");
        entry.remove("crashes");
        entry.remove("timeouts");
        *it = entry;
    }
    writeState(state);
    for (StepState &known : steps())
        known.blocked = false;
}

QStringList blockedSteps()
{
    if (mode() == Mode::On)
        return {};
    QMutexLocker locker(&lock());
    QStringList list;
    const QJsonObject state = readState();
    for (auto it = state.begin(); it != state.end(); ++it) {
        QString why;
        if (entryBlocks(it.value().toObject(), &why))
            list << it.key() + QStringLiteral(": ") + why;
    }
    return list;
}

qint64 hangLimitMs(int threads)
{
    // Shader compiles on a first start can hold the GUI thread for seconds
    // (14.5 s once on NVIDIA, before the pipeline cache); a 2-core machine
    // with a hard disk takes several times that for the same work.
    return threads > 0 && threads <= 2 ? 90'000 : threads > 0 && threads <= 4 ? 60'000 : 25'000;
}

bool hangIsGpu(const HangFacts &facts)
{
    // With no pipeline cache yet, the monitor's first real frame compiles
    // every shader inside one frame: 10 s on a fast machine by itself, far
    // more on a loaded or slow one. That is work, not a stuck driver.
    const qint64 limit = hangLimitMs(facts.threads) * (facts.compiling && facts.firstFrameShown ? 4 : 1);
    if (facts.silentMs < limit)
        return false;
    // A frame begun and still not on screen: the render thread is stuck in
    // the driver, with the GUI thread waiting on it.
    if (facts.frameOutstandingMs >= limit / 2)
        return true;
    // Before any frame there is no render thread to ask (the device itself
    // may be what hangs); only a project being opened excuses the silence.
    if (!facts.firstFrameShown)
        return !facts.loading;
    return false;
}

Busy::Busy()
{
    ++g_busy;
}

Busy::~Busy()
{
    --g_busy;
}

bool Busy::any()
{
    return g_busy.load() > 0;
}

QString stateFile()
{
    {
        const QString &path = stateFileOverride();
        if (!path.isEmpty())
            return path;
    }
    QString name = QCoreApplication::applicationName();
    if (name.isEmpty())
        name = QStringLiteral("a1edit");
    return apppaths::writable(QStandardPaths::GenericStateLocation) + "/a1edit/gpu-" + name + ".json";
}

void setStateFile(const QString &path)
{
    QMutexLocker locker(&lock());
    stateFileOverride() = path;
    steps().clear();
}

bool begin(const QString &step, QString *why)
{
    QMutexLocker locker(&lock());
    StepState &known = steps()[step];
    if (!known.begun) {
        known.begun = true;
        QJsonObject state = readState();
        QJsonObject entry = state.value(step).toObject();
        const qint64 pending = entry.value("pending").toInteger();
        if (pending > 0 && pending != currentPid() && !processAlive(pending)) {
            // The last process to try this step died in it.
            const int crashes = entry.value("crashes").toInt() + 1;
            entry["crashes"] = crashes;
            qWarning("A1Edit stopped unexpectedly the last time it started the GPU (%s); crash %d", qPrintable(step), crashes);
            if (crashes >= crashesToBlock(step)) {
                entry["blocked"] = QStringLiteral("A1Edit stopped unexpectedly while starting the GPU");
                entry["version"] = QCoreApplication::applicationVersion();
                entry["driver"] = driverSignature();
            }
        }
        if (entryBlocks(entry, &known.why) && mode() != Mode::On) {
            known.blocked = true;
            entry.remove("pending");
        } else {
            entry["pending"] = currentPid();
            known.marked = true;
        }
        state[step] = entry;
        writeState(state);
    }
    if (known.blocked && mode() != Mode::On) {
        if (why)
            *why = known.why;
        return false;
    }
    return true;
}

void end(const QString &step)
{
    QMutexLocker locker(&lock());
    StepState &known = steps()[step];
    if (!known.marked)
        return;
    known.marked = false;
    QJsonObject state = readState();
    QJsonObject entry = state.value(step).toObject();
    entry.remove("pending");
    entry.remove("crashes");
    state[step] = entry;
    writeState(state);
}

void block(const QString &step, const QString &why)
{
    QMutexLocker locker(&lock());
    StepState &known = steps()[step];
    known.begun = true;
    known.blocked = true;
    known.why = why;
    QJsonObject state = readState();
    QJsonObject entry = state.value(step).toObject();
    entry["blocked"] = why;
    entry["version"] = QCoreApplication::applicationVersion();
    entry["driver"] = driverSignature();
    state[step] = entry;
    writeState(state);
    qWarning("GPU %s turned off for this version of A1Edit: %s", qPrintable(step), qPrintable(why));
}

bool strike(const QString &step, const QString &why, int limit)
{
    int strikes = 0;
    {
        QMutexLocker locker(&lock());
        QJsonObject state = readState();
        QJsonObject entry = state.value(step).toObject();
        strikes = entry.value("timeouts").toInt() + 1;
        entry["timeouts"] = strikes;
        state[step] = entry;
        writeState(state);
    }
    if (strikes < limit) {
        qWarning("GPU %s: %s (%d of %d before it is turned off)", qPrintable(step), qPrintable(why), strikes, limit);
        return false;
    }
    block(step, why);
    return true;
}

void clearStrikes(const QString &step)
{
    QMutexLocker locker(&lock());
    QJsonObject state = readState();
    QJsonObject entry = state.value(step).toObject();
    if (!entry.contains("timeouts"))
        return;
    entry.remove("timeouts");
    state[step] = entry;
    writeState(state);
}

bool blocked(const QString &step, QString *why)
{
    if (mode() == Mode::On)
        return false;
    QMutexLocker locker(&lock());
    const StepState known = steps().value(step);
    if (known.begun) {
        if (known.blocked && why)
            *why = known.why;
        return known.blocked;
    }
    return entryBlocks(readState().value(step).toObject(), why);
}

struct Worker::State {
    QMutex mutex;
    QWaitCondition wake; // a task or quit
    QWaitCondition done; // a task finished
    std::deque<std::pair<quint64, std::function<void()>>> tasks;
    quint64 posted = 0;
    quint64 finished = 0;
    bool quit = false;
};

Worker::Worker(const QString &name)
    : m_state(std::make_shared<State>())
{
    // The thread holds the state too, so an abandoned worker still has
    // somewhere to run (and finish) its tasks after this object is gone.
    std::shared_ptr<State> state = m_state;
    m_thread = QThread::create([state] {
        for (;;) {
            std::function<void()> task;
            quint64 id = 0;
            {
                QMutexLocker locker(&state->mutex);
                while (state->tasks.empty() && !state->quit)
                    state->wake.wait(&state->mutex);
                if (state->tasks.empty())
                    return;
                id = state->tasks.front().first;
                task = std::move(state->tasks.front().second);
                state->tasks.pop_front();
            }
            task();
            // What the task captured goes on this thread, before anyone
            // hears it is done (GPU objects belong to the thread that made
            // them).
            task = nullptr;
            QMutexLocker locker(&state->mutex);
            state->finished = id;
            state->done.wakeAll();
        }
    });
    m_thread->setObjectName(name);
    m_thread->start();
}

Worker::~Worker()
{
    {
        QMutexLocker locker(&m_state->mutex);
        m_state->quit = true;
        m_state->wake.wakeAll();
    }
    // A worker that finishes its queue in time is joined; one that doesn't
    // (abandoned, or stuck in its cleanup) keeps its thread object, which
    // can't be destroyed while the thread runs.
    if (!m_abandoned && m_thread->wait(10'000))
        delete m_thread;
}

void Worker::post(std::function<void()> task)
{
    QMutexLocker locker(&m_state->mutex);
    m_state->tasks.emplace_back(++m_state->posted, std::move(task));
    m_state->wake.wakeOne();
}

bool Worker::call(std::function<void()> task, int timeoutMs, const std::function<bool()> &keepWaiting)
{
    if (m_abandoned)
        return false;
    return wait(submit(std::move(task)), timeoutMs, keepWaiting);
}

quint64 Worker::submit(std::function<void()> task)
{
    QMutexLocker locker(&m_state->mutex);
    const quint64 id = ++m_state->posted;
    m_state->tasks.emplace_back(id, std::move(task));
    m_state->wake.wakeOne();
    return id;
}

bool Worker::wait(quint64 id, int timeoutMs, const std::function<bool()> &keepWaiting)
{
    if (m_abandoned)
        return false;
    QElapsedTimer clock;
    clock.start();
    QMutexLocker locker(&m_state->mutex);
    while (m_state->finished < id) {
        const qint64 left = timeoutMs - clock.elapsed();
        if (left <= 0)
            break;
        m_state->done.wait(&m_state->mutex, QDeadlineTimer(qMin<qint64>(left, 100)));
        if (m_state->finished >= id)
            break;
        if (keepWaiting) {
            locker.unlock();
            const bool keep = keepWaiting();
            locker.relock();
            if (!keep)
                break;
        }
    }
    if (m_state->finished >= id)
        return true;
    m_abandoned = true;
    return false;
}

}

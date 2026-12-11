#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class QThread;

// Keeps a missing, slow or broken GPU from stalling or crashing A1Edit.
//
// A1EDIT_GPU picks the policy: "off" renders everything on the CPU (exports
// through the CPU compositor, the interface through Qt Quick's software
// renderer); "on" uses any GPU, software rasterizers too, and ignores the
// crash guard below; anything else is "auto": real GPUs only, so machines
// with nothing better than WARP or llvmpipe export through the CPU path,
// which is as fast there and has no shaders to compile.
//
// The crash guard remembers GPU steps that took the process down, as GPU
// drivers in virtual machines do (Apple's paravirtual Metal crashes creating
// a command queue). begin() marks a step as under way in a small state file;
// end() clears the mark. A mark left by a process that is gone means that
// process died in the step; after `crashesToBlock` such deaths in a row the
// step is blocked, until A1Edit's version changes.
namespace gpuguard {

enum class Mode { Auto, Off, On };
Mode mode();

// Whether process `pid` is still running (someone else's counts).
bool isProcessAlive(qint64 pid);

// Whether a QRhi device named `deviceName` is a software rasterizer:
// Microsoft's WARP ("Basic Render Driver"), Mesa's llvmpipe, softpipe and
// lavapipe, or SwiftShader. `cpuType` is QRhiDriverInfo's CpuDevice.
bool isSoftwareDevice(const QString &deviceName, bool cpuType);

// Whether `deviceName` is a virtual machine's GPU: VMware SVGA3D,
// VirtualBox, virgl and Venus, Parallels, Apple's paravirtual device,
// Hyper-V. They pass as real GPUs, compile the big effect shaders slowly
// and crash often.
bool isVirtualDevice(const QString &deviceName);
// A device auto mode keeps off: a software rasterizer or a virtual GPU.
// A1EDIT_GPU=on uses them anyway (callers check mode()).
bool isUnfitDevice(const QString &deviceName, bool cpuType);

// What the machine's GPUs and drivers are (gpuinfo::signature()), told
// once at startup. A block is stored with it and stops counting when it
// changes: a driver update or another card gets a fresh try. Empty (the
// default) keeps blocks until A1Edit's version changes, as before.
void setDriverSignature(const QString &signature);
// Forgets every block and crash count ("Try the GPU again").
void clearBlocks();
// The steps blocked right now, with their reasons, for the log and the report.
QStringList blockedSteps();

// The startup watchdog's judgement. A GUI thread that stops answering is
// only the GPU's doing when the GPU had work in hand: a frame begun and not
// finished, or (before the first frame) nothing else going on. A slow
// machine opening a project freezes the same way and must not lose its GPU
// for it.
struct HangFacts {
    qint64 silentMs = 0;         // since the GUI thread's last beat
    bool firstFrameShown = false;
    qint64 frameOutstandingMs = -1; // a frame under way for this long; -1 none
    bool loading = false;        // a project is opening (Busy below)
    int threads = 0;             // the machine's CPU threads
    bool compiling = false;      // a first start: the monitor's shaders are compiling
};
// How long a freeze has to last before it counts: longer on 2-4 threads.
qint64 hangLimitMs(int threads);
bool hangIsGpu(const HangFacts &facts);
// Marks the GUI thread as busy with work of its own (opening a project,
// restoring a recovery file) for as long as one lives.
class Busy {
public:
    Busy();
    ~Busy();
    Busy(const Busy &) = delete;
    Busy &operator=(const Busy &) = delete;
    static bool any();
};

// Steps: "export" (an offscreen device and its first frame) and "ui"
// (Qt Quick's device and the window's first frame).
//
// Marks `step` as under way for this process; false (with the reason) when
// it is blocked and must not be tried. Only the first begin of a step in a
// process touches the state file; later ones answer from memory.
bool begin(const QString &step, QString *why = nullptr);
// The step finished, well or with a clean failure: no crash to remember.
void end(const QString &step);
// Blocks `step` for this version, e.g. after its device hung.
void block(const QString &step, const QString &why);
bool blocked(const QString &step, QString *why = nullptr);
// A failure that may be the machine's and not the GPU's (a frame that timed
// out while the laptop slept, a cold shader compile, antivirus): counted,
// and `step` is blocked at the `limit`th in a row. True when it blocked.
bool strike(const QString &step, const QString &why, int limit);
// `step` worked: its strikes are forgotten.
void clearStrikes(const QString &step);

// The state file (in the state folder, named after the application, so the
// test binary keeps its own). Tests point it elsewhere.
QString stateFile();
void setStateFile(const QString &path);

// A thread that runs tasks for a caller that will only wait so long: GPU
// work goes here so a driver that never returns costs a timeout instead of
// the export (or the whole application). Tasks run one at a time, in order.
// Once a wait gives up the worker is abandoned: it is never waited for
// again, and its thread is left to finish (or not) on its own.
class Worker {
public:
    explicit Worker(const QString &name = QStringLiteral("gpu worker"));
    ~Worker();

    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    // Runs `task` on the worker and waits up to `timeoutMs` for it, asking
    // `keepWaiting` (when given) every 100 ms; false when the wait ended
    // before the task did. `task` must only use what it owns: after a
    // timeout it may still run, long after the caller has moved on.
    bool call(std::function<void()> task, int timeoutMs, const std::function<bool()> &keepWaiting = {});
    // call() in two halves, so the caller can work while the task runs:
    // submit() queues it and returns its ticket; wait() waits as call()
    // does (a wait that ends early abandons the worker, as call() does).
    quint64 submit(std::function<void()> task);
    bool wait(quint64 ticket, int timeoutMs, const std::function<bool()> &keepWaiting = {});
    // Queues `task` after the others without waiting; used for cleanup that
    // must happen on the worker's thread.
    void post(std::function<void()> task);
    bool abandoned() const { return m_abandoned; }

private:
    struct State;
    std::shared_ptr<State> m_state;
    QThread *m_thread = nullptr;
    bool m_abandoned = false;
};

}

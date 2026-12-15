#pragma once
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
class QThread;
namespace gpuguard {
enum class Mode { Auto, Off, On };
Mode mode();
bool isProcessAlive(qint64 pid);
bool isSoftwareDevice(const QString &deviceName, bool cpuType);
bool isVirtualDevice(const QString &deviceName);
bool isUnfitDevice(const QString &deviceName, bool cpuType);
void setDriverSignature(const QString &signature);
void clearBlocks();
QStringList blockedSteps();
struct HangFacts {
    qint64 silentMs = 0;
    bool firstFrameShown = false;
    qint64 frameOutstandingMs = -1;
    bool loading = false;
    int threads = 0;
    bool compiling = false;
};
qint64 hangLimitMs(int threads);
bool hangIsGpu(const HangFacts &facts);
class Busy {
public:
    Busy(); ~Busy(); Busy(const Busy &) = delete; Busy &operator=(const Busy &) = delete;
    static bool any();
};
bool begin(const QString &step, QString *why = nullptr);
void end(const QString &step);
void block(const QString &step, const QString &why);
bool blocked(const QString &step, QString *why = nullptr);
bool strike(const QString &step, const QString &why, int limit);
void clearStrikes(const QString &step);
QString stateFile();
void setStateFile(const QString &path);
class Worker {
public:
    explicit Worker(const QString &name = QStringLiteral("gpu worker")); ~Worker();
    Worker(const Worker &) = delete; Worker &operator=(const Worker &) = delete;
    bool call(std::function<void()> task, int timeoutMs, const std::function<bool()> &keepWaiting = {});
    quint64 submit(std::function<void()> task);
    bool wait(quint64 ticket, int timeoutMs, const std::function<bool()> &keepWaiting = {});
    void post(std::function<void()> task);
    bool abandoned() const { return m_abandoned; }
private:
    struct State;
    std::shared_ptr<State> m_state;
    QThread *m_thread = nullptr;
    bool m_abandoned = false;
};
}

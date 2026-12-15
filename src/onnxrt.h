#pragma once
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
namespace onnx {
enum class Provider { Cpu, Cuda };
struct Tensor {
    std::vector<int64_t> shape;
    std::vector<float> data;
    int64_t count() const;
};
bool available(QString *why = nullptr);
void reset();
QString version();
QString libraryPath();
QStringList candidates();
QStringList libraryNames();
bool gpuAvailable(QString *why = nullptr);
QString gpuProblem();
void clearGpuProblem();
void setGpuProblemListener(std::function<void()> listener);
class Session {
public:
    ~Session();
    static std::shared_ptr<Session> open(const QString &path, int threads, bool arena = true, QString *error = nullptr, Provider provider = Provider::Cpu);
    bool run(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
             std::vector<Tensor> *results, QString *error = nullptr) const;
    QString path() const { return m_path; }
    Provider provider() const { return m_cuda && !m_fellBack.load() ? Provider::Cuda : Provider::Cpu; }
private:
    Session() = default;
    bool runHere(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
                 std::vector<Tensor> *results, QString *error) const;
    void *m_session = nullptr;
    const void *m_api = nullptr;
    QString m_path;
    int m_threads = 0;
    bool m_arena = true;
    bool m_cuda = false;
    mutable std::mutex m_fallbackMutex; mutable std::shared_ptr<Session> m_fallback; mutable std::atomic<bool> m_fellBack{false};
};
}

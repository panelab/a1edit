#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

// ONNX Runtime, loaded when first needed from a library found at run time
// (nothing links against it, so the app builds and runs without it): the
// copy AI Models downloads (aimodels.h), one beside the application, the
// file or folder $A1EDIT_ONNXRUNTIME names, or the system's. Its C API
// only, at version 16 (ONNX Runtime 1.16 and later).
//
// With AI Models' GPU pack (aimodels::gpuFolder(): ONNX Runtime's CUDA build
// and the CUDA and cuDNN libraries it needs) a session can run on an NVIDIA
// GPU. That build is a second library, loaded beside the processor one.
// Anything that goes wrong on the GPU (a library missing, the provider or
// the session failing, the GPU out of memory) falls back to the processor
// and is kept as gpuProblem().
namespace onnx {

enum class Provider { Cpu, Cuda };

struct Tensor {
    std::vector<int64_t> shape;
    std::vector<float> data;
    int64_t count() const;
};

// Loads the library on first use; false (and why) when there is none or
// it is too old. After a runtime is installed, reset() lets it look again.
bool available(QString *why = nullptr);
void reset();
QString version();     // "1.22.0", or empty
QString libraryPath(); // the library in use, or empty
// Where to look, in order (the file names for this system included).
QStringList candidates();
// The library's file name on this system ("libonnxruntime.so.1", ...).
QStringList libraryNames();

// The GPU build and its CUDA libraries, loaded once (reset() lets it try
// again): false and why when they can't be.
bool gpuAvailable(QString *why = nullptr);
// Why the GPU last wasn't used, empty while it works. clearGpuProblem()
// forgets it (the setting changed, the pack came or went).
QString gpuProblem();
void clearGpuProblem();
// Called (on any thread) when a GPU problem is noted.
void setGpuProblemListener(std::function<void()> listener);

// A loaded model. run() may be called from several threads at once.
class Session {
public:
    ~Session();
    // `threads` for the work inside one run (0: ONNX Runtime's choice).
    // `arena` keeps memory between runs (faster), holding the peak.
    // Provider::Cuda gives a processor session when the GPU can't be used.
    static std::shared_ptr<Session> open(const QString &path, int threads, bool arena = true, QString *error = nullptr,
                                         Provider provider = Provider::Cpu);
    // Runs with the named float inputs and returns the named outputs. A
    // GPU session whose run fails on the GPU runs it again, and every
    // later one, on the processor.
    bool run(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
             std::vector<Tensor> *results, QString *error = nullptr) const;
    QString path() const { return m_path; }
    // Where its runs go now.
    Provider provider() const { return m_cuda && !m_fellBack.load() ? Provider::Cuda : Provider::Cpu; }

private:
    Session() = default;
    bool runHere(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
                 std::vector<Tensor> *results, QString *error) const;
    void *m_session = nullptr;
    const void *m_api = nullptr; // the runtime's OrtApi (its library is never unloaded)
    QString m_path;
    int m_threads = 0;
    bool m_arena = true;
    bool m_cuda = false;
    // A GPU session's processor stand-in, once a run failed on the GPU.
    mutable std::mutex m_fallbackMutex;
    mutable std::shared_ptr<Session> m_fallback;
    mutable std::atomic<bool> m_fellBack{false};
};

}

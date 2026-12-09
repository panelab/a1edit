#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <vector>

// ONNX Runtime, loaded when first needed from a library found at run time
// (nothing links against it, so the app builds and runs without it): the
// copy AI Models downloads (aimodels.h), one beside the application, the
// file or folder $A1EDIT_ONNXRUNTIME names, or the system's. Its C API
// only, at version 16 (ONNX Runtime 1.16 and later), on the CPU.
namespace onnx {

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

// A loaded model. run() may be called from several threads at once.
class Session {
public:
    ~Session();
    // `threads` for the work inside one run (0: ONNX Runtime's choice).
    // `arena` keeps memory between runs (faster), holding the peak.
    static std::shared_ptr<Session> open(const QString &path, int threads, bool arena = true, QString *error = nullptr);
    // Runs with the named float inputs and returns the named outputs.
    bool run(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
             std::vector<Tensor> *results, QString *error = nullptr) const;
    QString path() const { return m_path; }

private:
    Session() = default;
    void *m_session = nullptr;
    const void *m_api = nullptr; // the runtime's OrtApi (its library is never unloaded)
    QString m_path;
};

}

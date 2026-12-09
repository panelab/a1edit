#include "onnxrt.h"

#include "aimodels.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QMutex>

#include "third_party/onnxruntime_c_api.h"

#include <numeric>

namespace onnx {

namespace {

// The C API version asked for: what 1.16 has. Newer runtimes keep it (the
// table only grows), older ones answer null and are passed over.
constexpr uint32_t kApiVersion = 16;

struct Runtime {
    QMutex mutex;
    bool tried = false;
    QLibrary *library = nullptr;
    const OrtApi *api = nullptr;
    OrtEnv *env = nullptr;
    QString path, version, problem;
};
Runtime &runtime()
{
    static Runtime r;
    return r;
}

QString message(const OrtApi *api, OrtStatus *status)
{
    if (!status)
        return {};
    const QString text = QString::fromUtf8(api->GetErrorMessage(status));
    api->ReleaseStatus(status);
    return text;
}

// Tries one library; fills the runtime when it answers at our version.
bool tryLoad(Runtime &r, const QString &file)
{
    auto *library = new QLibrary(file);
    if (!library->load()) {
        delete library;
        return false;
    }
    using GetBase = const OrtApiBase *(ORT_API_CALL *)();
    const auto getBase = reinterpret_cast<GetBase>(library->resolve("OrtGetApiBase"));
    const OrtApiBase *base = getBase ? getBase() : nullptr;
    const OrtApi *api = base ? base->GetApi(kApiVersion) : nullptr;
    if (!api) {
        r.problem = QCoreApplication::translate("AiModels", "%1 is too old (ONNX Runtime 1.16 or later is needed).").arg(file);
        library->unload();
        delete library;
        return false;
    }
    OrtEnv *env = nullptr;
    if (OrtStatus *status = api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "a1edit", &env)) {
        r.problem = message(api, status);
        // Left loaded: a half-made environment may still point into it.
        return false;
    }
    r.library = library;
    r.api = api;
    r.env = env;
    r.path = library->fileName();
    r.version = QString::fromUtf8(base->GetVersionString());
    r.problem.clear();
    return true;
}

bool load(Runtime &r)
{
    if (r.api)
        return true;
    if (r.tried)
        return false;
    r.tried = true;
    for (const QString &candidate : candidates()) {
        const bool path = candidate.contains('/') || candidate.contains('\\');
        if (path && !QFileInfo::exists(candidate))
            continue;
        if (tryLoad(r, candidate))
            return true;
    }
    if (r.problem.isEmpty())
        r.problem = QCoreApplication::translate("AiModels", "ONNX Runtime isn't installed (AI Models in Preferences downloads it).");
    return false;
}

const OrtApi *api()
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    return load(r) ? r.api : nullptr;
}

}

int64_t Tensor::count() const
{
    return std::accumulate(shape.begin(), shape.end(), int64_t(1), std::multiplies<int64_t>());
}

QStringList libraryNames()
{
#if defined(Q_OS_WIN)
    return {"onnxruntime.dll"};
#elif defined(Q_OS_MACOS)
    return {"libonnxruntime.dylib"};
#else
    return {"libonnxruntime.so.1", "libonnxruntime.so"};
#endif
}

QStringList candidates()
{
    QStringList list;
    auto folder = [&](const QString &dir) {
        if (dir.isEmpty())
            return;
        for (const QString &name : libraryNames())
            list << QDir(dir).filePath(name);
    };
    const QString env = qEnvironmentVariable("A1EDIT_ONNXRUNTIME");
    if (!env.isEmpty()) {
        if (QFileInfo(env).isDir())
            folder(env), folder(env + "/lib");
        else
            list << env;
    }
    folder(aimodels::runtimeFolder());
    if (QCoreApplication::instance()) {
        const QString app = QCoreApplication::applicationDirPath();
        folder(app);
        folder(app + "/../lib");
        folder(app + "/../Frameworks");
    }
    // The system's, by name. Not on Windows: System32's onnxruntime.dll is
    // Windows ML's own, often too old, and found first anyway.
#if !defined(Q_OS_WIN)
    list << libraryNames();
#endif
    list.removeDuplicates();
    return list;
}

bool available(QString *why)
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    const bool ok = load(r);
    if (!ok && why)
        *why = r.problem;
    return ok;
}

void reset()
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    if (!r.api)
        r.tried = false;
}

QString version()
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    return r.version;
}

QString libraryPath()
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    return r.path;
}

// Through its own pointer to the API: a session let go at exit may outlive
// the runtime's bookkeeping (function statics go in reverse order).
Session::~Session()
{
    if (m_session && m_api)
        static_cast<const OrtApi *>(m_api)->ReleaseSession(static_cast<OrtSession *>(m_session));
}

std::shared_ptr<Session> Session::open(const QString &path, int threads, bool arena, QString *error)
{
    QString why;
    const OrtApi *a = api();
    if (!a) {
        available(&why);
        if (error)
            *error = why;
        return {};
    }
    OrtEnv *env = nullptr;
    {
        QMutexLocker lock(&runtime().mutex);
        env = runtime().env;
    }
    OrtSessionOptions *options = nullptr;
    auto fail = [&](OrtStatus *status) {
        const QString text = message(a, status);
        if (error)
            *error = text;
        if (options)
            a->ReleaseSessionOptions(options);
        return std::shared_ptr<Session>();
    };
    if (OrtStatus *s = a->CreateSessionOptions(&options))
        return fail(s);
    if (threads > 0)
        if (OrtStatus *s = a->SetIntraOpNumThreads(options, threads))
            return fail(s);
    if (OrtStatus *s = a->SetInterOpNumThreads(options, 1))
        return fail(s);
    if (OrtStatus *s = a->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_ALL))
        return fail(s);
    // No arena for a large model: it keeps a run's peak (12 GB for
    // BiRefNet at 1024, against 6.8 GB without) as long as the session lives.
    if (!arena)
        if (OrtStatus *s = a->DisableCpuMemArena(options))
            return fail(s);
    OrtSession *session = nullptr;
#if defined(_WIN32)
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
#else
    const QByteArray file = QFile::encodeName(path);
#endif
    if (OrtStatus *s = a->CreateSession(env, file.data(), options, &session))
        return fail(s);
    a->ReleaseSessionOptions(options);
    std::shared_ptr<Session> out(new Session);
    out->m_session = session;
    out->m_api = a;
    out->m_path = path;
    return out;
}

bool Session::run(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
                  std::vector<Tensor> *results, QString *error) const
{
    const OrtApi *a = static_cast<const OrtApi *>(m_api);
    if (!a || !m_session)
        return false;
    OrtMemoryInfo *memory = nullptr;
    std::vector<OrtValue *> in(inputs.size(), nullptr), out(outputs.size(), nullptr);
    std::vector<const char *> inNames;
    QString problem;
    auto check = [&](OrtStatus *status) {
        if (status && problem.isEmpty())
            problem = message(a, status);
        else if (status)
            a->ReleaseStatus(status);
        return problem.isEmpty();
    };
    bool ok = check(a->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory));
    for (size_t i = 0; ok && i < inputs.size(); ++i) {
        const Tensor &t = *inputs[i].second;
        inNames.push_back(inputs[i].first);
        ok = check(a->CreateTensorWithDataAsOrtValue(memory, const_cast<float *>(t.data.data()), t.data.size() * sizeof(float),
                                                     t.shape.data(), t.shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in[i]));
    }
    if (ok)
        ok = check(a->Run(static_cast<OrtSession *>(m_session), nullptr, inNames.data(), in.data(), in.size(), outputs.data(),
                          outputs.size(), out.data()));
    if (ok && results) {
        results->assign(outputs.size(), Tensor{});
        for (size_t i = 0; ok && i < out.size(); ++i) {
            OrtTensorTypeAndShapeInfo *info = nullptr;
            ok = check(a->GetTensorTypeAndShape(out[i], &info));
            size_t dims = 0;
            ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
            if (ok)
                ok = check(a->GetDimensionsCount(info, &dims)) && check(a->GetTensorElementType(info, &type));
            Tensor &t = (*results)[i];
            t.shape.assign(dims, 0);
            if (ok)
                ok = check(a->GetDimensions(info, t.shape.data(), dims));
            if (info)
                a->ReleaseTensorTypeAndShapeInfo(info);
            if (ok && type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
                problem = QStringLiteral("output %1 isn't float").arg(QString::fromUtf8(outputs[i])), ok = false;
            void *data = nullptr;
            if (ok)
                ok = check(a->GetTensorMutableData(out[i], &data));
            if (ok) {
                const float *f = static_cast<const float *>(data);
                t.data.assign(f, f + t.count());
            }
        }
    }
    for (OrtValue *v : in)
        if (v)
            a->ReleaseValue(v);
    for (OrtValue *v : out)
        if (v)
            a->ReleaseValue(v);
    if (memory)
        a->ReleaseMemoryInfo(memory);
    if (!ok && error)
        *error = problem;
    return ok;
}

}

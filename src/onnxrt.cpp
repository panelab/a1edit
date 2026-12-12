#include "onnxrt.h"

#include "gpuinfo.h"

#include "aimodels.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QMutex>
#include <QStandardPaths>

#include "third_party/onnxruntime_c_api.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <numeric>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace onnx {

namespace {

// The C API version asked for: what 1.16 has. Newer runtimes keep it (the
// table only grows), older ones answer null and are passed over.
constexpr uint32_t kApiVersion = 16;

QString tr(const char *text) { return QCoreApplication::translate("AiModels", text); }

struct Runtime {
    QMutex mutex;
    bool tried = false;
    QLibrary *library = nullptr;
    const OrtApi *api = nullptr;
    OrtEnv *env = nullptr;
    QString path, version, problem;
};
// The processor build (or whatever the candidates find).
Runtime &runtime()
{
    static Runtime r;
    return r;
}
// The GPU pack's CUDA build.
Runtime &gpuRuntime()
{
    static Runtime r;
    return r;
}

// The CUDA and cuDNN libraries of the GPU pack, loaded once.
struct Cuda {
    QMutex mutex;
    bool tried = false, ok = false;
    QString problem;
};
Cuda &cuda()
{
    static Cuda c;
    return c;
}

struct GpuState {
    QMutex mutex;
    QString problem;
    std::function<void()> listener;
};
GpuState &gpuState()
{
    static GpuState g;
    return g;
}

void noteGpuProblem(const QString &why)
{
    std::function<void()> listener;
    {
        QMutexLocker lock(&gpuState().mutex);
        if (gpuState().problem == why)
            return;
        gpuState().problem = why;
        listener = gpuState().listener;
    }
    qWarning("AI models: the GPU isn't used, running on the processor: %s", qPrintable(why));
    if (listener)
        listener();
}

// The environments are let go before the process exits. Left to ONNX
// Runtime's own static (a unique_ptr<OrtEnv>), its teardown at exit locks a
// mutex another static destructor has already destroyed: 1.22's
// WebGpuContextFactory::Cleanup threw "mutex lock failed" out of a noexcept
// destructor, and every quit after the runtime had loaded ended in abort().
// Released when the application goes (a post routine) or, should a session
// outlive that, when the last session goes.
std::atomic<int> liveSessions{0};
std::atomic<bool> quitting{false};

void releaseEnvironments()
{
    for (Runtime *r : {&runtime(), &gpuRuntime()}) {
        QMutexLocker lock(&r->mutex);
        if (r->env && r->api) {
            r->api->ReleaseEnv(r->env);
            r->env = nullptr;
        }
    }
}

void releaseAtQuit()
{
    quitting = true;
    if (liveSessions.load() == 0)
        releaseEnvironments();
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
bool tryLoad(Runtime &r, const QString &file, QString *loadError = nullptr)
{
    auto *library = new QLibrary(file);
    if (!library->load()) {
        if (loadError)
            *loadError = library->errorString();
        delete library;
        return false;
    }
    using GetBase = const OrtApiBase *(ORT_API_CALL *)();
    const auto getBase = reinterpret_cast<GetBase>(library->resolve("OrtGetApiBase"));
    const OrtApiBase *base = getBase ? getBase() : nullptr;
    const OrtApi *api = base ? base->GetApi(kApiVersion) : nullptr;
    if (!api) {
        r.problem = tr("%1 is too old (ONNX Runtime 1.16 or later is needed).").arg(file);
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
    static const bool hooked = [] {
        qAddPostRoutine(releaseAtQuit);
        return true;
    }();
    Q_UNUSED(hooked);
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
        r.problem = tr("ONNX Runtime isn't installed (AI Models in Preferences downloads it).");
    return false;
}

QString gpuLibrary() { return QDir(aimodels::gpuFolder()).filePath(libraryNames().constFirst()); }

#if defined(Q_OS_WIN)
// From the pack's folder, with that folder searched for what it needs.
bool loadWindowsLibrary(const QString &file, QString *why)
{
    static bool added = false;
    if (!added) {
        AddDllDirectory(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(QFileInfo(file).absolutePath()).utf16()));
        added = true;
    }
    const HMODULE module = LoadLibraryExW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(file).utf16()), nullptr,
                                          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module && why)
        *why = tr("%1 didn't load (error %2)").arg(QFileInfo(file).fileName()).arg(GetLastError());
    return module != nullptr;
}
#endif

bool loadGpu(Runtime &r)
{
    if (r.api)
        return true;
    if (r.tried)
        return false;
    r.tried = true;
    const QString file = gpuLibrary();
    if (!aimodels::installed("gpu") || !QFileInfo::exists(file)) {
        r.problem = tr("the GPU pack isn't installed");
        return false;
    }
#if defined(Q_OS_WIN)
    QString loadWhy;
    if (!loadWindowsLibrary(file, &loadWhy)) {
        r.problem = loadWhy;
        return false;
    }
#endif
    QString why;
    if (!tryLoad(r, file, &why)) {
        if (!why.isEmpty())
            r.problem = why;
        else if (r.problem.isEmpty())
            r.problem = tr("ONNX Runtime's GPU build didn't load");
        return false;
    }
    return true;
}

const OrtApi *api()
{
    Runtime &r = runtime();
    QMutexLocker lock(&r.mutex);
    return load(r) ? r.api : nullptr;
}

const OrtApi *gpuApi()
{
    Runtime &r = gpuRuntime();
    QMutexLocker lock(&r.mutex);
    return loadGpu(r) ? r.api : nullptr;
}

// The libraries the CUDA provider needs, in the order they depend on each
// other (an unknown one last), by the start of their file names.
const QStringList &cudaOrder()
{
#if defined(Q_OS_WIN)
    static const QStringList order{"cudart64", "cublasLt64", "cublas64", "cufft64", "curand64", "nvrtc-builtins64", "nvrtc64",
                                   "cudnn_graph64", "cudnn_engines_precompiled64", "cudnn_engines_runtime_compiled64",
                                   "cudnn_heuristic64", "cudnn_ops64", "cudnn_cnn64", "cudnn_adv64", "cudnn64"};
#else
    static const QStringList order{"libcudart.so", "libcublasLt.so", "libcublas.so", "libcufft.so", "libcurand.so",
                                   "libnvrtc-builtins.so", "libnvrtc.so", "libcudnn_graph.so", "libcudnn_engines_precompiled.so",
                                   "libcudnn_engines_runtime_compiled.so", "libcudnn_heuristic.so", "libcudnn_ops.so",
                                   "libcudnn_cnn.so", "libcudnn_adv.so", "libcudnn.so"};
#endif
    return order;
}

// The ones without which the provider can't load.
const QStringList &cudaRequired()
{
#if defined(Q_OS_WIN)
    static const QStringList required{"cudart64", "cublasLt64", "cublas64", "cufft64", "curand64", "nvrtc64", "cudnn64"};
#else
    static const QStringList required{"libcudart.so", "libcublasLt.so", "libcublas.so", "libcufft.so", "libcurand.so",
                                      "libnvrtc.so", "libcudnn.so"};
#endif
    return required;
}

int orderOf(const QString &name)
{
    const QStringList &order = cudaOrder();
    for (int i = 0; i < order.size(); ++i)
        if (name.startsWith(order[i]))
            return i;
    return int(order.size());
}

// The driver, then every CUDA library of the pack by its full path and
// with its symbols global, so the provider (which names them, not where
// they are) finds them loaded: no LD_LIBRARY_PATH or PATH needed.
bool loadCuda(QString *why)
{
#if defined(Q_OS_WIN)
    if (!LoadLibraryW(L"nvcuda.dll")) {
        *why = tr("the NVIDIA driver (nvcuda.dll) isn't installed");
        return false;
    }
    const QStringList filter{"*.dll"};
#else
    {
        QLibrary driver(QStringLiteral("libcuda.so.1"));
        driver.setLoadHints(QLibrary::ExportExternalSymbolsHint);
        if (!driver.load()) {
            *why = tr("the NVIDIA driver (libcuda.so.1) didn't load: %1").arg(driver.errorString());
            return false;
        }
    }
    const QStringList filter{"*.so*"};
#endif
    const QDir dir(aimodels::gpuFolder());
    QStringList pending;
    for (const QString &name : dir.entryList(filter, QDir::Files))
        if (!name.contains("onnxruntime"))
            pending << name;
    for (const QString &need : cudaRequired())
        if (std::none_of(pending.cbegin(), pending.cend(), [&](const QString &n) { return n.startsWith(need); })) {
            *why = tr("%1 is missing from the GPU pack").arg(need);
            return false;
        }
    std::stable_sort(pending.begin(), pending.end(), [](const QString &a, const QString &b) { return orderOf(a) < orderOf(b); });
    // In that order; one that fails is tried again after the rest (an
    // order this list doesn't know).
    QString last;
    for (bool progress = true; progress && !pending.isEmpty();) {
        progress = false;
        for (auto it = pending.begin(); it != pending.end();) {
            const QString file = dir.filePath(*it);
#if defined(Q_OS_WIN)
            const bool ok = loadWindowsLibrary(file, &last);
#else
            QLibrary library(file);
            library.setLoadHints(QLibrary::ExportExternalSymbolsHint | QLibrary::ResolveAllSymbolsHint);
            const bool ok = library.load(); // never unloaded
            if (!ok)
                last = library.errorString();
#endif
            if (ok) {
                it = pending.erase(it);
                progress = true;
            } else {
                ++it;
            }
        }
    }
    if (!pending.isEmpty()) {
        *why = tr("%1 didn't load: %2").arg(pending.constFirst(), last);
        return false;
    }
    return true;
}

// The CUDA device to run models on, and its memory in MB: the NVIDIA card
// that draws the interface when it is one, so the models and the renderer
// share the card that is awake; otherwise the CUDA device with the most
// memory. CUDA numbers its devices fastest first, not in the adapter list's
// order, so they are matched by name through the driver. Device 0 and an
// unknown size when the driver doesn't say.
int cudaDevice(qint64 *memoryMb)
{
    *memoryMb = -1;
    using Init = int (*)(unsigned);
    using Count = int (*)(int *);
    using Get = int (*)(int *, int);
    using Name = int (*)(char *, int, int);
    using Total = int (*)(size_t *, int);
#if defined(Q_OS_WIN)
    QLibrary driver(QStringLiteral("nvcuda"));
#else
    QLibrary driver(QStringLiteral("libcuda.so.1"));
#endif
    const auto init = reinterpret_cast<Init>(driver.resolve("cuInit"));
    const auto count = reinterpret_cast<Count>(driver.resolve("cuDeviceGetCount"));
    const auto get = reinterpret_cast<Get>(driver.resolve("cuDeviceGet"));
    const auto name = reinterpret_cast<Name>(driver.resolve("cuDeviceGetName"));
    const auto total = reinterpret_cast<Total>(driver.resolve("cuDeviceTotalMem_v2"));
    int devices = 0;
    if (!init || !count || !get || !name || !total || init(0) != 0 || count(&devices) != 0 || devices <= 0)
        return 0;
    const gpuinfo::Adapter drawing = gpuinfo::drawing();
    const bool drawsOnNvidia = drawing.vendorId == gpuinfo::kNvidia;
    int best = 0;
    qint64 bestMb = -1;
    for (int i = 0; i < devices; ++i) {
        int device = 0;
        char text[256] = {};
        size_t bytes = 0;
        if (get(&device, i) != 0 || name(text, int(sizeof text) - 1, device) != 0 || total(&bytes, device) != 0)
            continue;
        const qint64 mb = qint64(bytes >> 20);
        if (drawsOnNvidia && QString::fromUtf8(text).trimmed().compare(drawing.name.trimmed(), Qt::CaseInsensitive) == 0) {
            *memoryMb = mb;
            return i;
        }
        if (mb > bestMb) {
            best = i;
            bestMb = mb;
        }
    }
    *memoryMb = bestMb;
    return best;
}

bool cudaReady(QString *why)
{
    Cuda &c = cuda();
    QMutexLocker lock(&c.mutex);
    if (!c.tried) {
        c.tried = true;
        c.ok = loadCuda(&c.problem);
    }
    if (!c.ok && why)
        *why = c.problem;
    return c.ok;
}

// A CUDA problem (rather than one of the model or its inputs, which the
// processor would have too).
bool gpuError(const QString &text)
{
    for (const char *word : {"cuda", "cudnn", "cublas", "cufft", "out of memory", "failed to allocate", "bfcarena", "gpu"})
        if (text.contains(QLatin1String(word), Qt::CaseInsensitive))
            return true;
    return false;
}

} // namespace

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

// The processor build, else the GPU build alone (it runs on the processor
// too).
bool available(QString *why)
{
    {
        Runtime &r = runtime();
        QMutexLocker lock(&r.mutex);
        if (load(r))
            return true;
        if (why)
            *why = r.problem;
    }
    if (!aimodels::installed("gpu"))
        return false;
    return gpuApi() != nullptr;
}

void reset()
{
    for (Runtime *r : {&runtime(), &gpuRuntime()}) {
        QMutexLocker lock(&r->mutex);
        if (!r->api)
            r->tried = false;
    }
    QMutexLocker lock(&cuda().mutex);
    if (!cuda().ok)
        cuda().tried = false;
}

QString version()
{
    for (Runtime *r : {&runtime(), &gpuRuntime()}) {
        QMutexLocker lock(&r->mutex);
        if (!r->version.isEmpty())
            return r->version;
    }
    return {};
}

QString libraryPath()
{
    for (Runtime *r : {&runtime(), &gpuRuntime()}) {
        QMutexLocker lock(&r->mutex);
        if (!r->path.isEmpty())
            return r->path;
    }
    return {};
}

bool gpuAvailable(QString *why)
{
    QString problem;
    if (!gpuApi()) {
        QMutexLocker lock(&gpuRuntime().mutex);
        problem = gpuRuntime().problem;
    } else if (cudaReady(&problem)) {
        return true;
    }
    noteGpuProblem(problem);
    if (why)
        *why = problem;
    return false;
}

QString gpuProblem()
{
    QMutexLocker lock(&gpuState().mutex);
    return gpuState().problem;
}

void clearGpuProblem()
{
    QMutexLocker lock(&gpuState().mutex);
    gpuState().problem.clear();
}

void setGpuProblemListener(std::function<void()> listener)
{
    QMutexLocker lock(&gpuState().mutex);
    gpuState().listener = std::move(listener);
}

// Through its own pointer to the API: a session let go at exit may outlive
// the runtime's bookkeeping (function statics go in reverse order).
Session::~Session()
{
    if (m_session && m_api) {
        static_cast<const OrtApi *>(m_api)->ReleaseSession(static_cast<OrtSession *>(m_session));
        if (liveSessions.fetch_sub(1) == 1 && quitting.load())
            releaseEnvironments();
    }
}

std::shared_ptr<Session> Session::open(const QString &path, int threads, bool arena, QString *error, Provider provider)
{
    // Which build: the GPU one for a CUDA session, else the processor one
    // (the GPU one when it is all there is).
    // A1EDIT_AI_PROVIDER=coreml (macOS) or dml (Windows) puts a processor
    // session on the system's own accelerator when the runtime was built
    // with it. Off unless asked for: I have run neither, and the Windows
    // package ships the plain runtime, which has no DirectML.
    QByteArray accelerator = qgetenv("A1EDIT_AI_PROVIDER").toLower();
    auto create = [&](const OrtApi *a, Runtime &r, bool onGpu, QString *why) -> std::shared_ptr<Session> {
        OrtEnv *env = nullptr;
        {
            QMutexLocker lock(&r.mutex);
            env = r.env;
        }
        if (!env) { // released: A1Edit is quitting
            *why = tr("A1Edit is quitting");
            return std::shared_ptr<Session>();
        }
        OrtSessionOptions *options = nullptr;
        auto fail = [&](OrtStatus *status) {
            *why = message(a, status);
            if (options)
                a->ReleaseSessionOptions(options);
            return std::shared_ptr<Session>();
        };
        if (OrtStatus *s = a->CreateSessionOptions(&options))
            return fail(s);
        // On the GPU the processor's threads only feed it and run the odd
        // small operator: a few, and not spinning while the GPU works.
        const int intra = onGpu ? (threads > 0 ? std::min(threads, 4) : 4) : threads;
        if (intra > 0)
            if (OrtStatus *s = a->SetIntraOpNumThreads(options, intra))
                return fail(s);
        if (OrtStatus *s = a->SetInterOpNumThreads(options, 1))
            return fail(s);
        if (onGpu)
            if (OrtStatus *s = a->AddSessionConfigEntry(options, "session.intra_op.allow_spinning", "0"))
                return fail(s);
        if (OrtStatus *s = a->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_ALL))
            return fail(s);
        // No arena for a large model: it keeps a run's peak (12 GB for
        // BiRefNet at 1024, against 6.8 GB without) as long as the session lives.
        if (!arena)
            if (OrtStatus *s = a->DisableCpuMemArena(options))
                return fail(s);
        if (onGpu) {
            OrtCUDAProviderOptionsV2 *cudaOptions = nullptr;
            if (OrtStatus *s = a->CreateCUDAProviderOptions(&cudaOptions))
                return fail(s);
            // Heuristic convolution choices: the exhaustive search takes
            // seconds on each new input size. Copies on the default stream
            // keep results in step with the runs. The GPU arena grows by
            // what a run asks for, not by doubling.
            // On a small card the arena and the renderer want the same
            // memory: the models get 60% of what the NVIDIA card has, at
            // least 1 GB. Cards past 8 GB are left without a limit.
            QByteArray limit = "18446744073709551615";
            qint64 cardMb = -1;
            const QByteArray device = QByteArray::number(cudaDevice(&cardMb));
            if (cardMb <= 0) // the driver didn't say: the first NVIDIA adapter's
                for (const gpuinfo::Adapter &adapter : gpuinfo::adapters())
                    if (adapter.vendorId == gpuinfo::kNvidia && adapter.dedicatedMb > 0) {
                        cardMb = adapter.dedicatedMb;
                        break;
                    }
            if (cardMb > 0 && cardMb <= 8192)
                limit = QByteArray::number(qMax<qint64>(1024, cardMb * 6 / 10) * 1024 * 1024);
            const char *keys[] = {"device_id", "cudnn_conv_algo_search", "do_copy_in_default_stream", "arena_extend_strategy", "gpu_mem_limit"};
            const char *values[] = {device.constData(), "HEURISTIC", "1", "kSameAsRequested", limit.constData()};
            OrtStatus *s = a->UpdateCUDAProviderOptions(cudaOptions, keys, values, std::size(keys));
            if (!s)
                s = a->SessionOptionsAppendExecutionProvider_CUDA_V2(options, cudaOptions);
            a->ReleaseCUDAProviderOptions(cudaOptions);
            if (s)
                return fail(s);
        }
        if (!onGpu && (accelerator == "coreml" || accelerator == "dml")) {
            const QByteArray wanted = accelerator == "coreml" ? "CoreMLExecutionProvider" : "DmlExecutionProvider";
            char **names = nullptr;
            int count = 0;
            bool there = false;
            if (OrtStatus *s = a->GetAvailableProviders(&names, &count)) {
                a->ReleaseStatus(s);
            } else {
                for (int i = 0; i < count; ++i)
                    there = there || wanted == names[i];
                if (OrtStatus *released = a->ReleaseAvailableProviders(names, count))
                    a->ReleaseStatus(released);
            }
            OrtStatus *s = nullptr;
            if (there && accelerator == "dml") {
                // DirectML wants no memory pattern and one run at a time.
                s = a->DisableMemPattern(options);
                if (!s)
                    s = a->SetSessionExecutionMode(options, ORT_SEQUENTIAL);
            }
            if (there && !s && accelerator == "coreml") {
                // Its defaults were 2 to 6 times slower than the processor
                // on an M3 Pro, and BiRefNet never finished: the Neural
                // Engine compile it starts (in Apple's ANECompilerService)
                // ran over 20 minutes and went on after the app was gone,
                // and nothing was kept, so every session compiled again.
                // So: ML Program, processor and GPU only, compiled models
                // kept. A1EDIT_COREML_UNITS picks other units (ALL,
                // CPUAndNeuralEngine, CPUOnly) to try.
                const QByteArray units = qEnvironmentVariableIsEmpty("A1EDIT_COREML_UNITS")
                    ? QByteArray("CPUAndGPU") : qgetenv("A1EDIT_COREML_UNITS");
                const QString cacheDir = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath("coreml-models");
                QDir().mkpath(cacheDir);
                const QByteArray cache = QFile::encodeName(cacheDir);
                const char *keys[] = {"ModelFormat", "MLComputeUnits", "ModelCacheDirectory"};
                const char *values[] = {"MLProgram", units.constData(), cache.constData()};
                s = a->SessionOptionsAppendExecutionProvider(options, "CoreML", keys, values, std::size(keys));
                // A runtime older than these options (1.20) refuses them:
                // its defaults, then.
                if (s) {
                    a->ReleaseStatus(s);
                    s = a->SessionOptionsAppendExecutionProvider(options, "CoreML", nullptr, nullptr, 0);
                }
            } else if (there && !s) {
                s = a->SessionOptionsAppendExecutionProvider(options, "DML", nullptr, nullptr, 0);
            }
            if (s)
                return fail(s);
            if (!there)
                accelerator.clear();
        }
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
        liveSessions.fetch_add(1);
        out->m_api = a;
        out->m_path = path;
        out->m_threads = threads;
        out->m_arena = arena;
        out->m_cuda = onGpu;
        return out;
    };

    if (provider == Provider::Cuda) {
        QString why;
        if (gpuAvailable(&why)) {
            if (auto session = create(gpuApi(), gpuRuntime(), true, &why))
                return session;
            noteGpuProblem(tr("%1 didn't open on the GPU: %2").arg(QFileInfo(path).fileName(), why));
        }
    }
    Runtime *r = nullptr;
    const OrtApi *a = api();
    if (a) {
        r = &runtime();
    } else if (aimodels::installed("gpu") && (a = gpuApi())) {
        r = &gpuRuntime();
    } else {
        QString why;
        available(&why);
        if (error)
            *error = why;
        return {};
    }
    QString why;
    auto session = create(a, *r, false, &why);
    if (!session && !accelerator.isEmpty()) {
        qWarning().noquote() << "AI:" << QFileInfo(path).fileName() << "didn't open on" << accelerator << "-" << why;
        accelerator.clear();
        session = create(a, *r, false, &why);
    } else if (session && !accelerator.isEmpty()) {
        qInfo().noquote() << "AI:" << QFileInfo(path).fileName() << "on" << accelerator;
    }
    if (!session && error)
        *error = why;
    return session;
}

bool Session::run(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
                  std::vector<Tensor> *results, QString *error) const
{
    if (m_fellBack.load())
        return m_fallback->run(inputs, outputs, results, error);
    QString problem;
    if (runHere(inputs, outputs, results, &problem))
        return true;
    if (!m_cuda || !gpuError(problem)) {
        if (error)
            *error = problem;
        return false;
    }
    // Failed on the GPU (out of its memory, most likely): this run and the
    // ones after it on the processor.
    std::shared_ptr<Session> cpu;
    {
        std::lock_guard lock(m_fallbackMutex);
        if (!m_fallback) {
            QString why;
            m_fallback = open(m_path, m_threads, m_arena, &why, Provider::Cpu);
            if (!m_fallback) {
                if (error)
                    *error = problem;
                return false;
            }
            m_fellBack = true;
            noteGpuProblem(tr("%1 failed on the GPU: %2").arg(QFileInfo(m_path).fileName(), problem));
        }
        cpu = m_fallback;
    }
    return cpu->run(inputs, outputs, results, error);
}

bool Session::runHere(const std::vector<std::pair<const char *, const Tensor *>> &inputs, const std::vector<const char *> &outputs,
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

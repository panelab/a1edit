#include "aimodels.h"

#include "apppaths.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QLibrary>
#include <QSet>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <map>

namespace aimodels {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("AiModels", text); }

const QString kOrtVersion = QStringLiteral("1.22.0");
const QString kOrtBase = QStringLiteral("https://github.com/microsoft/onnxruntime/releases/download/v1.22.0/");

QVector<Model> makeCatalog()
{
    return {
        {"sam", tr("Object Selection (MobileSAM)"),
         tr("Object Mask tool: hover to see the object, click to mask it, brush to add or take away. Remove Background: Clicked Object."),
         "Apache-2.0",
         {{"mobile_sam_image_encoder.onnx", "https://huggingface.co/Acly/MobileSAM/resolve/main/mobile_sam_image_encoder.onnx",
           "580f5fb648ea1062c0aabc26217aed56921985f03f0cbbd852bba81d760cc749", 28157093},
          {"sam_mask_decoder_multi.onnx", "https://huggingface.co/Acly/MobileSAM/resolve/main/sam_mask_decoder_multi.onnx",
           "8976b90a87ba50a6a72217a5ff994f7d25ce16f2229fcc1ed259e1294c622ffe", 16496559}}},
        {"birefnet", tr("Any Subject (BiRefNet-lite)"),
         tr("Remove Background: cuts out any subject (people, products, pets, cars) with fine edges. Analyzed in the background, "
            "several seconds a frame; needs about 7 GB of free memory while it works."),
         "MIT",
         {{"birefnet_lite.onnx", "https://huggingface.co/onnx-community/BiRefNet_lite-ONNX/resolve/main/onnx/model.onnx",
           "5600024376f572a557870a5eb0afb1e5961636bef4e1e22132025467d0f03333", 224005088}}},
        {"rvm", tr("Person, Video (Robust Video Matting)"),
         tr("Remove Background: people in video, steady from frame to frame (it remembers the frames before). Fast."),
         "GPL-3.0",
         {{"rvm_mobilenetv3_fp32.onnx", "https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_mobilenetv3_fp32.onnx",
           "88d4531297118f595bf2fd60f6f566aec2e559393802d1f436c380f0cbbd2828", 14975696}}},
        {"modnet", tr("Person, Fast (MODNet)"),
         tr("Remove Background: portraits and webcam shots, light enough for older computers."),
         "Apache-2.0",
         {{"modnet.onnx", "https://huggingface.co/Xenova/modnet/resolve/main/onnx/model.onnx",
           "07c308cf0fc7e6e8b2065a12ed7fc07e1de8febb7dc7839d7b7f15dd66584df9", 25888640}}},
    };
}

// ONNX Runtime's release for this computer.
Model makeRuntime()
{
    Model m{"runtime", tr("ONNX Runtime %1").arg(kOrtVersion), tr("Runs the AI models on the processor."), "MIT", {}};
    const QString arch = QSysInfo::currentCpuArchitecture();
#if defined(Q_OS_WIN)
    if (arch == "arm64")
        m.files = {{"onnxruntime-win-arm64-1.22.0.zip", kOrtBase + "onnxruntime-win-arm64-1.22.0.zip",
                    "7008f7ff82f8e7de563a22f2b590e08e706a1289eba606b93de2b56edfb1e04b", 73055483}};
    else
        m.files = {{"onnxruntime-win-x64-1.22.0.zip", kOrtBase + "onnxruntime-win-x64-1.22.0.zip",
                    "174c616efc0271194488642a72f1a514e01487da4dfe84c49296d66e40ebe0da", 72368545}};
#elif defined(Q_OS_MACOS)
    m.files = {{"onnxruntime-osx-universal2-1.22.0.tgz", kOrtBase + "onnxruntime-osx-universal2-1.22.0.tgz",
                "cfa6f6584d87555ed9f6e7e8a000d3947554d589efe3723b8bfa358cd263d03c", 54820264}};
#else
    if (arch == "arm64")
        m.files = {{"onnxruntime-linux-aarch64-1.22.0.tgz", kOrtBase + "onnxruntime-linux-aarch64-1.22.0.tgz",
                    "bb76395092d150b52c7092dc6b8f2fe4d80f0f3bf0416d2f269193e347e24702", 6849865}};
    else if (arch == "x86_64")
        m.files = {{"onnxruntime-linux-x64-1.22.0.tgz", kOrtBase + "onnxruntime-linux-x64-1.22.0.tgz",
                    "8344d55f93d5bc5021ce342db50f62079daf39aaafb5d311a451846228be49b3", 7798730}};
#endif
    return m;
}

// The GPU pack: ONNX Runtime 1.22.0's CUDA 12 build and, from NVIDIA's
// Python wheels (zip archives), the CUDA 12.8 and cuDNN 9.10 libraries it
// links against (libonnxruntime_providers_cuda names cudart, cublas,
// cublasLt, cufft, curand, nvrtc and cudnn).
Model makeGpu()
{
    Model m{"gpu", tr("GPU Acceleration (NVIDIA CUDA)"), {}, tr("MIT and NVIDIA software"), {}};
    if (QSysInfo::currentCpuArchitecture() != "x86_64")
        return m;
    const QString pypi = QStringLiteral("https://files.pythonhosted.org/packages/");
#if defined(Q_OS_WIN)
    m.files = {
        {"onnxruntime-win-x64-gpu-1.22.0.zip", kOrtBase + "onnxruntime-win-x64-gpu-1.22.0.zip",
         "5b5241716b2628c1ab5e79ee620be767531021149ee68f30fc46c16263fb94dd", 312740706},
        {"nvidia_cuda_runtime_cu12-12.8.90-py3-none-win_amd64.whl",
         pypi + "30/a5/a515b7600ad361ea14bfa13fb4d6687abf500adc270f19e89849c0590492/nvidia_cuda_runtime_cu12-12.8.90-py3-none-win_amd64.whl",
         "c0c6027f01505bfed6c3b21ec546f69c687689aad5f1a377554bc6ca4aa993a8", 944318},
        {"nvidia_cublas_cu12-12.8.4.1-py3-none-win_amd64.whl",
         pypi + "70/61/7d7b3c70186fb651d0fbd35b01dbfc8e755f69fd58f817f3d0f642df20c3/nvidia_cublas_cu12-12.8.4.1-py3-none-win_amd64.whl",
         "47e9b82132fa8d2b4944e708049229601448aaad7e6f296f630f2d1a32de35af", 567544208},
        {"nvidia_cufft_cu12-11.3.3.83-py3-none-win_amd64.whl",
         pypi + "7d/ec/ce1629f1e478bb5ccd208986b5f9e0316a78538dd6ab1d0484f012f8e2a1/nvidia_cufft_cu12-11.3.3.83-py3-none-win_amd64.whl",
         "7a64a98ef2a7c47f905aaf8931b69a3a43f27c55530c698bb2ed7c75c0b42cb7", 192216559},
        {"nvidia_curand_cu12-10.3.9.90-py3-none-win_amd64.whl",
         pypi + "b9/75/70c05b2f3ed5be3bb30b7102b6eb78e100da4bbf6944fd6725c012831cab/nvidia_curand_cu12-10.3.9.90-py3-none-win_amd64.whl",
         "f149a8ca457277da854f89cf282d6ef43176861926c7ac85b2a0fbd237c587ec", 62765309},
        {"nvidia_cuda_nvrtc_cu12-12.8.93-py3-none-win_amd64.whl",
         pypi + "45/51/52a3d84baa2136cc8df15500ad731d74d3a1114d4c123e043cb608d4a32b/nvidia_cuda_nvrtc_cu12-12.8.93-py3-none-win_amd64.whl",
         "7a4b6b2904850fe78e0bd179c4b655c404d4bb799ef03ddc60804247099ae909", 73586838},
        {"nvidia_cudnn_cu12-9.10.2.21-py3-none-win_amd64.whl",
         pypi + "3d/90/0bd6e586701b3a890fd38aa71c387dab4883d619d6e5ad912ccbd05bfd67/nvidia_cudnn_cu12-9.10.2.21-py3-none-win_amd64.whl",
         "c6288de7d63e6cf62988f0923f96dc339cea362decb1bf5b3141883392a7d65e", 692992268},
    };
#elif defined(Q_OS_LINUX)
    m.files = {
        {"onnxruntime-linux-x64-gpu-1.22.0.tgz", kOrtBase + "onnxruntime-linux-x64-gpu-1.22.0.tgz",
         "2a19dbfa403672ec27378c3d40a68f793ac7a6327712cd0e8240a86be2b10c55", 227317516},
        {"nvidia_cuda_runtime_cu12-12.8.90-py3-none-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
         pypi + "0d/9b/a997b638fcd068ad6e4d53b8551a7d30fe8b404d6f1804abf1df69838932/"
                "nvidia_cuda_runtime_cu12-12.8.90-py3-none-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
         "adade8dcbd0edf427b7204d480d6066d33902cab2a4707dcfc48a2d0fd44ab90", 954765},
        {"nvidia_cublas_cu12-12.8.4.1-py3-none-manylinux_2_27_x86_64.whl",
         pypi + "dc/61/e24b560ab2e2eaeb3c839129175fb330dfcfc29e5203196e5541a4c44682/nvidia_cublas_cu12-12.8.4.1-py3-none-manylinux_2_27_x86_64.whl",
         "8ac4e771d5a348c551b2a426eda6193c19aa630236b418086020df5ba9667142", 594346921},
        {"nvidia_cufft_cu12-11.3.3.83-py3-none-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
         pypi + "1f/13/ee4e00f30e676b66ae65b4f08cb5bcbb8392c03f54f2d5413ea99a5d1c80/"
                "nvidia_cufft_cu12-11.3.3.83-py3-none-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
         "4d2dd21ec0b88cf61b62e6b43564355e5222e4a3fb394cac0db101f2dd0d4f74", 193118695},
        {"nvidia_curand_cu12-10.3.9.90-py3-none-manylinux_2_27_x86_64.whl",
         pypi + "fb/aa/6584b56dc84ebe9cf93226a5cde4d99080c8e90ab40f0c27bda7a0f29aa1/nvidia_curand_cu12-10.3.9.90-py3-none-manylinux_2_27_x86_64.whl",
         "b32331d4f4df5d6eefa0554c565b626c7216f87a06a4f56fab27c3b68a830ec9", 63619976},
        {"nvidia_cuda_nvrtc_cu12-12.8.93-py3-none-manylinux2010_x86_64.manylinux_2_12_x86_64.whl",
         pypi + "05/6b/32f747947df2da6994e999492ab306a903659555dddc0fbdeb9d71f75e52/"
                "nvidia_cuda_nvrtc_cu12-12.8.93-py3-none-manylinux2010_x86_64.manylinux_2_12_x86_64.whl",
         "a7756528852ef889772a84c6cd89d41dfa74667e24cca16bb31f8f061e3e9994", 88040029},
        {"nvidia_cudnn_cu12-9.10.2.21-py3-none-manylinux_2_27_x86_64.whl",
         pypi + "ba/51/e123d997aa098c61d029f76663dedbfb9bc8dcf8c60cbd6adbe42f76d049/nvidia_cudnn_cu12-9.10.2.21-py3-none-manylinux_2_27_x86_64.whl",
         "949452be657fa16687d0930933f032835951ef0892b37d2d53824d1a84dc97a8", 706758467},
    };
#endif
    return m;
}

// The files of an unpacked GPU pack archive worth keeping (the rest of a
// wheel is Python packaging, headers and libraries the provider doesn't
// use), under the name they're kept as; empty to leave it.
QString gpuKeep(const QString &name)
{
    if (name.contains(".alt."))
        return {};
#if defined(Q_OS_WIN)
    if (!name.endsWith(".dll"))
        return {};
    if (name == "onnxruntime.dll" || name == "onnxruntime_providers_shared.dll" || name == "onnxruntime_providers_cuda.dll")
        return name;
    for (const char *prefix : {"cudart64_", "cublas64_", "cublasLt64_", "cufft64_", "curand64_", "nvrtc64_", "nvrtc-builtins64_", "cudnn"})
        if (name.startsWith(QLatin1String(prefix)))
            return name;
#else
    if (name.startsWith("libonnxruntime.so.1.") || name == "libonnxruntime.so.1")
        return QStringLiteral("libonnxruntime.so.1");
    if (name == "libonnxruntime_providers_shared.so" || name == "libonnxruntime_providers_cuda.so")
        return name;
    for (const char *prefix : {"libcudart.so.", "libcublas.so.", "libcublasLt.so.", "libcufft.so.", "libcurand.so.", "libnvrtc.so.",
                               "libnvrtc-builtins.so.", "libcudnn"})
        if (name.startsWith(QLatin1String(prefix)) && name.contains(".so"))
            return name;
#endif
    return {};
}

// What unpacks an archive: tar for a .tgz (and for anything on Windows,
// whose tar is bsdtar); a .whl is a zip, which GNU tar can't read, so
// bsdtar, unzip or Python's zipfile, the first one there that works.
QList<QStringList> unpackers(const QString &archive, const QString &into)
{
#if !defined(Q_OS_WIN)
    if (archive.endsWith(".whl") || archive.endsWith(".zip")) {
        QList<QStringList> list;
        if (!QStandardPaths::findExecutable("bsdtar").isEmpty())
            list.append({"bsdtar", "-xf", archive, "-C", into});
        if (!QStandardPaths::findExecutable("unzip").isEmpty())
            list.append({"unzip", "-q", "-o", archive, "-d", into});
        for (const char *python : {"python3", "python"})
            if (!QStandardPaths::findExecutable(python).isEmpty()) {
                list.append({python, "-I", "-m", "zipfile", "-e", archive, into});
                break;
            }
        return list;
    }
#endif
    return {{"tar", "-xf", archive, "-C", into}};
}

// ---- Sessions ---------------------------------------------------------------------

struct Loaded {
    std::shared_ptr<onnx::Session> session;
    std::chrono::steady_clock::time_point used;
};
struct Sessions {
    QMutex mutex;
    std::map<QString, Loaded> loaded;
    bool trimQueued = false;
};
Sessions &sessions()
{
    static Sessions s;
    return s;
}

// Every cached session let go while the application still stands. Left to
// exit(), they were released after the runtime library had torn down its
// own statics, and a process that had used CoreML aborted on the way out
// ("mutex lock failed", seen on an M3 Pro).
void releaseSessions()
{
    std::map<QString, Loaded> gone;
    {
        QMutexLocker lock(&sessions().mutex);
        gone.swap(sessions().loaded);
    }
}

// A check every minute while any session is loaded; none at idle.
void queueTrim()
{
    {
        QMutexLocker lock(&sessions().mutex);
        if (sessions().trimQueued)
            return;
        sessions().trimQueued = true;
    }
    if (!QCoreApplication::instance())
        return;
    QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
        QTimer::singleShot(60'000, QCoreApplication::instance(), [] {
            {
                QMutexLocker lock(&sessions().mutex);
                sessions().trimQueued = false;
            }
            if (trim(120'000))
                queueTrim();
        });
    }, Qt::QueuedConnection);
}

} // namespace

qint64 Model::size() const
{
    qint64 sum = 0;
    for (const File &f : files)
        sum += f.size;
    return sum;
}

QString folder()
{
    const QString env = qEnvironmentVariable("A1EDIT_MODELS");
    if (!env.isEmpty())
        return env;
    return apppaths::writable(QStandardPaths::AppDataLocation) + "/AI Models";
}

QString runtimeFolder() { return folder() + "/runtime"; }
QString gpuFolder() { return folder() + "/runtime-gpu"; }

namespace {
// Written last into gpuFolder(), and per archive once it is unpacked.
const QString kGpuDone = QStringLiteral("installed");
QString gpuMarker(const QString &archive) { return QDir(gpuFolder()).filePath(archive + ".unpacked"); }

std::atomic<bool> g_useGpu{true};
}

const Model *gpuDownload()
{
    static const Model gpu = makeGpu();
    return gpu.files.isEmpty() ? nullptr : &gpu;
}

bool gpuPresent()
{
    const QByteArray env = qgetenv("A1EDIT_CUDA");
    if (env == "0" || env == "1")
        return env == "1";
    static const bool present = [] {
#if defined(Q_OS_LINUX)
        if (QFileInfo::exists("/proc/driver/nvidia/version"))
            return true;
        return QLibrary(QStringLiteral("libcuda.so.1")).load();
#elif defined(Q_OS_WIN)
        return QLibrary(QStringLiteral("nvcuda")).load();
#else
        return false;
#endif
    }();
    return present;
}

QString gpuName()
{
    static const QString name = [] {
#if defined(Q_OS_LINUX)
        // The driver's own note, without starting CUDA.
        QDirIterator it("/proc/driver/nvidia/gpus", {"information"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QFile file(it.next());
            if (!file.open(QIODevice::ReadOnly))
                continue;
            for (const QByteArray &line : file.readAll().split('\n'))
                if (line.startsWith("Model:"))
                    return QString::fromUtf8(line.mid(6)).trimmed();
        }
        QLibrary driver(QStringLiteral("libcuda.so.1"));
#elif defined(Q_OS_WIN)
        QLibrary driver(QStringLiteral("nvcuda"));
#else
        QLibrary driver;
#endif
        using Init = int (*)(unsigned);
        using Get = int (*)(int *, int);
        using Name = int (*)(char *, int, int);
        const auto init = reinterpret_cast<Init>(driver.resolve("cuInit"));
        const auto get = reinterpret_cast<Get>(driver.resolve("cuDeviceGet"));
        const auto name = reinterpret_cast<Name>(driver.resolve("cuDeviceGetName"));
        char text[256] = {};
        int device = 0;
        if (init && get && name && init(0) == 0 && get(&device, 0) == 0 && name(text, sizeof text - 1, device) == 0)
            return QString::fromUtf8(text);
        return tr("NVIDIA GPU");
    }();
    return name;
}

bool useGpu() { return g_useGpu.load(); }

// The cheap checks first: gpuPresent() loads the CUDA library.
bool gpuWanted() { return useGpu() && gpuDownload() && installed("gpu") && gpuPresent(); }

const QVector<Model> &catalog()
{
    static const QVector<Model> list = makeCatalog();
    return list;
}

const Model *find(const QString &id)
{
    for (const Model &m : catalog())
        if (m.id == id)
            return &m;
    return nullptr;
}

const Model *runtimeDownload()
{
    static const Model runtime = makeRuntime();
    return runtime.files.isEmpty() ? nullptr : &runtime;
}

QString filePath(const QString &id, int file)
{
    const Model *m = find(id);
    if (!m || file < 0 || file >= m->files.size())
        return {};
    return QDir(folder()).filePath(m->files[file].name);
}

bool installed(const QString &id)
{
    if (id == "gpu")
        return QFileInfo::exists(QDir(gpuFolder()).filePath(kGpuDone));
    const Model *m = find(id);
    if (!m)
        return false;
    for (int i = 0; i < m->files.size(); ++i)
        if (QFileInfo(filePath(id, i)).size() != m->files[i].size)
            return false;
    return true;
}

int interactiveThreads() { return std::clamp(QThread::idealThreadCount() - 1, 1, 8); }
int backgroundThreads() { return std::clamp(QThread::idealThreadCount() / 2, 1, 6); }

std::shared_ptr<onnx::Session> session(const QString &id, int file, int threads, QString *error)
{
    // A GPU session is its own (a CUDA one that fell back to the processor
    // stays under its key, so the GPU isn't tried again on every call).
    const onnx::Provider provider = gpuWanted() ? onnx::Provider::Cuda : onnx::Provider::Cpu;
    const QString key = QString("%1#%2#%3#%4").arg(id).arg(file).arg(threads).arg(provider == onnx::Provider::Cuda ? "cuda" : "cpu");
    {
        QMutexLocker lock(&sessions().mutex);
        auto it = sessions().loaded.find(key);
        if (it != sessions().loaded.end()) {
            it->second.used = std::chrono::steady_clock::now();
            return it->second.session;
        }
    }
    static const bool hooked = [] {
        qAddPostRoutine(releaseSessions);
        return true;
    }();
    Q_UNUSED(hooked);
    if (!installed(id)) {
        if (error)
            *error = tr("The %1 model isn't installed (AI Models in Preferences downloads it).").arg(find(id) ? find(id)->name : id);
        return {};
    }
    // Opened outside the lock (a large model takes seconds); a second
    // caller racing here opens its own and the first one kept wins.
    // BiRefNet's run peaks at gigabytes: given back after each run.
    std::shared_ptr<onnx::Session> opened = onnx::Session::open(filePath(id, file), threads, id != "birefnet", error, provider);
    if (!opened)
        return {};
    {
        QMutexLocker lock(&sessions().mutex);
        auto [it, added] = sessions().loaded.emplace(key, Loaded{opened, std::chrono::steady_clock::now()});
        if (!added)
            opened = it->second.session;
    }
    queueTrim();
    return opened;
}

bool trim(qint64 idleMs)
{
    std::vector<std::shared_ptr<onnx::Session>> gone; // released outside the lock
    QMutexLocker lock(&sessions().mutex);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = sessions().loaded.begin(); it != sessions().loaded.end();) {
        const qint64 idle = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.used).count();
        if (idle >= idleMs && it->second.session.use_count() == 1) {
            gone.push_back(std::move(it->second.session));
            it = sessions().loaded.erase(it);
        } else {
            ++it;
        }
    }
    const bool any = !sessions().loaded.empty();
    lock.unlock();
    gone.clear();
    return any;
}

// ---- AiModels ---------------------------------------------------------------------

namespace {
AiModels *g_instance = nullptr;

QString sizeString(qint64 bytes)
{
    if (bytes >= 1'000'000'000)
        return QString::number(bytes / 1e9, 'f', 1) + " GB";
    return QString::number(std::max<qint64>(1, std::llround(bytes / 1e6))) + " MB";
}

// Every loaded session let go (its holders keep theirs until they're done).
void dropSessions()
{
    std::map<QString, Loaded> gone;
    QMutexLocker lock(&sessions().mutex);
    gone.swap(sessions().loaded);
    lock.unlock();
}
}

void setUseGpu(bool on)
{
    if (g_useGpu.exchange(on) == on)
        return;
    dropSessions();
    onnx::clearGpuProblem();
    if (g_instance) {
        QMetaObject::invokeMethod(g_instance, [] {
            if (g_instance) {
                g_instance->warmGpu();
                emit g_instance->changed();
            }
        }, Qt::QueuedConnection);
    }
}

AiModels::AiModels(QObject *parent) : QObject(parent)
{
    g_instance = this;
    m_lastTick.start();
    // A GPU problem found on any thread shows in "Runs on".
    onnx::setGpuProblemListener([] {
        if (AiModels *self = g_instance)
            QMetaObject::invokeMethod(self, [self] { emit self->changed(); }, Qt::QueuedConnection);
    });
    // With a model here, the runtime's library is loaded now on a worker
    // (tens of ms), not on the interface thread when a tool first asks.
    // The look for installed models stats files too, so all of it is on
    // the worker: nothing here touches the disk on the GUI thread at start.
    QThreadPool::globalInstance()->start([] {
        for (const Model &m : catalog())
            if (aimodels::installed(m.id)) {
                onnx::available();
                break;
            }
        if (gpuWanted())
            onnx::gpuAvailable();
    });
}

void AiModels::warmGpu()
{
    if (gpuWanted())
        QThreadPool::globalInstance()->start([] { onnx::gpuAvailable(); });
}

AiModels::~AiModels()
{
    onnx::setGpuProblemListener({});
    for (auto &job : std::as_const(m_jobs))
        if (job->reply)
            job->reply->abort();
    if (g_instance == this)
        g_instance = nullptr;
    // Loaded models go before the application does.
    std::map<QString, Loaded> gone;
    {
        QMutexLocker lock(&sessions().mutex);
        gone.swap(sessions().loaded);
    }
}

AiModels *AiModels::instance() { return g_instance; }

QVariantList AiModels::models() const
{
    QVariantList list;
    for (const Model &m : catalog())
        list.append(QVariantMap{{"id", m.id},
                                {"name", m.name},
                                {"purpose", m.purpose},
                                {"license", m.license},
                                {"size", sizeString(m.size())},
                                {"installed", aimodels::installed(m.id)},
                                {"downloading", m_jobs.contains(m.id)}});
    // The GPU pack, only where there's one for this computer and its GPU.
    if (const Model *gpu = gpuDownload(); gpu && gpuPresent())
        list.append(QVariantMap{{"id", gpu->id},
                                {"name", gpu->name},
                                {"purpose", tr("Runs the models on this computer's %1 instead of the processor: ONNX Runtime's CUDA build "
                                               "with NVIDIA's CUDA 12 and cuDNN 9 libraries. Needs about %2 of disk once unpacked.")
                                                .arg(gpuName(), sizeString(2'800'000'000))},
                                {"license", gpu->license},
                                {"size", sizeString(gpu->size())},
                                {"installed", aimodels::installed(gpu->id)},
                                {"downloading", m_jobs.contains(gpu->id)}});
    return list;
}

bool AiModels::runtimeReady() const { return onnx::available(); }

QString AiModels::runtimeStatus() const
{
    QString why;
    if (!onnx::available(&why)) {
        if (m_jobs.contains("runtime"))
            return tr("Downloading ONNX Runtime…");
        return why;
    }
    const QString version = onnx::version();
    if (gpuWanted()) {
        const QString problem = onnx::gpuProblem();
        if (problem.isEmpty())
            return tr("GPU (CUDA): %1, ONNX Runtime %2").arg(gpuName(), version);
        return tr("Processor (GPU unavailable: %1), ONNX Runtime %2").arg(problem, version);
    }
    return tr("Processor, ONNX Runtime %1").arg(version);
}

QVariantMap AiModels::progressMap() const
{
    QVariantMap map;
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
        const Job &job = *it.value();
        // A model waiting for the runtime shows the runtime's progress.
        const Job *shown = job.waitingFor.isEmpty() ? &job : m_jobs.value(job.waitingFor).get();
        if (!shown)
            shown = &job;
        map.insert(it.key(), shown->total > 0 ? double(shown->done) / double(shown->total) : 0.0);
    }
    return map;
}

bool AiModels::isInstalled(const QString &id) const { return aimodels::installed(id); }
bool AiModels::isDownloading(const QString &id) const { return m_jobs.contains(id); }

QString AiModels::sizeText(const QString &id) const
{
    const Model *m = find(id);
    return m ? sizeString(m->size()) : QString();
}

bool AiModels::install(const QString &id)
{
    const bool pack = id == "runtime" || id == "gpu"; // archives, unpacked
    const Model *m = id == "runtime" ? runtimeDownload() : id == "gpu" ? gpuDownload() : find(id);
    if (!m || m_jobs.contains(id))
        return false;
    if (id == "gpu" && aimodels::installed(id))
        return true;
    if (!pack && aimodels::installed(id) && onnx::available())
        return true;
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
        m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }
    QDir().mkpath(folder());
    auto job = std::make_shared<Job>();
    job->id = id;
    job->files = m->files;
    for (const File &f : m->files)
        job->total += f.size;
    // The runtime first, when this computer has none (the GPU pack brings
    // its own).
    if (!pack && !onnx::available()) {
        if (!runtimeDownload()) {
            emit failed(id, tr("There is no ONNX Runtime download for this computer; install ONNX Runtime and set A1EDIT_ONNXRUNTIME."));
            return false;
        }
        job->waitingFor = "runtime";
        m_jobs.insert(id, job);
        if (!m_jobs.contains("runtime"))
            install("runtime");
        emit changed();
        return true;
    }
    m_jobs.insert(id, job);
    emit changed();
    next(id);
    return true;
}

void AiModels::next(const QString &id)
{
    const std::shared_ptr<Job> job = m_jobs.value(id);
    if (!job)
        return;
    // Files already there (a model downloaded half way, the GPU pack's
    // archives already unpacked) are skipped.
    auto there = [&](int i) {
        if (id == "gpu")
            return QFileInfo::exists(gpuMarker(job->files[i].name));
        return id != "runtime" && QFileInfo(filePath(id, i)).size() == job->files[i].size;
    };
    while (job->index < job->files.size() && there(job->index))
        job->done += job->files[job->index++].size;
    if (job->index >= job->files.size()) {
        if (id == "gpu") {
            // All of it: the pack counts as installed from here.
            QFile done(QDir(gpuFolder()).filePath(kGpuDone));
            if (!done.open(QIODevice::WriteOnly)) {
                fail(id, tr("Can't write %1.").arg(QDir::toNativeSeparators(done.fileName())));
                return;
            }
            done.write(kOrtVersion.toUtf8() + "\n");
            done.close();
            onnx::reset();
            onnx::clearGpuProblem();
            dropSessions();
            warmGpu();
        }
        m_jobs.remove(id);
        emit changed();
        emit progressChanged();
        emit installed(id);
        return;
    }
    const File &file = job->files[job->index];
    const QString target = id == "runtime" || id == "gpu" ? QDir(folder()).filePath(file.name) : filePath(id, job->index);
    job->out = std::make_unique<QFile>(target + ".part");
    if (!job->out->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(id, tr("Can't write %1.").arg(QDir::toNativeSeparators(job->out->fileName())));
        return;
    }
    job->hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    QNetworkRequest request{QUrl(file.url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QByteArray("a1edit"));
    // A stalled transfer fails (and says so) after a minute; HTTP/1.1, as
    // GitHub's release servers end long HTTP/2 downloads with GOAWAY.
    request.setTransferTimeout(60'000);
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    QNetworkReply *reply = m_net->get(request);
    job->reply = reply;
    const qint64 base = job->done;
    connect(reply, &QNetworkReply::readyRead, this, [this, id, reply] {
        const std::shared_ptr<Job> job = m_jobs.value(id);
        if (!job || job->reply != reply)
            return;
        const QByteArray chunk = reply->readAll();
        job->hash->addData(chunk);
        if (job->out->write(chunk) != chunk.size()) {
            reply->abort();
            fail(id, tr("Can't write %1 (is the disk full?).").arg(QDir::toNativeSeparators(job->out->fileName())));
            return;
        }
        tick();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, id, reply, base](qint64 received, qint64) {
        const std::shared_ptr<Job> job = m_jobs.value(id);
        if (job && job->reply == reply)
            job->done = base + received;
    });
    connect(reply, &QNetworkReply::finished, this, [this, id, reply] {
        reply->deleteLater();
        const std::shared_ptr<Job> job = m_jobs.value(id);
        if (!job || job->reply != reply)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->error() != QNetworkReply::OperationCanceledError)
                fail(id, tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        const QByteArray rest = reply->readAll();
        job->hash->addData(rest);
        job->out->write(rest);
        finishFile(id);
    });
}

void AiModels::finishFile(const QString &id)
{
    const std::shared_ptr<Job> job = m_jobs.value(id);
    if (!job)
        return;
    const File file = job->files[job->index];
    const QString part = job->out->fileName();
    job->out->close();
    const QString sum = QString::fromLatin1(job->hash->result().toHex());
    if (QFileInfo(part).size() != file.size || sum != file.sha256) {
        QFile::remove(part);
        fail(id, tr("%1 didn't download correctly (its checksum doesn't match); try again.").arg(file.name));
        return;
    }
    const QString target = part.chopped(5);
    QFile::remove(target);
    if (!QFile::rename(part, target)) {
        fail(id, tr("Can't save %1.").arg(QDir::toNativeSeparators(target)));
        return;
    }
    job->done = 0;
    for (int i = 0; i <= job->index; ++i)
        job->done += job->files[i].size;
    ++job->index;
    if (id == "runtime") {
        unpackRuntime(target);
        return;
    }
    if (id == "gpu") {
        unpackGpu(target);
        return;
    }
    next(id);
}

// One archive of the GPU pack: unpacked into a scratch folder, its
// libraries kept in gpuFolder() (a wheel holds much else), the archive and
// scratch deleted, then the next archive.
void AiModels::unpackGpu(const QString &archive)
{
    const QString scratch = QDir(folder()).filePath("runtime-gpu-unpack");
    QDir(scratch).removeRecursively();
    QDir().mkpath(scratch);
    auto tools = std::make_shared<QList<QStringList>>(unpackers(archive, scratch));
    auto attempt = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> weak = attempt; // (no cycle through its own capture)
    *attempt = [this, tools, weak, scratch, archive] {
        const auto attempt = weak.lock();
        if (tools->isEmpty()) {
            QDir(scratch).removeRecursively();
            fail("gpu", tr("Couldn't unpack %1: install bsdtar (libarchive), unzip or Python 3.").arg(QFileInfo(archive).fileName()));
            return;
        }
        const QStringList command = tools->takeFirst();
        auto *process = new QProcess(this);
        process->setProgram(command.first());
        process->setArguments(command.mid(1));
        process->setProcessChannelMode(QProcess::MergedChannels);
        auto done = [this, process, attempt, scratch, archive, command](bool ok) {
            process->deleteLater();
            if (!m_jobs.contains("gpu")) { // cancelled meanwhile
                QDir(scratch).removeRecursively();
                return;
            }
            if (!ok) {
                qWarning("AI models: %s couldn't unpack %s: %s", qPrintable(command.first()), qPrintable(archive),
                         qPrintable(QString::fromLocal8Bit(process->readAll()).trimmed().left(300)));
                QDir(scratch).removeRecursively();
                QDir().mkpath(scratch);
                (*attempt)(); // the next tool
                return;
            }
            QDir().mkpath(gpuFolder());
            int kept = 0;
            QSet<QString> seen;
            QDirIterator it(scratch, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QFileInfo info(it.next());
                const QString to = gpuKeep(info.fileName());
                if (to.isEmpty() || seen.contains(to))
                    continue;
                seen.insert(to);
                const QString target = QDir(gpuFolder()).filePath(to);
                QFile::remove(target);
                if (!QFile::rename(info.canonicalFilePath(), target) && !QFile::copy(info.canonicalFilePath(), target)) {
                    QDir(scratch).removeRecursively();
                    fail("gpu", tr("Can't save %1 (is the disk full?).").arg(QDir::toNativeSeparators(target)));
                    return;
                }
                ++kept;
            }
            QDir(scratch).removeRecursively();
            QFile::remove(archive);
            if (!kept) {
                fail("gpu", tr("%1 had none of the libraries the GPU needs.").arg(QFileInfo(archive).fileName()));
                return;
            }
            QFile marker(gpuMarker(QFileInfo(archive).fileName()));
            if (marker.open(QIODevice::WriteOnly))
                marker.write(QStringList(seen.values()).join('\n').toUtf8());
            next("gpu");
        };
        connect(process, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
            done(status == QProcess::NormalExit && code == 0);
        });
        connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                done(false);
        });
        process->start();
    };
    (*attempt)();
}

// The archive's library files into the runtime folder, by the system's
// tar (bsdtar on macOS and Windows 10 and later reads .zip too).
void AiModels::unpackRuntime(const QString &archive)
{
    const QString scratch = QDir(folder()).filePath("runtime-unpack");
    QDir(scratch).removeRecursively();
    QDir().mkpath(scratch);
    auto *tar = new QProcess(this);
    tar->setProgram("tar");
    tar->setArguments({"-xf", archive, "-C", scratch});
    connect(tar, &QProcess::finished, this, [this, tar, scratch, archive](int code, QProcess::ExitStatus status) {
        tar->deleteLater();
        if (status != QProcess::NormalExit || code != 0) {
            QDir(scratch).removeRecursively();
            fail("runtime", tr("Couldn't unpack ONNX Runtime (tar failed)."));
            return;
        }
        QDir().mkpath(runtimeFolder());
        int copied = 0;
        QSet<QString> done;
        QDirIterator it(scratch, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo info(it.next());
            const QString name = info.fileName();
            const bool wanted = name == "onnxruntime.dll" || name == "onnxruntime_providers_shared.dll"
                                || name.startsWith("libonnxruntime.so") || (name.startsWith("libonnxruntime.") && name.endsWith(".dylib"));
            if (!wanted || !info.absolutePath().endsWith("/lib"))
                continue;
            // Under the names onnxrt.cpp looks for: the versioned file as
            // libonnxruntime.so.1 / libonnxruntime.dylib.
            QString to = name;
            if (name.startsWith("libonnxruntime.so.1.") || name == "libonnxruntime.so")
                to = "libonnxruntime.so.1";
            else if (name.endsWith(".dylib"))
                to = "libonnxruntime.dylib";
            const QString target = QDir(runtimeFolder()).filePath(to);
            if (done.contains(to))
                continue; // a link to the same library
            done.insert(to);
            QFile::remove(target);
            if (QFile::copy(info.canonicalFilePath(), target))
                ++copied;
        }
        QDir(scratch).removeRecursively();
        QFile::remove(archive);
        onnx::reset();
        QString why;
        if (!copied || !onnx::available(&why)) {
            fail("runtime", why.isEmpty() ? tr("ONNX Runtime's library wasn't in the download.") : why);
            return;
        }
        m_jobs.remove("runtime");
        emit installed("runtime");
        // The models that waited for it go on.
        const QStringList waiting = m_jobs.keys();
        for (const QString &id : waiting)
            if (const std::shared_ptr<Job> job = m_jobs.value(id); job && job->waitingFor == "runtime") {
                job->waitingFor.clear();
                next(id);
            }
        emit changed();
        emit progressChanged();
    });
    tar->start();
}

void AiModels::fail(const QString &id, const QString &error)
{
    const std::shared_ptr<Job> job = m_jobs.take(id);
    if (job && job->out) {
        job->out->close();
        job->out->remove();
    }
    if (job && job->reply)
        job->reply->abort();
    emit failed(id, error);
    // Models waiting for a runtime that failed fail with it.
    if (id == "runtime")
        for (const QString &other : m_jobs.keys())
            if (m_jobs.value(other)->waitingFor == "runtime")
                fail(other, error);
    emit changed();
    emit progressChanged();
}

void AiModels::cancel(const QString &id)
{
    const std::shared_ptr<Job> job = m_jobs.take(id);
    if (!job)
        return;
    if (job->reply)
        job->reply->abort();
    if (job->out) {
        job->out->close();
        job->out->remove();
    }
    emit changed();
    emit progressChanged();
}

bool AiModels::remove(const QString &id)
{
    if (id == "gpu") {
        cancel(id);
        // The libraries stay loaded while the app runs (a loaded one can't
        // be let go of); new sessions open on the processor.
        dropSessions();
        const bool ok = QDir(gpuFolder()).removeRecursively();
        onnx::reset();
        onnx::clearGpuProblem();
        emit changed();
        return ok;
    }
    const Model *m = find(id);
    if (!m)
        return false;
    cancel(id);
    // Sessions holding it close first (Windows can't delete an open file).
    {
        QMutexLocker lock(&sessions().mutex);
        for (auto it = sessions().loaded.begin(); it != sessions().loaded.end();)
            it = it->first.startsWith(id + "#") ? sessions().loaded.erase(it) : std::next(it);
    }
    bool ok = true;
    for (int i = 0; i < m->files.size(); ++i)
        if (QFileInfo::exists(filePath(id, i)))
            ok = QFile::remove(filePath(id, i)) && ok;
    emit changed();
    return ok;
}

// Progress at most ten times a second: a download's readyRead comes many
// times a second, and every listener re-reads the whole map.
void AiModels::tick()
{
    if (m_tickQueued)
        return;
    const qint64 wait = std::max<qint64>(0, 100 - m_lastTick.elapsed());
    m_tickQueued = true;
    QTimer::singleShot(int(wait), this, [this] {
        m_tickQueued = false;
        m_lastTick.restart();
        emit progressChanged();
    });
}

}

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
#include <QSet>
#include <QSysInfo>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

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
    const QString key = QString("%1#%2#%3").arg(id).arg(file).arg(threads);
    {
        QMutexLocker lock(&sessions().mutex);
        auto it = sessions().loaded.find(key);
        if (it != sessions().loaded.end()) {
            it->second.used = std::chrono::steady_clock::now();
            return it->second.session;
        }
    }
    if (!installed(id)) {
        if (error)
            *error = tr("The %1 model isn't installed (AI Models in Preferences downloads it).").arg(find(id) ? find(id)->name : id);
        return {};
    }
    // Opened outside the lock (a large model takes seconds); a second
    // caller racing here opens its own and the first one kept wins.
    // BiRefNet's run peaks at gigabytes: given back after each run.
    std::shared_ptr<onnx::Session> opened = onnx::Session::open(filePath(id, file), threads, id != "birefnet", error);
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
}

AiModels::AiModels(QObject *parent) : QObject(parent)
{
    g_instance = this;
    m_lastTick.start();
    // With a model here, the runtime's library is loaded now on a worker
    // (tens of ms), not on the interface thread when a tool first asks.
    for (const Model &m : catalog())
        if (aimodels::installed(m.id)) {
            QThreadPool::globalInstance()->start([] { onnx::available(); });
            break;
        }
}

AiModels::~AiModels()
{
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
    return list;
}

bool AiModels::runtimeReady() const { return onnx::available(); }

QString AiModels::runtimeStatus() const
{
    QString why;
    if (onnx::available(&why))
        return tr("ONNX Runtime %1").arg(onnx::version());
    if (m_jobs.contains("runtime"))
        return tr("Downloading ONNX Runtime…");
    return why;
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
    const Model *m = id == "runtime" ? runtimeDownload() : find(id);
    if (!m || m_jobs.contains(id))
        return false;
    if (id != "runtime" && aimodels::installed(id) && onnx::available())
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
    // The runtime first, when this computer has none.
    if (id != "runtime" && !onnx::available()) {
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
    // Files already there (a model downloaded half way) are skipped.
    while (job->index < job->files.size() && id != "runtime" && QFileInfo(filePath(id, job->index)).size() == job->files[job->index].size)
        job->done += job->files[job->index++].size;
    if (job->index >= job->files.size()) {
        m_jobs.remove(id);
        emit changed();
        emit progressChanged();
        emit installed(id);
        return;
    }
    const File &file = job->files[job->index];
    const QString target = id == "runtime" ? QDir(folder()).filePath(file.name) : filePath(id, job->index);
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
    next(id);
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

#pragma once

#include "onnxrt.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVector>

#include <memory>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QCryptographicHash;

// The AI models the editor can use (all optional, downloaded on request
// into the AI Models folder), the ONNX Runtime that runs them, and their
// loaded sessions:
//   sam       MobileSAM: Object Mask's hover-and-click selection and
//             Remove Background's Clicked Object
//   birefnet  BiRefNet-lite: Remove Background's Any Subject
//   rvm       Robust Video Matting: Remove Background's Person (Video)
//   modnet    MODNet: Remove Background's Person (Fast)
// and, on Linux x86_64 and Windows x64 with an NVIDIA GPU:
//   gpu       ONNX Runtime's CUDA build with NVIDIA's CUDA 12 and cuDNN 9
//             libraries, so the models run on the GPU
namespace aimodels {

// $A1EDIT_MODELS, else "AI Models" in the app's data folder.
QString folder();
// Where the downloaded ONNX Runtime library goes.
QString runtimeFolder();
// Where the GPU pack's libraries go.
QString gpuFolder();

struct File {
    QString name, url, sha256;
    qint64 size = 0;
};
struct Model {
    QString id, name, purpose, license;
    QVector<File> files;
    qint64 size() const;
};
const QVector<Model> &catalog();
const Model *find(const QString &id);
// Every file there (checked by size, not hash: the hash was checked when
// it was downloaded). "gpu": every archive of the pack unpacked.
bool installed(const QString &id);
QString filePath(const QString &id, int file = 0);
// ONNX Runtime for this computer, as a download (an archive), or null
// when there is none for it.
const Model *runtimeDownload();
// The GPU pack for this computer (archives, unpacked into gpuFolder()), or
// null when there is none for it.
const Model *gpuDownload();
// An NVIDIA GPU and its driver ($A1EDIT_CUDA=0 says no, 1 says yes), and
// its name ("NVIDIA GeForce RTX 2060 SUPER").
bool gpuPresent();
QString gpuName();
// The "Use the GPU for AI models" preference (on unless set). Changing it
// lets go of the loaded sessions, so the next run opens on the new choice.
void setUseGpu(bool on);
bool useGpu();
// The preference on, the GPU there and its pack installed: sessions open
// on the GPU (and fall back to the processor when that fails).
bool gpuWanted();

// A model's session, opened on first use and shared by every caller; let
// go two minutes after its last use (the larger ones hold hundreds of MB).
// `threads` 0 is ONNX Runtime's choice. On the GPU when gpuWanted(). Any
// thread.
std::shared_ptr<onnx::Session> session(const QString &id, int file, int threads, QString *error = nullptr);
// Drops sessions idle longer than `idleMs` that nobody holds; true while
// any stay loaded.
bool trim(qint64 idleMs);
// Thread counts: interactive work (a click waits for it) and background
// analyses (leave cores for playback and the interface).
int interactiveThreads();
int backgroundThreads();

// The interface's side, registered as "aiModels": what is installed, and
// downloading, cancelling and removing models (the runtime comes with the
// first model when it isn't there).
class AiModels : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(bool runtimeReady READ runtimeReady NOTIFY changed)
    Q_PROPERTY(QString runtimeStatus READ runtimeStatus NOTIFY changed)
    Q_PROPERTY(QString folder READ folderPath CONSTANT)
    // Download progress, ticking at most ten times a second.
    Q_PROPERTY(QVariantMap progress READ progressMap NOTIFY progressChanged)

public:
    explicit AiModels(QObject *parent = nullptr);
    ~AiModels() override;
    static AiModels *instance();

    QVariantList models() const;
    bool runtimeReady() const;
    QString runtimeStatus() const;
    QString folderPath() const { return folder(); }
    QVariantMap progressMap() const;

    Q_INVOKABLE bool isInstalled(const QString &id) const;
    Q_INVOKABLE bool isDownloading(const QString &id) const;
    // Downloads the model (and ONNX Runtime first, when missing).
    Q_INVOKABLE bool install(const QString &id);
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE bool remove(const QString &id);
    Q_INVOKABLE QString sizeText(const QString &id) const;
    // The GPU build and its libraries loaded on a worker when they'll be
    // used, so the first selection doesn't wait for them and "Runs on"
    // says when they fail.
    void warmGpu();

signals:
    void changed();
    void progressChanged();
    void installed(const QString &id);
    void failed(const QString &id, const QString &error);

private:
    struct Job {
        QString id;        // the model (or "runtime")
        QVector<File> files;
        int index = 0;     // the file downloading
        qint64 done = 0, total = 0;
        QPointer<QNetworkReply> reply;
        std::unique_ptr<QFile> out;
        std::unique_ptr<QCryptographicHash> hash;
        QString waitingFor; // "runtime" while the runtime comes first
    };
    void next(const QString &id);
    void finishFile(const QString &id);
    void fail(const QString &id, const QString &error);
    void unpackRuntime(const QString &archive);
    void unpackGpu(const QString &archive);
    void tick();
    QNetworkAccessManager *m_net = nullptr;
    QHash<QString, std::shared_ptr<Job>> m_jobs;
    QElapsedTimer m_lastTick;
    bool m_tickQueued = false;
};

}

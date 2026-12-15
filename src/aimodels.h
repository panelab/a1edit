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
namespace aimodels {
QString folder();
QString runtimeFolder();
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
bool installed(const QString &id);
QString filePath(const QString &id, int file = 0);
const Model *runtimeDownload();
const Model *gpuDownload();
bool gpuPresent();
QString gpuName();
void setUseGpu(bool on);
bool useGpu();
bool gpuWanted();
std::shared_ptr<onnx::Session> session(const QString &id, int file, int threads, QString *error = nullptr);
bool trim(qint64 idleMs);
int interactiveThreads();
int backgroundThreads();
class AiModels : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(bool runtimeReady READ runtimeReady NOTIFY changed)
    Q_PROPERTY(QString runtimeStatus READ runtimeStatus NOTIFY changed)
    Q_PROPERTY(QString folder READ folderPath CONSTANT)
    Q_PROPERTY(QVariantMap progress READ progressMap NOTIFY progressChanged)
public:
    explicit AiModels(QObject *parent = nullptr); ~AiModels() override;
    static AiModels *instance();
    QVariantList models() const;
    bool runtimeReady() const;
    QString runtimeStatus() const;
    QString folderPath() const { return folder(); }
    QVariantMap progressMap() const;
    Q_INVOKABLE bool isInstalled(const QString &id) const;
    Q_INVOKABLE bool isDownloading(const QString &id) const;
    Q_INVOKABLE bool install(const QString &id);
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE bool remove(const QString &id);
    Q_INVOKABLE QString sizeText(const QString &id) const;
    void warmGpu();
signals:
    void changed(); void progressChanged(); void installed(const QString &id); void failed(const QString &id, const QString &error);
private:
    struct Job {
        QString id;
        QVector<File> files;
        int index = 0;
        qint64 done = 0, total = 0;
        QPointer<QNetworkReply> reply;
        std::unique_ptr<QFile> out;
        std::unique_ptr<QCryptographicHash> hash;
        QString waitingFor;
    };
    void next(const QString &id); void finishFile(const QString &id);
    void fail(const QString &id, const QString &error); void unpackRuntime(const QString &archive);
    void unpackGpu(const QString &archive); void tick();
    QNetworkAccessManager *m_net = nullptr;
    QHash<QString, std::shared_ptr<Job>> m_jobs;
    QElapsedTimer m_lastTick;
    bool m_tickQueued = false;
};
}

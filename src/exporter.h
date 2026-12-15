#pragma once
#include "compositor.h"
#include "timelinestate.h"
#include <QJsonObject>
#include <QObject>
#include <QVariantList>
#include <atomic>
#include <memory>
#include <functional>
class QThread;
class QThreadPool;
class Exporter : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    Q_PROPERTY(QVariantList userPresets READ userPresets NOTIFY userPresetsChanged)
    Q_PROPERTY(bool c2paAvailable READ c2paAvailable CONSTANT)
    Q_PROPERTY(QString afterQueue READ afterQueue WRITE setAfterQueue NOTIFY afterQueueChanged)
    Q_PROPERTY(QString afterQueueFolder READ afterQueueFolder WRITE setAfterQueueFolder NOTIFY afterQueueChanged)
public:
    struct Preset {
        QString id;
        QString label;
        QString extension;
        QString encoder;
        bool hardware = false;
        QString kind = "video";
        QString group;
    };
    struct Settings {
        int width = 0;
        int height = 0;
        int fpsNum = 0;
        int fpsDen = 1;
        QString quality = "high";
        QString bitrateMode;
        int videoKbps = 0;
        int maxKbps = 0;
        QString profile;
        QString level;
        int keyframeDistance = 0;
        QString fieldOrder = "progressive";
        double pixelAspect = 0;
        bool maxDepth = false;
        bool maxQuality = false;
        QString colorSpace = "rec709";
        int hdrWhite = 203;
        bool hdr10 = false;
        bool hdrFrames = false;
        QString masteringDisplay = "p3";
        int masteringPeak = 1000;
        int maxCll = 1000;
        int maxFall = 400;
        bool alpha = false;
        bool alphaOnly = false;
        QString scaling = "fit";
        int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
        bool vr = false;
        QString vrLayout = "mono";
        double vrHorizontalFov = 360;
        double vrVerticalFov = 180;
        QString audioCodec;
        int audioKbps = 320;
        int sampleRate = 48000;
        int channels = 2;
        QString audioPrecedence = "bitrate";
        QString muxer;
        QString compatibility = "standard";
        QString captions = "keep";
        QString captionFormat = "srt";
        double captionFps = 0;
        bool sidecarCaptions = false;
        bool effects = true;
        QString lut;
        QString imageOverlay;
        QString imagePosition = "bottomRight";
        double imageSize = 15;
        bool imageAbsolute = false;
        int imagePixels = 0;
        double imageOpacity = 100;
        int imageOffsetX = 0, imageOffsetY = 0;
        QString nameOverlay;
        QString nameFormat = "custom";
        QString namePrefix, nameSuffix;
        QString namePosition = "bottom";
        double nameSize = 5;
        double nameOpacity = 100;
        int nameOffsetX = 0, nameOffsetY = 0;
        bool timecodeOverlay = false;
        QString timecodePosition = "bottomLeft";
        double timecodeSize = 5;
        double timecodeOpacity = 100;
        QString timecodeSource = "sequence";
        QString timecodeFormat = "timecode";
        int timecodeOffsetX = 0, timecodeOffsetY = 0;
        QString outputNameHint;
        double tuneSeconds = 0;
        bool videoLimiter = false;
        double limiterLevel = 100;
        QString toneMapping;
        bool sdrConform = false;
        double sdrBrightness = 0, sdrContrast = 0, sdrKnee = 80;
        bool loudness = false;
        double loudnessTarget = -23;
        double loudnessTolerance = 2;
        double truePeak = -2;
        QString metadata = "embed";
        QString title, author, copyright, description;
        bool markers = true;
        QString startTimecode;
        bool usePreviews = false;
        bool smartRender = true;
        bool useProxies = false;
        bool importIntoProject = false;
        bool audioDescription = true;
        bool contentCredentials = false;
        QString credentialsAuthor;
        QString credentialsCert;
        QString credentialsKey;
        bool ftp = false;
        QString ftpServer;
        int ftpPort = 21;
        QString ftpDirectory;
        QString ftpUser, ftpPassword;
        int ftpRetries = 3;
        bool ftpDeleteLocal = false;
        static Settings fromMap(const QVariantMap &map);
        QVariantMap toMap() const;
    };
    struct Job {
        SequenceSet scene;
        qint64 from = 0, to = 0;
        QString path, presetId, name;
        Settings settings; RenderOptions options;
        bool preferGpu = true;
        QString status = "waiting";
        QString message;
        qint64 startedMs = 0, elapsedMs = 0;
    };
    explicit Exporter(QObject *parent = nullptr); ~Exporter() override;
    bool running() const { return m_running; }
    double progress() const { return m_progress; }
    QString status() const { return m_status; }
    QVariantList presets() const;
    QVariantList queue() const;
    QVariantList userPresets() const;
    void setScene(const SequenceSet &scene) { m_scene = scene; }
    void setRenderOptions(const RenderOptions &options) { m_options = options; }
    void setPreferGpu(bool on) { m_preferGpu = on; }
    Q_INVOKABLE void start(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings = {});
    static QStringList encodeArguments(const Preset &preset, const Settings &settings, int pass = 0, const QString &passLog = {});
    static QString overlayText(const Settings &settings, const QString &source, const QString &output);
    static QString mediaTimecode(const QString &startTimecode, double mediaFps, double seconds, bool frames);
    static QString videoFilters(const Preset &preset, const Settings &settings, QSize output, QSize rendered, bool yuvInput = false);
    static void rgbaToNv12(const uchar *rgba, QSize size, uchar *nv12);
    static bool nv12Fits(const Preset &preset, const Settings &settings, QSize output, QSize rendered);
    static QString pixelFormat(const Preset &preset, const Settings &settings, bool encoderInput = true);
    static Preset presetById(const QString &id);
    Q_INVOKABLE QVariantMap capabilities(const QString &presetId) const { return capabilitiesOf(presetId); }
    static QVariantMap capabilitiesOf(const QString &presetId);
    Q_INVOKABLE QString summary(const QString &presetId, const QVariantMap &settings, double seconds) const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    Q_INVOKABLE QVariantMap defaultSettings() const { return Settings().toMap(); }
    Q_INVOKABLE void renderPreview(qint64 frame, const QVariantMap &settings);
    Q_INVOKABLE bool exportFrame(qint64 frame, const QString &path, const QString &presetId);
    static QString previewFolder();
    static void removePreviewFolder();
    static void sweepStalePreviewFolders();
    Q_INVOKABLE void exportFrameLater(qint64 frame, const QString &path, const QString &presetId);
    Q_INVOKABLE QString extensionFor(const QString &presetId) const;
    Q_INVOKABLE static int audioChannelLimit(const QString &codec);
    Q_INVOKABLE QString defaultPreset() const;
    static void range(const TimelineState &state, bool useInOut, const QVariantMap &settings, qint64 *from, qint64 *to);
    Q_INVOKABLE QVariantList smartRenderForecast(const QString &presetId, bool useInOut, const QVariantMap &settingsMap) const;
    static QVariantList smartRenderForecastFor(const SequenceSet &scene, const QString &presetId, qint64 from, qint64 to, const Settings &settings);
    Q_INVOKABLE void enqueue(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings, const QString &name);
    Q_INVOKABLE void startQueue();
    void enqueueScene(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                      const QVariantMap &settings, const QString &name);
    void setQueuePaused(bool paused) { m_queuePaused = paused; }
    Q_INVOKABLE void removeFromQueue(int index);
    Q_INVOKABLE void clearFinished();
    Q_INVOKABLE int addOutput(int index, const QString &presetId, const QVariantMap &settings, const QString &label = {});
    static QString encodeLogPath();
    Q_INVOKABLE QString encodeLogUrl() const;
    Q_INVOKABLE QStringList encodeLog(int lines = 200) const;
    Q_INVOKABLE void clearEncodeLog();
    static QString c2patool();
    bool c2paAvailable() const { return !c2patool().isEmpty(); }
    static bool credentialsFormat(const QString &extension);
    static QJsonObject credentialsManifest(const Settings &settings, const QString &path);
    static bool applyCredentials(const QString &path, const Settings &settings, QString *error);
    static QJsonObject readCredentials(const QString &path);
    static QStringList shutdownCommand();
    QString afterQueue() const { return m_afterQueue; }
    void setAfterQueue(const QString &action);
    QString afterQueueFolder() const { return m_afterQueueFolder; }
    void setAfterQueueFolder(const QString &folder);
    Q_INVOKABLE bool savePreset(const QString &name, const QString &presetId, const QVariantMap &settings);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE bool setPresetGroup(const QString &name, const QString &group);
    Q_INVOKABLE QString importPreset(const QString &path);
    Q_INVOKABLE bool exportPreset(const QString &name, const QString &path) const;
    static QString presetFolder();
    static QList<Preset> availablePresets();
    static QStringList gpuH264Arguments(int qp, int gop = 0);
    static bool lastRunFellBack();
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                    const RenderOptions &options, QString *renderer, const Settings &settings);
    static bool ftpUpload(const QString &path, const Settings &settings, const std::function<bool(double)> &progress, QString *error);
    static QList<QPair<QString, QString>> outputFiles(const QString &path);
    static QString rewrapSource(const SequenceSet &scene, qint64 from, qint64 to, double *startSeconds = nullptr);
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu = true,
                    const RenderOptions &options = {}, QString *renderer = nullptr) {
        return run(scene, from, to, path, presetId, progress, error, preferGpu, options, renderer, Settings());
    }
    static QString loudnessReport(const QString &path);
    static QString loudnormFilter(const Settings &settings, double integrated, double truePeak, double range);
    static QString loudnessFilter(const QString &rawAudio, const Settings &settings, double *measured = nullptr,
                                  int rate = 48000, const std::function<bool()> &keepGoing = {});
    static bool injectSpherical(const QString &path, const Settings &settings, QSize size, QString *error);
signals:
    void runningChanged(); void progressChanged(); void queueChanged(); void userPresetsChanged();
    void finished(bool ok, const QString &path, const QString &message); void importRequested(const QString &path);
    void previewReady(const QString &url); void presetsChanged();
    void frameExported(bool ok, const QString &path, const QString &error); void afterQueueChanged();
    void revealRequested(const QString &folder); void afterQueueDone(const QString &message);
private:
    static bool encode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                       const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                       const RenderOptions &options, QString *renderer, const Settings &settings);
    static int smartEncode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const Preset &preset,
                           const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                           const RenderOptions &options, QString *renderer, const Settings &settings);
    void runJob(int index); void queueEnded(); void logJob(const Job &job); SequenceSet m_scene;
    mutable QVariantList m_presetList; mutable QString m_presetListLanguage; RenderOptions m_options;
    bool m_preferGpu = true;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_cancel{false};
    std::atomic<bool> m_queuePaused{false};
    bool m_running = false;
    double m_progress = 0;
    QString m_status;
    QList<Job> m_queue;
    std::atomic<bool> m_queueRunning{false};
    int m_current = -1;
    int m_previewSerial = 0;
    std::shared_ptr<std::atomic<int>> m_previewLatest = std::make_shared<std::atomic<int>>(0);
    QThreadPool *m_previewPool = nullptr;
    QString m_afterQueue = "none";
    QString m_afterQueueFolder;
    QStringList m_queueOutputs;
};

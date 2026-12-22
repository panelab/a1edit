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

// Renders the sequence (or its In to Out range) and hands the frames and the
// mixed sound to the ffmpeg binary for encoding, writing to a hidden partial
// file that is renamed into place only when encoding succeeds.
class Exporter : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
    Q_PROPERTY(QVariantList userPresets READ userPresets NOTIFY userPresetsChanged)
    Q_PROPERTY(bool c2paAvailable READ c2paAvailable CONSTANT) // c2patool found at start
    // Media Encoder's queue end actions: "none", "openFolder", "copy" (the
    // outputs to afterQueueFolder) or "shutdown".
    Q_PROPERTY(QString afterQueue READ afterQueue WRITE setAfterQueue NOTIFY afterQueueChanged)
    Q_PROPERTY(QString afterQueueFolder READ afterQueueFolder WRITE setAfterQueueFolder NOTIFY afterQueueChanged)

public:
    struct Preset {
        QString id;
        QString label;
        QString extension;
        QString encoder;
        bool hardware = false;
        QString kind = "video"; // video, image (numbered frames in a folder), audio
        QString group;          // the Format menu's section
    };
    // What Export Settings can change from the sequence. Every field has a
    // default that keeps the plain behavior: 0 keeps the sequence's size
    // and rate, videoKbps 0 encodes by quality instead of to a bitrate.
    struct Settings {
        // Video
        int width = 0;
        int height = 0;
        int fpsNum = 0;
        int fpsDen = 1;
        QString quality = "high"; // draft, good, high, best
        QString bitrateMode;      // quality, cbr, vbr1, vbr2; empty picks by videoKbps
        int videoKbps = 0;        // target
        int maxKbps = 0;          // VBR ceiling; 0 is half again the target
        QString profile;          // per codec, empty for its default
        QString level;            // empty lets the encoder pick
        int keyframeDistance = 0; // frames between key frames, 0 for the encoder's default
        QString fieldOrder = "progressive"; // progressive, upper, lower
        double pixelAspect = 0;   // output pixel aspect; 0 follows the sequence
        bool maxDepth = false;    // render in 16 bits a channel
        bool maxQuality = false;  // render large and scale down with Lanczos
        QString colorSpace = "rec709"; // rec709, rec2020, rec2100pq, rec2100hlg
        int hdrWhite = 203;       // nits SDR white lands on in PQ and HLG
        bool hdr10 = false;       // mastering display and content light levels
        // Not a choice (not saved): the frames reach ffmpeg already as
        // colorSpace's HDR signal, because the sequence is HDR (A1 HDR
        // timelines). Set by the export itself.
        bool hdrFrames = false;
        // Not saved either: export even though an effect isn't ready and
        // would leave its clip as it is (Remove Background without its
        // model or subject; see preflight()). Asked each time.
        bool ignoreEffectProblems = false;
        QString masteringDisplay = "p3"; // p3 or rec2020 primaries
        int masteringPeak = 1000; // nits
        int maxCll = 1000;
        int maxFall = 400;
        bool alpha = false;       // keep transparency where the format can
        bool alphaOnly = false;   // the alpha channel as a gray picture
        // Source: what part of the frame, and how it fills the output.
        QString scaling = "fit";  // fit (letterbox), fill (crop), stretch
        int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0; // sequence pixels
        // VR
        bool vr = false;
        QString vrLayout = "mono"; // mono, overUnder, sideBySide
        double vrHorizontalFov = 360;
        double vrVerticalFov = 180;
        // Audio
        QString audioCodec;       // empty for the container's usual one
        int audioKbps = 320;
        int sampleRate = 48000;
        int channels = 2;         // 1 mono, 2 stereo
        QString audioPrecedence = "bitrate"; // bitrate or sampleRate
        // Multiplexer
        QString muxer;            // empty for the format's own; "none" writes separate streams
        QString compatibility = "standard"; // standard or 3gpp
        // Captions
        QString captions = "keep"; // keep (as the sequence shows them), none, burn, sidecar, embed
        QString captionFormat = "srt"; // srt, vtt, xml, scc, mcc, stl
        double captionFps = 0;    // 0 follows the output
        bool sidecarCaptions = false; // the older switch: also write an .srt
        // Effects; `effects` is the section's master switch.
        bool effects = true;
        QString lut;              // .cube file applied to the output
        QString imageOverlay;
        QString imagePosition = "bottomRight";
        double imageSize = 15;    // percent of the frame width
        // Absolute Sizing: the image `imagePixels` wide (output pixels;
        // 0 its own width) instead of a percent of the frame.
        bool imageAbsolute = false;
        int imagePixels = 0;
        double imageOpacity = 100;
        int imageOffsetX = 0, imageOffsetY = 0;
        // Text Overlay: on while nameOverlay (the Custom Text) isn't empty.
        // nameFormat picks what it shows: custom, prefixSuffix,
        // source, sourceNoExt (the topmost clip's file at each frame), output,
        // outputNoExt; the prefix and suffix go either side of it.
        QString nameOverlay;
        QString nameFormat = "custom";
        QString namePrefix, nameSuffix;
        QString namePosition = "bottom";
        double nameSize = 5;      // percent of the frame height
        double nameOpacity = 100;
        int nameOffsetX = 0, nameOffsetY = 0;
        bool timecodeOverlay = false;
        QString timecodePosition = "bottomLeft";
        double timecodeSize = 5;
        double timecodeOpacity = 100;
        // sequence, output (from the start timecode), or media (the topmost
        // clip's own source timecode)
        QString timecodeSource = "sequence";
        QString timecodeFormat = "timecode"; // timecode, or frames (a frame count)
        int timecodeOffsetX = 0, timecodeOffsetY = 0;
        // The output file name the Text Overlay shows when that differs from
        // the path written (the dialog's preview); not saved.
        QString outputNameHint;
        double tuneSeconds = 0;   // Time Tuner: the output's length, within 10% of the source
        bool videoLimiter = false;
        double limiterLevel = 100; // percent of white, 100 to 109
        // Tone Mapping: how HDR media fits an SDR export; "" keeps each
        // sequence's Auto Tone Map Media, else clip, neutral or filmic.
        QString toneMapping;
        // SDR Conform: HDR media brought down to SDR with this brightness and
        // contrast (-100..100) and soft knee (percent of white where the
        // roll-off starts).
        bool sdrConform = false;
        double sdrBrightness = 0, sdrContrast = 0, sdrKnee = 80;
        bool loudness = false;
        double loudnessTarget = -23; // LUFS
        double loudnessTolerance = 2; // LU either side left alone
        double truePeak = -2;     // dBTP
        // Metadata
        QString metadata = "embed"; // embed, sidecar, both, minimal, none
        QString title, author, copyright, description;
        bool markers = true;      // as chapters, and in the sidecar
        QString startTimecode;    // HH:MM:SS:FF, empty for none
        // General
        bool usePreviews = false;
        // Smart rendering: in ProRes and DNxHR exports, stretches that are
        // one untouched clip of the same codec, profile, size and rate have
        // their frames copied instead of encoded again.
        bool smartRender = true;
        bool useProxies = false;
        bool importIntoProject = false;
        // Audio description tracks (Track::description): left out of the
        // main mix, the full mix with them written as a second audio stream
        // flagged descriptive. Off: mixed in like any track.
        bool audioDescription = true;
        // Content Credentials (C2PA), signed by c2patool when it's on the
        // PATH or beside A1Edit: a manifest naming A1Edit (and the author,
        // when given) as the maker. Without a certificate and key of the
        // user's own, c2patool's built-in test certificate signs it, which
        // viewers show as untrusted.
        bool contentCredentials = false;
        QString credentialsAuthor;
        QString credentialsCert; // PEM certificate chain
        QString credentialsKey;  // PEM private key
        // Destinations > FTP: the finished export sent to a server as well
        // (by curl). The password is kept out of saved presets.
        bool ftp = false;
        QString ftpServer;
        int ftpPort = 21;
        QString ftpDirectory;     // under the login folder; "/..." from the root
        QString ftpUser, ftpPassword;
        int ftpRetries = 3;
        bool ftpDeleteLocal = false; // to the trash once every file is up
        static Settings fromMap(const QVariantMap &map);
        QVariantMap toMap() const;
    };

    // One export waiting in, or run from, the queue (Send to A1 Export Manager).
    struct Job {
        SequenceSet scene;
        qint64 from = 0, to = 0;
        QString path, presetId, name;
        Settings settings;
        RenderOptions options;
        bool preferGpu = true;
        QString status = "waiting"; // waiting, running, done, failed
        QString message;
        qint64 startedMs = 0, elapsedMs = 0; // wall clock, for the encode log
    };

    explicit Exporter(QObject *parent = nullptr);
    ~Exporter() override;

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
    // The ffmpeg arguments a preset encodes with, for display and tests.
    // `pass` is 1 or 2 for the two passes of VBR 2-pass, 0 otherwise.
    static QStringList encodeArguments(const Preset &preset, const Settings &settings, int pass = 0,
                                       const QString &passLog = {});
    // The video filter chain after the rendered frames, empty for none.
    // The Text Overlay's text for a frame whose topmost clip is `source`.
    static QString overlayText(const Settings &settings, const QString &source, const QString &output);
    // A media file's own timecode `seconds` into it: its start timecode
    // (empty for 00:00:00:00) counted on at its rate; `frames` gives the
    // frame number instead.
    static QString mediaTimecode(const QString &startTimecode, double mediaFps, double seconds, bool frames);
    // yuvInput: the frames come in as NV12 already (BT.709, limited range;
    // see rgbaToNv12), so the chain converts no colors.
    static QString videoFilters(const Preset &preset, const Settings &settings, QSize output, QSize rendered, bool yuvInput = false);
    // An 8-bit RGBA frame (even width and height) as NV12: BT.709, limited
    // range, each chroma sample the mean of its 2x2 block. nv12.frag does
    // the same on the GPU for exports that can go to ffmpeg as NV12 (#77).
    static void rgbaToNv12(const uchar *rgba, QSize size, uchar *nv12);
    // Whether an export may hand ffmpeg NV12 made on the GPU: 8-bit SDR
    // Rec. 709 to an NV12 or 4:2:0 encoder input, with nothing that needs the
    // RGBA frame afterwards (overlays, crop, alpha, a LUT, the limiter,
    // scaling, fields). GPU encoders only, unless A1EDIT_GPU_NV12=1 (tests).
    static bool nv12Fits(const Preset &preset, const Settings &settings, QSize output, QSize rendered);
    // An HDR frame (16-bit RGBA, already the PQ or HLG signal in Rec. 2020)
    // as 10-bit 4:2:0 planes in the narrow range, chroma sited left, made
    // on every core. ffmpeg's zscale did this on one: half of a 4K export.
    static void hdrToYuv420p10(const quint16 *rgba, QSize size, quint16 *yuv);
    // Whether HDR frames can go to ffmpeg that way: nothing in the chain
    // needs them in RGB, and the encoder takes 10-bit 4:2:0.
    static bool hdrYuvFits(const Preset &preset, const Settings &settings, QSize output, QSize rendered);
    // encoderInput false: the format the written stream decodes as, which
    // differs from the encoder's input for hardware ProRes (p210le in,
    // yuv422p10le out).
    static QString pixelFormat(const Preset &preset, const Settings &settings, bool encoderInput = true);
    static Preset presetById(const QString &id);
    // What the dialog offers for a format: profiles, levels, bitrate modes,
    // audio codecs, multiplexers and which switches apply.
    Q_INVOKABLE QVariantMap capabilities(const QString &presetId) const { return capabilitiesOf(presetId); }
    static QVariantMap capabilitiesOf(const QString &presetId);
    // What the dialog shows under the settings: size, rate, codec, estimate.
    Q_INVOKABLE QString summary(const QString &presetId, const QVariantMap &settings, double seconds) const;
    Q_INVOKABLE void cancel() { m_cancel = true; }
    // What would make this export's picture wrong before it starts: one
    // line per effect that isn't ready (effectProblems). run() refuses such
    // an export unless "ignoreEffectProblems" is set.
    Q_INVOKABLE QStringList preflight(bool useInOut, const QVariantMap &settings = {}) const;
    // Effects that would render wrong in [from, to): a matte that isn't ready
    // (bgremove::exportProblems) or an effect file missing from disk.
    static QStringList effectProblems(const SequenceSet &scene, qint64 from, qint64 to);
    Q_INVOKABLE QVariantMap defaultSettings() const { return Settings().toMap(); }
    // The output frame at sequence frame `frame` as these settings make it
    // (size, scaling, crop, overlays, LUT, limiter), rendered off the
    // interface thread; previewReady brings its file URL.
    Q_INVOKABLE void cancelPreview();
    Q_INVOKABLE void renderPreview(qint64 frame, const QVariantMap &settings);
    // Export Frame: sequence frame `frame` as one still in an image
    // sequence's format (png, jpeg, tiff, targa, bmp, dpx, exr) at `path`.
    Q_INVOKABLE bool exportFrame(qint64 frame, const QString &path, const QString &presetId);
    // The same on a worker: frameExported(ok, path, error) when it's done.
    // This process's folder for preview stills and audio previews
    // (a1edit-preview-<pid> under the temp folder: each instance its own,
    // so one never deletes another's), removed on a clean quit; a crashed
    // instance's is swept by the next start.
    static QString previewFolder();
    static void removePreviewFolder();
    static void sweepStalePreviewFolders();
    Q_INVOKABLE void exportFrameLater(qint64 frame, const QString &path, const QString &presetId);
    Q_INVOKABLE QString extensionFor(const QString &presetId) const;
    // The most channels `codec` can carry (MP3 and MPEG-1 audio 2, AC-3 5.1,
    // AAC 7.1, PCM and the rest 32): more in the mix are downmixed to that.
    Q_INVOKABLE static int audioChannelLimit(const QString &codec);
    Q_INVOKABLE QString defaultPreset() const;
    // The frames to export: the whole sequence, In to Out, or the custom
    // range in the settings ("rangeIn"/"rangeOut").
    static void range(const TimelineState &state, bool useInOut, const QVariantMap &settings, qint64 *from, qint64 *to);
    // #107: Smart-render forecast strip sharing eligibility logic with smartEncode().
    // Returns [{from, to, startTimecode, endTimecode, status ("eligible"|"encode"|"unknown"), reason}].
    Q_INVOKABLE QVariantList smartRenderForecast(const QString &presetId, bool useInOut, const QVariantMap &settingsMap) const;
    static QVariantList smartRenderForecastFor(const SequenceSet &scene, const QString &presetId, qint64 from, qint64 to, const Settings &settings);

    // The queue: Send to A1 Export Manager adds the export as it stands now.
    Q_INVOKABLE void enqueue(const QString &path, const QString &presetId, bool useInOut, const QVariantMap &settings,
                             const QString &name);
    Q_INVOKABLE void startQueue();
    // A queued export of a scene made elsewhere (Watch Folders): its frames
    // [from, to), not the open sequence.
    void enqueueScene(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                      const QVariantMap &settings, const QString &name);
    // Holds queued exports between frames (playback is running).
    void setQueuePaused(bool paused) { m_queuePaused = paused; }
    Q_INVOKABLE void removeFromQueue(int index);
    Q_INVOKABLE void clearFinished();
    // Another output of queued item `index` (Media Encoder's Add Output):
    // the same source and range with another preset, next to the first
    // output with the preset's extension. Returns the new item's index.
    Q_INVOKABLE int addOutput(int index, const QString &presetId, const QVariantMap &settings, const QString &label = {});
    // The encode log: a line per finished item (time, name, preset, output,
    // result, duration, message). Kept in the app data folder.
    static QString encodeLogPath();
    Q_INVOKABLE QString encodeLogUrl() const;
    Q_INVOKABLE QStringList encodeLog(int lines = 200) const;
    Q_INVOKABLE void clearEncodeLog();
    // Content Credentials: the c2patool found (empty: none), whether a
    // format can carry them, the manifest written for an export, and the
    // signing itself (the file at `path` replaced by the signed one).
    static QString c2patool();
    bool c2paAvailable() const { return !c2patool().isEmpty(); }
    static bool credentialsFormat(const QString &extension);
    static QJsonObject credentialsManifest(const Settings &settings, const QString &path);
    static bool applyCredentials(const QString &path, const Settings &settings, QString *error);
    // What c2patool reads back from a file (its JSON report), for tests and
    // the Output summary.
    static QJsonObject readCredentials(const QString &path);
    // What "shutdown" runs on this system.
    static QStringList shutdownCommand();
    QString afterQueue() const { return m_afterQueue; }
    void setAfterQueue(const QString &action);
    QString afterQueueFolder() const { return m_afterQueueFolder; }
    void setAfterQueueFolder(const QString &folder);

    // Export presets of the user's own: {name, presetId, settings}.
    Q_INVOKABLE bool savePreset(const QString &name, const QString &presetId, const QVariantMap &settings);
    Q_INVOKABLE bool deletePreset(const QString &name);
    // Preset Manager groups: a user preset's group ("" for none).
    Q_INVOKABLE bool setPresetGroup(const QString &name, const QString &group);
    Q_INVOKABLE QString importPreset(const QString &path); // the preset's name, or empty
    Q_INVOKABLE bool exportPreset(const QString &name, const QString &path) const;
    static QString presetFolder();

    static QList<Preset> availablePresets();
    // Synchronous; used by the worker thread and the command line.
    // `progress` gets 0..1 and returns false to cancel.
    // `renderer` gets "GPU" or "CPU" so callers can say which one ran.
    // "-c:v <encoder> ..." for a quick H.264 file from this machine's GPU
    // encoder (proxies, ingest transcodes), pixel format included; empty
    // when there is none, and the caller uses x264. `qp` is x264's CRF
    // scale; VA-API is left out (its frames need an upload filter).
    static QStringList gpuH264Arguments(int qp, int gop = 0);
    // Whether this thread's last run() finished on the software encoder
    // after its GPU encoder failed.
    static bool lastRunFellBack();
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                    const RenderOptions &options, QString *renderer, const Settings &settings);
    // Sends an export's files to the FTP destination: the file at `path`
    // with its sidecars, or the folder an export made there (a P2 card).
    static bool ftpUpload(const QString &path, const Settings &settings, const std::function<bool(double)> &progress,
                          QString *error, const QList<QPair<QString, QString>> &delivered = {});
    // The files an export at `path` wrote, as {local path, path on the server}.
    static QList<QPair<QString, QString>> outputFiles(const QString &path);
    // Match Source (Rewrap): the file whose frames [from, to) of the root
    // can be copied as they are (one untouched media clip at the sequence's
    // size and rate, in an essence MXF carries), and where in it to start.
    static QString rewrapSource(const SequenceSet &scene, qint64 from, qint64 to, double *startSeconds = nullptr);
    static bool run(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                    const std::function<bool(double)> &progress, QString *error, bool preferGpu = true,
                    const RenderOptions &options = {}, QString *renderer = nullptr)
    {
        return run(scene, from, to, path, presetId, progress, error, preferGpu, options, renderer, Settings());
    }
    // Measures a stereo 16-bit 48 kHz raw file with ffmpeg's loudnorm and
    // returns the second pass's filter, or empty when it's already within
    // tolerance (or can't be measured).
    // `keepGoing` is asked while it measures; false stops it.
    // The exported file's loudness ("-23.0 LUFS, LRA 6.1 LU, -1.9 dBTP"),
    // empty when it has no sound.
    static QString loudnessReport(const QString &path);
    // The two-pass loudnorm filter for a mix measured in-process (empty when
    // it's silent or already within tolerance of the target).
    static QString loudnormFilter(const Settings &settings, double integrated, double truePeak, double range);
    static QString loudnessFilter(const QString &rawAudio, const Settings &settings, double *measured = nullptr,
                                  int rate = 48000, const std::function<bool()> &keepGoing = {});
    // Marks an MP4/MOV's video track as 360° video (Spherical Video V1).
    static bool injectSpherical(const QString &path, const Settings &settings, QSize size, QString *error);

signals:
    void runningChanged();
    void progressChanged();
    void queueChanged();
    void userPresetsChanged();
    void finished(bool ok, const QString &path, const QString &message);
    // An export asked to land in the Project panel when done.
    void importRequested(const QString &path);
    void previewReady(const QString &url);
    void previewFailed();
    void presetsChanged();
    void frameExported(bool ok, const QString &path, const QString &error);
    void afterQueueChanged();
    // The queue ended and its end action wants a folder shown.
    void revealRequested(const QString &folder);
    // The end action ran: what it did, for a toast.
    void afterQueueDone(const QString &message);

private:
    // run() without the destinations: the render and encode alone.
    static bool encode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const QString &presetId,
                       const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                       const RenderOptions &options, QString *renderer, const Settings &settings);
    // 1 done, 0 failed, -1 nothing to pass through (encode as usual).
    static int smartEncode(const SequenceSet &scene, qint64 from, qint64 to, const QString &path, const Preset &preset,
                           const std::function<bool(double)> &progress, QString *error, bool preferGpu,
                           const RenderOptions &options, QString *renderer, const Settings &settings);
    void runJob(int index);
    void queueEnded();
    void logJob(const Job &job);

    SequenceSet m_scene;
    mutable QVariantList m_presetList; // presets(), per language
    mutable QString m_presetListLanguage;
    RenderOptions m_options;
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
    // The newest preview serial, read by the preview worker so a stale
    // render stops at its next progress check.
    std::shared_ptr<std::atomic<int>> m_previewLatest = std::make_shared<std::atomic<int>>(0);
    QThreadPool *m_previewPool = nullptr; // one preview render at a time
    QString m_afterQueue = "none";
    QString m_afterQueueFolder;
    QStringList m_queueOutputs; // written by this run of the queue
};

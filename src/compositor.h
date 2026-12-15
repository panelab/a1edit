#pragma once
#include "colorlut.h"
#include "fx_stylize.h"
#include "layerfx.h"
#include "timelinestate.h"
#include "transitions.h"
#include "videodecoder.h"
#include <array>
#include <QColor>
#include <QGradient>
#include <QPen>
#include <QHash>
#include <QImage>
#include <QMarginsF>
#include <QPointF>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <QSizeF>
#include <QVector>
#include <map>
#include <memory>
#include <unordered_map>
class AudioDecoder;
class AudioFx;
struct FrameLayers;
struct ColorParams {
    bool active = false;
    float exposure = 0, contrast = 0, highlights = 0, shadows = 0;
    float whites = 0, blacks = 0, temperature = 0, tint = 0;
    float saturation = 100, vibrance = 0, bw = 0, invert = 0;
    float tintAmount = 0;
    QColor tintBlack = Qt::black, tintWhite = Qt::white;
    float brightness = 0, gamma = 1, vignette = 0, vignetteMid = 0.5f, vignetteFeather = 0.5f;
    float vignetteRound = 0;
    float styleVig = 0, styleVigX = 0.5f, styleVigY = 0.5f, styleVigAngle = 0, styleVigAspect = 0;
    float styleVigSize = 0.5f, styleVigFeather = 0.5f, styleVigRound = 0, styleVigColor = 0, styleVigSoftness = 0.5f, styleVigOpacity = 1;
    float hdrWhite = 0, hdrSpecular = 0;
    float hdrPeak = 0;
    std::shared_ptr<const ColorLut> lut;
};
void gradeColor(float &r, float &g, float &b, const ColorParams &c);
float colorVignette(float u, float v, const ColorParams &c, float aspect);
struct SourceParams {
    float sharpen = 0;
    float mosaicX = 0, mosaicY = 0;
    bool flipH = false, flipV = false;
    bool key = false;
    QColor keyColor = QColor(0, 177, 64);
    float keyTolerance = 0.3f, keySoftness = 0.12f, keySpill = 0.5f;
    bool mirror = false;
    float mirrorX = 0.5f, mirrorY = 0.5f, mirrorAngle = 0;
    float noise = 0;
    bool noiseColor = false;
    float noiseSeed = 0;
    float lens = 0;
    float unsharpAmount = 0, unsharpRadius = 1, unsharpThreshold = 0;
    int fields = 0;
    bool active() const {
        return sharpen != 0 || mosaicX > 0 || flipH || flipV || key || mirror || noise > 0 || lens != 0 || unsharpAmount != 0 || fields > 0;
    }
};
struct Layer {
    enum Kind { Frame, Image, Solid, Nested, Transition };
    Kind kind = Image; VideoFramePtr frame;
    QImage image;
    QColor solid;
    std::shared_ptr<FrameLayers> nested;
    QSizeF size;
    QPointF center;
    QPointF anchor;
    double rotation = 0;
    double opacity = 1;
    int blend = 0;
    ColorParams color; SourceParams source; hdr::ToneMap toneMap;
    QMarginsF crop;
    int maskShape = 0;
    QRectF maskRect;
    double maskFeather = 0;
    double maskExpansion = 0;
    bool maskInvert = false;
    double maskOpacity = 1;
    double maskRotation = 0;
    double maskRoundness = 0;
    QVector<QPointF> maskPoints;
    QVector<QPointF> maskHandles;
    std::vector<layerfx::Pass::Mask> maskMore;
    using ColorMask = layerfx::Pass::Mask;
    ColorMask colorMask;
    struct KeyRefine {
        bool active = false;
        ColorParams without, inside, key;
        float denoise = 0, blur = 0;
        int preview = 0;
    } keyRefine;
    double blur = 0;
    double blurAngle = -1;
    std::shared_ptr<FrameLayers> matte;
    bool matteLuma = false;
    bool matteInvert = false;
    double pad = 0;
    bool silhouette = false;
    QColor silhouetteColor = Qt::black;
    QVector<StyleOp> styles;
    QVector<layerfx::Pass> fx;
    std::shared_ptr<FrameLayers> from, to;
    transitions::Params transition;
    struct Sample {
        QPointF offset;
        double scaleX = 1, scaleY = 1;
        double rotation = 0;
        QPointF anchorOffset;
    };
    QVector<Sample> motionSamples;
};
struct FrameLayers {
    QVector<Layer> layers;
    qint64 frame = -1;
    int width = 1920;
    int height = 1080;
    quint64 generation = 0;
    double scale = 0;
    bool transparent = false;
    bool linear = false;
    int working = 0;
    int output = 0;
    hdr::ToneMap toneMap;
    std::shared_ptr<FrameLayers> before;
};
struct RenderOptions {
    bool hardwareDecode = true;
    bool useProxies = false;
    bool fitToFrame = true;
    int maxDecoders = 10;
    bool usePreviews = false;
    bool backgroundJobs = false;
    std::optional<hdr::ToneMap> toneMap;
    int motionBlurCap = 0;
    bool draft = false;
    bool paused = false;
    bool layoutOnly = false;
    bool operator==(const RenderOptions &) const = default;
};
struct MediaJob;
class PrerollInbox {
public:
    static constexpr size_t kMaxReady = 4;
    struct Ready {
        qint64 key = 0;
        QString path;
        std::unique_ptr<VideoDecoder> decoder;
        quint64 epoch = 0;
    };
    quint64 generation() const { return m_generation.load(std::memory_order_relaxed); }
    void setGeneration(quint64 generation);
    bool begin(quint64 generation, qint64 key);
    void finish(quint64 generation, qint64 key, std::vector<Ready> made);
    std::unique_ptr<VideoDecoder> take(qint64 key, const QString &path, quint64 *epoch);
    bool empty() const { return m_count.load(std::memory_order_relaxed) == 0; }
private:
    std::mutex m_mutex;
    std::condition_variable m_done;
    std::atomic<quint64> m_generation{0};
    std::atomic<int> m_count{0};
    std::map<qint64, quint64> m_pending;
    std::deque<Ready> m_ready;
    void recount() { m_count.store(int(m_pending.size() + m_ready.size()), std::memory_order_relaxed); }
};
int shutterSamples(double sourceFps, double sequenceFps, double speed, double angle);
class Compositor {
public:
    explicit Compositor(RenderOptions options = {}); ~Compositor(); FrameLayers layers(const SequenceSet &set, qint64 frame, double scale);
    FrameLayers layers(const TimelineState &state, qint64 frame, double scale);
    void mixAudio(const SequenceSet &set, qint64 startSample, int frames, float *out, QVector<float> *trackPeaks = nullptr, int channels = 2);
    static int mixChannels(const SequenceSettings &settings);
    int masterChannels() const { return m_masterChannels; }
    float masterPeak(int channel) const { return channel >= 0 && channel < int(m_masterPeaks.size()) ? m_masterPeaks[size_t(channel)] : 0.0f; }
    void mixAudio(const TimelineState &state, qint64 startSample, int frames, float *out);
    static QImage offlineImage(const QString &name, QSize size);
    static QImage barsImage(QSize size);
    static QImage hdBarsImage(QSize size);
    struct LeaderStyle {
        QColor wipe{150, 150, 150}, background{70, 70, 70}, line{235, 235, 235}, target{235, 235, 235}, numeral{255, 255, 255};
        static LeaderStyle from(const QVariantMap &item);
    };
    static QImage leaderImage(QSize size, double seconds, double fps, double total, const LeaderStyle &style);
    static QImage leaderImage(QSize size, double seconds, double fps) { return leaderImage(size, seconds, fps, 8, LeaderStyle()); }
    static QImage captionImage(const QString &text, QSize size);
    static QImage captionImage(const QString &text, QSize size, const CaptionStyle &style, QRectF safe = {});
    static QImage renderTitle(const Effect &text, double time, double scale, QSizeF *size);
    static QImage renderGraphic(const QVector<Effect> &effects, double time, double scale, QSize frame, double fps = 0);
    static QRectF layerBox(const Effect &layer, double time);
    static QRectF layerFrameRect(const Effect &layer, double time);
    static QVector<Effect> pinLayers(const QVector<Effect> &layers, double time, QSizeF frame);
    static QRectF graphicBounds(const QVector<Effect> &layers, double time, QSizeF frame);
    static QPointF rollOffset(const Clip &clip, double framesIn, double time, QSizeF frame);
    static double rollDistance(const Clip &clip, double time, QSizeF frame);
    static QImage flatten(const FrameLayers &frame, QSize size);
    static QImage flattenHdr(const FrameLayers &frame, QSize size);
    static void grade(QImage &image, const ColorParams &color);
    void setOptions(const RenderOptions &options) { m_options = options; }
    void setPreroll(std::shared_ptr<PrerollInbox> inbox) { m_preroll = std::move(inbox); }
    static void preroll(const SequenceSet &scene, int clipId, qint64 frame, double scale, RenderOptions options, PrerollInbox &inbox, quint64 generation);
    static QString proxyPathFor(const QString &path);
    static void setCacheDirectory(const QString &directory);
    static QString cacheDirectoryPath();
    static void setForcedOffline(const QSet<QString> &paths);
    static bool forcedOffline(const QString &path);
    static void fileChanged(const QString &path);
    static void flushFrames();
    enum Badge { BadgeAccelerated = 1, Badge32 = 2, BadgeYuv = 4 };
    static int effectBadges(const QString &type);
    struct MediaSource {
        QString path;
        double flowFactor = 0;
        QString stabilizing;
        QString blurring;
        bool blurred = false;
    };
    static MediaSource mediaSource(const TimelineState &state, const Clip &clip, QVector<MediaJob> *missing = nullptr);
    static QVector<MediaJob> missingJobs(const SequenceSet &scene, qint64 from, qint64 to);
private:
    hdr::ToneMap toneMapFor(const TimelineState &state) const;
    void build(const SequenceSet &set, int sequenceId, qint64 frame, double scale, int depth, FrameLayers *out, int onlyTrack = -1, bool matteSource = false);
    QImage banner(const QString &text, QSize size);
    void mix(const SequenceSet &set, int sequenceId, qint64 startSample, int frames, float *out, QVector<float> *trackPeaks, int depth, int outChannels = 2);
    void readClipAudio(const SequenceSet &set, int sequenceId, const TimelineState &state, const Clip &clip, double sourceSample, int frames, float *out, int depth);
    VideoDecoder *video(qint64 key, const QString &path); AudioDecoder *audio(qint64 key, const QString &path, int channels = 2, bool raw = false);
    static double posterizeTime(const TimelineState &state, const Clip &clip, double frame);
    bool echo(const TimelineState &state, int sequenceId, const Clip &clip, const QString &mediaPath, double frame, Layer *layer);
    static void burnIns(const TimelineState &state, const Clip &clip, double frame, double time, double scale, const Layer &layer, QVector<Layer> *out);
    static bool radialShadow(const Clip &clip, double time, double motionScale, const Layer &layer, QSizeF frame, QVector<Layer> *out);
    struct EchoCache {
        std::map<qint64, VideoFramePtr> frames;
        quint64 used = 0;
    };
    std::unordered_map<qint64, EchoCache> m_echoFrames;
    void trim(quint64 keepAfter);
    struct VideoEntry { std::unique_ptr<VideoDecoder> decoder; QString path; quint64 used = 0; quint64 epoch = 0; };
    struct AudioEntry { std::unique_ptr<AudioDecoder> decoder; QString path; quint64 used = 0; quint64 epoch = 0; };
    static bool stale(const QString &path, quint64 *epoch);
    std::unordered_map<qint64, VideoEntry> m_video;
    std::unordered_map<qint64, AudioEntry> m_audio;
    struct FxEntry { std::unique_ptr<AudioFx> fx; qint64 nextSample = -1; };
    std::unordered_map<qint64, FxEntry> m_audioFx;
    QHash<QString, std::shared_ptr<class AudioDecoder>> m_frozen;
    std::unordered_map<qint64, float> m_lfeState;
    int m_masterChannels = 2;
    std::array<float, 8> m_masterPeaks{};
    int m_rate = TimelineState::defaultSampleRate;
    struct MixPlan {
        QVector<Clip> clips;
        QVector<Track> tracks;
        int rate = 0;
        struct Entry { int index; qint64 from, to; int latency; };
        QVector<Entry> entries;
    };
    QHash<int, MixPlan> m_mixPlans;
    const MixPlan &mixPlan(const TimelineState &state, int sequenceId);
    qint64 toSamples(const TimelineState &state, qint64 frames) const { return frames * m_rate * state.fpsDen / state.fpsNum; }
    RenderOptions m_options; quint64 m_tick = 0;
    std::shared_ptr<PrerollInbox> m_preroll;
    int m_onlyClip = -1;
    QHash<quint64, int> m_stretchShifts;
    QHash<quint64, QVector<double>> m_stretchOnsets;
    struct TitleCache { QString key; QImage image; QSizeF size; QRectF box; bool boxed = false; QVector<Effect> effects; double scale = 0; QString timeKey; quint64 used = 0; };
    std::unordered_map<qint64, TitleCache> m_titles;
    struct StyledCache {
        int sequenceId = -1;
        SequenceSet original, styled;
    };
    StyledCache m_styled;
    struct CaptionCache {
        QString key; QImage image; int top = -1, bottom = -1;
        QVector<Caption> captions; QVector<CaptionStyle> styles; QVector<CaptionTrack> tracks;
        int id = -1, width = -1, height = -1; bool moving = false; qint64 offset = 0;
    };
    QVector<CaptionCache> m_captions;
    QString m_bannerKey;
    QImage m_bannerImage;
};
QGradientStops gradientStops(const QString &stops, const QColor &start, const QColor &end);
void styleStroke(QPen &pen, const Effect &e, double time);
struct ClipSpan {
    qint64 from = 0;
    qint64 to = 0;
    bool active(double frame) const { return frame >= from && frame < to; }
};
ClipSpan clipSpan(const TimelineState &state, const Clip &clip);
struct EdgeState {
    double opacity = 1;
    double dip = 0;
    QColor dipColor = Qt::black;
    double zoom = 1;
    double hold = -1;
    double morph = -1;
};
EdgeState edgeState(const TimelineState &state, const Clip &clip, double frame, bool audio);
bool morphCutJob(const TimelineState &state, const Clip &clip, MediaJob *job);
bool pixelBlurJob(const TimelineState &state, const Clip &clip, const QString &source, MediaJob *job);
QSet<QString> pixelBlurOwners(const SequenceSet &scene);
inline const QString kPixelBlurOwner = QStringLiteral("pixelblur|");
double clipStrength(const TimelineState &state, const Clip &clip, double frame, bool audio);
inline double dbToGain(double db) { return db <= -95.9 ? 0.0 : std::pow(10.0, db / 20.0); }

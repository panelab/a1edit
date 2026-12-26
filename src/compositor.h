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
#include <QVarLengthArray>
#include <QVector>
#include <map>
#include <memory>
#include <unordered_map>

class AudioDecoder;
class AudioFx;
struct FrameLayers;

// Color Studio, Black & White, Tint and Invert, folded into one set of
// numbers that the GPU shader and the CPU fallback apply the same way.
struct ColorParams {
    bool active = false;
    float exposure = 0, contrast = 0, highlights = 0, shadows = 0;
    float whites = 0, blacks = 0, temperature = 0, tint = 0;
    float saturation = 100, vibrance = 0, bw = 0, invert = 0;
    float tintAmount = 0;
    QColor tintBlack = Qt::black, tintWhite = Qt::white;
    float brightness = 0, gamma = 1, vignette = 0, vignetteMid = 0.5f, vignetteFeather = 0.5f;
    float vignetteRound = 0; // Lumetri Roundness: -1 squarer, 0 the frame's oval, 1 a circle
    // Color Mode's Style Vignette: amount (-1 toward the color, + toward
    // its opposite), center (frame fractions), angle (radians), aspect
    // (-1..1), size, feather, roundness (-1 squarer, 1 a circle in pixels),
    // color (0 black, 1 white), softness and opacity (0..1).
    float styleVig = 0, styleVigX = 0.5f, styleVigY = 0.5f, styleVigAngle = 0, styleVigAspect = 0;
    float styleVigSize = 0.5f, styleVigFeather = 0.5f, styleVigRound = 0, styleVigColor = 0, styleVigSoftness = 0.5f,
          styleVigOpacity = 1;
    // HDR sequences: Lumetri's HDR White (nits Basic Correction calls white;
    // 0 without Lumetri: graphics white) and HDR Specular (-100..100).
    float hdrWhite = 0, hdrSpecular = 0;
    float hdrPeak = 0; // the brightest the highlights roll off to, in nits (0: no ceiling)
    // Lumetri's Creative, Curves, Wheels and HSL Secondary, applied after
    // the numbers above.
    std::shared_ptr<const ColorLut> lut;
};

// The numbers above (not the table) on one color, as the shader does them:
// for writing a grade out as a .cube.
void gradeColor(float &r, float &g, float &b, const ColorParams &c);
// The same on `n` pixels, a channel per array: several at a time.
void gradeColors(float *r, float *g, float *b, int n, const ColorParams &c);
// Lumetri's vignette at (u, v) in 0..1 of the picture: what to scale it by.
float colorVignette(float u, float v, const ColorParams &c, float aspect);

// Per-pixel work on a layer's source besides color: sharpening, mosaic,
// flips and chroma keying.
struct SourceParams {
    float sharpen = 0;
    float mosaicX = 0, mosaicY = 0;
    bool flipH = false, flipV = false;
    bool key = false;
    QColor keyColor = QColor(0, 177, 64);
    float keyTolerance = 0.3f, keySoftness = 0.12f, keySpill = 0.5f;
    bool mirror = false;
    float mirrorX = 0.5f, mirrorY = 0.5f, mirrorAngle = 0; // uv and radians
    float noise = 0;        // 0..1
    bool noiseColor = false;
    float noiseSeed = 0;
    float lens = 0;         // curvature, -1..1
    // Unsharp Mask: amount as a fraction (0.5 is 50%), radius in source
    // pixels, threshold as a fraction of full scale.
    float unsharpAmount = 0, unsharpRadius = 1, unsharpThreshold = 0;
    // Field Options: 1 deinterlace keeping the upper field, 2 keeping the
    // lower one, 3 flicker removal (a vertical [1 2 1] filter).
    int fields = 0;
    bool active() const
    {
        return sharpen != 0 || mosaicX > 0 || flipH || flipV || key || mirror || noise > 0 || lens != 0 || unsharpAmount != 0 || fields > 0;
    }
};

// One picture on screen, in sequence space (pixels of the sequence frame,
// origin top-left), plus what to do to it on the way.
struct Layer {
    enum Kind { Frame, Image, Solid, Nested, Transition };
    Kind kind = Image;
    VideoFramePtr frame;                  // Frame: decoded planes
    QImage image;                         // Image: titles, offline slates (premultiplied)
    QColor solid;                         // Solid: dips to black or white
    std::shared_ptr<FrameLayers> nested;  // Nested: a sequence inside this one
    QSizeF size;                          // shown size
    QPointF center;
    QPointF anchor;                       // offset of the rotation point from the center
    double rotation = 0;
    double opacity = 1;
    int blend = 0;                        // effects::Blend
    ColorParams color;
    SourceParams source;
    hdr::ToneMap toneMap;                 // how an HDR frame fits the SDR sequence
    QMarginsF crop;                       // fractions of each side, 0..1
    // Opacity mask in the layer's own space: shape 1 ellipse, 2 rectangle;
    // center and size as fractions of the layer; feather and expansion in
    // layer pixels.
    int maskShape = 0;
    QRectF maskRect;
    double maskFeather = 0;
    double maskExpansion = 0;
    bool maskInvert = false;
    double maskOpacity = 1;               // how much of the masked area shows
    double maskRotation = 0;              // degrees, about the mask's center
    double maskRoundness = 0;             // Rounded Corners radius, layer pixels
    QVector<QPointF> maskPoints;          // polygon and path points, relative to the mask's box
    QVector<QPointF> maskHandles;         // their pen Bezier handles (two per point), or none
    // Opacity's other masks (Mask (2), (3)...), added to the one above.
    std::vector<layerfx::Pass::Mask> maskMore;
    // A Color Studio mask: the grade only inside it, with its other masks.
    using ColorMask = layerfx::Pass::Mask;
    ColorMask colorMask;
    // HSL Secondary's Refine: the secondary's key made a picture, denoised
    // and blurred, mixing the grade without the secondary (`without`) into
    // one with its correction everywhere (`inside`). `key` grades to the key
    // in gray; `preview` is the key preview to show on the result. Built
    // into an Image layer before drawing, so both renderers agree.
    struct KeyRefine {
        bool active = false;
        ColorParams without, inside, key;
        float denoise = 0, blur = 0; // 0..1
        int preview = 0;
    } keyRefine;
    double blur = 0;                      // radius in sequence pixels
    double blurAngle = -1;                // degrees for a directional blur; -1 blurs every way
    // How many of the `fx` passes run before the blur: a blur placed after
    // Particles blurs the particles too.
    int blurAfter = 0;
    // Track Matte Key: another track's picture in sequence space (drawn on
    // transparency); its alpha or luma sets how much of this layer shows.
    std::shared_ptr<FrameLayers> matte;
    bool matteLuma = false;
    bool matteInvert = false;
    // Room around the layer in layer pixels, so a blur can spread past its
    // edges (a drop shadow's softness).
    double pad = 0;
    // Drawn as its shape in one color: a drop shadow.
    bool silhouette = false;
    QColor silhouetteColor = Qt::black;
    // Stylize passes over the picture after its grade (fx_stylize.h).
    QVector<StyleOp> styles;
    // Distortions, generators, keys and lights over the finished layer
    // picture, in the clip's effect order (layerfx.h).
    QVector<layerfx::Pass> fx;
    // Transition: the outgoing and incoming clips, each drawn alone on
    // transparency the size of the frame, mixed as `transition` says.
    std::shared_ptr<FrameLayers> from, to;
    transitions::Params transition;
    // Motion blur (motionblur.h): where the layer stood at moments across
    // the shutter, relative to where it stands now, so a copy moved
    // elsewhere (a drop shadow) blurs the same way. When there are any, the
    // renderers average the picture drawn at each instead of drawing it once.
    struct Sample {
        QPointF offset;              // added to center
        double scaleX = 1, scaleY = 1; // factors on size
        double rotation = 0;         // degrees added
        QPointF anchorOffset;        // added to anchor
    };
    QVector<Sample> motionSamples;
    // Layers of one frame with the same number (not 0) show one picture in
    // different places (Motion Tile's copies): the software renderer makes
    // it once.
    int samePicture = 0;
};

struct FrameLayers {
    QVector<Layer> layers;
    qint64 frame = -1;
    int width = 1920;
    int height = 1080;
    quint64 generation = 0;
    double scale = 0; // the preview scale it was made at (Player)
    bool transparent = false; // no black under the layers (a track matte)
    // Composite in Linear Color: the layers mix in linear light (the GPU
    // renderer; the software one mixes as they are).
    bool linear = false;
    // The sequence's working space (A1 HDR timelines): 0 Rec. 709, or the
    // HDR transfer its layers composite in (VideoFrame::Pq, Hlg), with
    // Rec. 2020 primaries and SDR white at HDR Graphics White. The GPU
    // renderer converts every source into it and the result to `output`:
    // 0 SDR for the monitors (tone-mapped by toneMap), or an HDR transfer
    // for an HDR export. The software renderer composites in it too, in 16
    // bits (Compositor::flattenHdr, A1 147).
    int working = 0;
    int output = 0;
    hdr::ToneMap toneMap;
    // Before/After compare (Player): the same frame with the compared
    // effects off, set only while the monitor compares.
    std::shared_ptr<FrameLayers> before;
};

struct RenderOptions {
    bool hardwareDecode = true;
    bool useProxies = false;
    bool fitToFrame = true;
    int maxDecoders = 10;
    bool usePreviews = false; // play rendered previews where they're current
    // Queue Warp Stabilizer and Optical Flow renders that are missing and
    // banner clips still being analyzed (the monitors). Export runs them
    // first instead.
    bool backgroundJobs = false;
    // Export > Tone Mapping and SDR Conform: replaces each sequence's own
    // tone mapping for HDR media.
    std::optional<hdr::ToneMap> toneMap;
    // Motion blur samples a layer at most this many times per frame; 0
    // leaves it to the sequence's settings. The monitors lower it while
    // scrubbing so a drag stays responsive.
    int motionBlurCap = 0;
    // Scrubbing: decoders show the nearest keyframe instead of decoding a
    // long way to the exact frame (VideoDecoder::setDraft).
    bool draft = false;
    // Not playing: decoders prefer software, far quicker to seek (VideoDecoder::setPreferSoftware).
    bool paused = false;
    // Where the layers sit, not their pixels (Timeline::layerGeometry): a
    // media clip whose display size is known from probing is placed
    // without decoding its frame, as an Image layer with no image.
    bool layoutOnly = false;
    bool operator==(const RenderOptions &) const = default;
};

struct MediaJob;

// Playback pre-roll (Player): decoders for clips about to appear, opened on
// a worker and decoded from the keyframe up to their first frame, then
// adopted by the render thread's compositor instead of seeking there. A
// razor cut into a 250-frame GOP cost 384 ms on the transition's first
// frame (about 14 frames held). Everything is tagged with the Player's
// generation: a seek, stop or edit moves it on and drops what was made.
class PrerollInbox {
public:
    // Ready decoders kept at most (a decoder holds its codec's frame pool:
    // tens of MB for 4K); the oldest go first.
    static constexpr size_t kMaxReady = 4;
    struct Ready {
        qint64 key = 0;
        QString path;
        std::unique_ptr<VideoDecoder> decoder;
        quint64 epoch = 0;
    };
    quint64 generation() const { return m_generation.load(std::memory_order_relaxed); }
    // Drops everything made for another generation (render thread, cheap
    // when it is the same).
    void setGeneration(quint64 generation);
    // A worker starts on `key`; false when its generation is gone.
    bool begin(quint64 generation, qint64 key);
    void finish(quint64 generation, qint64 key, std::vector<Ready> made);
    // The pre-rolled decoder for `key` reading `path`, waiting (up to a
    // second) for one a worker is still making: it is further along than a
    // decoder started now would be.
    std::unique_ptr<VideoDecoder> take(qint64 key, const QString &path, quint64 *epoch);
    // One atomic read: nothing pending or ready.
    bool empty() const { return m_count.load(std::memory_order_relaxed) == 0; }

private:
    std::mutex m_mutex;
    std::condition_variable m_done;
    std::atomic<quint64> m_generation{0};
    std::atomic<int> m_count{0};
    std::map<qint64, quint64> m_pending; // key -> generation
    std::deque<Ready> m_ready;
    void recount() { m_count.store(int(m_pending.size() + m_ready.size()), std::memory_order_relaxed); }
};

// Shutter Emulation (Time Interpolation): how many source frames a frame of
// the sequence averages. A source at `sourceFps` played at `speed` in a
// sequence at `sequenceFps` brings that many frames per sequence frame; the
// shutter, open `angle` degrees of the frame, catches that fraction of them
// (120 fps in 24 at 180 degrees: 2.5, so 3). 1 when there are under 1.5 a
// frame (then nothing to average); at most 16.
int shutterSamples(double sourceFps, double sequenceFps, double speed, double angle);

// Turns sequences into layer lists and mixed sound. Holds decoders keyed by
// clip, so each clip reads its media sequentially. Not thread safe: every
// thread that renders owns its own Compositor.
class Compositor {
public:
    explicit Compositor(RenderOptions options = {});
    ~Compositor();

    // `scale` is output pixels per sequence pixel (1 for export, less for a
    // small monitor); titles and fallbacks are drawn at that size.
    FrameLayers layers(const SequenceSet &set, qint64 frame, double scale);
    FrameLayers layers(const TimelineState &state, qint64 frame, double scale);

    // Mixes `frames` frames of `channels` channels each from `startSample`.
    // `trackPeaks`, if given, gets each audio track's peak (by track index)
    // for the mixer's meters. A 5.1 sequence mixes L, R, C, LFE, Ls, Rs and a
    // Multichannel one its own count (mixChannels); asked for stereo, either
    // folds down, so playback and stereo exports hear the whole mix.
    void mixAudio(const SequenceSet &set, qint64 startSample, int frames, float *out,
                  QVector<float> *trackPeaks = nullptr, int channels = 2);
    // The channels a sequence mixes to: 2, 6 for 5.1, or Multichannel's count.
    static int mixChannels(const SequenceSettings &settings);
    // The Mix's width on the last mixAudio call and each channel's peak
    // there, before any fold to fewer channels: the 5.1 meters.
    int masterChannels() const { return m_masterChannels; }
    float masterPeak(int channel) const { return channel >= 0 && channel < int(m_masterPeaks.size()) ? m_masterPeaks[size_t(channel)] : 0.0f; }
    void mixAudio(const TimelineState &state, qint64 startSample, int frames, float *out);

    static QImage offlineImage(const QString &name, QSize size);
    static QImage barsImage(QSize size);
    // HD Bars and Tone: the ARIB / SMPTE RP 219 pattern.
    static QImage hdBarsImage(QSize size);
    // Universal Counting Leader: 8 down to 2, a second each, with the
    // sweep; the "2" shows for one frame with the 2-pop (two seconds before
    // the end of `total`), then black. Before the 8, the target alone.
    // Colors come from the leader's New Item settings (Clip::item).
    struct LeaderStyle {
        QColor wipe{150, 150, 150}, background{70, 70, 70}, line{235, 235, 235}, target{235, 235, 235}, numeral{255, 255, 255};
        static LeaderStyle from(const QVariantMap &item);
    };
    static QImage leaderImage(QSize size, double seconds, double fps, double total, const LeaderStyle &style);
    static QImage leaderImage(QSize size, double seconds, double fps) { return leaderImage(size, seconds, fps, 8, LeaderStyle()); }
    // A caption as Premiere burns it in: white text on a dark box, centered
    // near the bottom.
    static QImage captionImage(const QString &text, QSize size);
    // `safe` (fractions of the frame): the track standard's caption area.
    static QImage captionImage(const QString &text, QSize size, const CaptionStyle &style, QRectF safe = {});
    static QImage renderTitle(const Effect &text, double time, double scale, QSizeF *size);
    // A graphic's layers (text and shapes, back to front) drawn into one
    // frame-sized image at `scale`.
    static QImage renderGraphic(const QVector<Effect> &effects, double time, double scale, QSize frame, double fps = 0);
    // A graphic layer's box in its own space, centered on its position:
    // the text's lines or the shape, before the layer's scale and rotation.
    static QRectF layerBox(const Effect &layer, double time);
    // A layer's box in the frame, centred on the frame's middle, before the
    // clip's Motion.
    static QRectF layerFrameRect(const Effect &layer, double time);
    // Responsive Design - Position: the layers as they stand at time with
    // each pinned layer moved (and a pinned shape stretched) to keep its
    // pinned edges where they were from its parent, the video frame or
    // another layer. Values come back as still ones for that time.
    static QVector<Effect> pinLayers(const QVector<Effect> &layers, double time, QSizeF frame);
    // The box a graphic's layers cover (after Spacer and pins), in frame
    // pixels around the frame's center; null when nothing shows.
    static QRectF graphicBounds(const QVector<Effect> &layers, double time, QSizeF frame);
    // Where Roll/Crawl puts a graphic at `frame` (sequence frames into the
    // clip): an offset in sequence pixels.
    static QPointF rollOffset(const Clip &clip, double framesIn, double time, QSizeF frame);
    // How far the roll travels from start to end, in sequence pixels (0
    // with no roll or nothing to roll).
    static double rollDistance(const Clip &clip, double time, QSizeF frame);

    // Software rendering of a layer list, for machines without a usable GPU
    // and for thumbnails of nested sequences.
    static QImage flatten(const FrameLayers &frame, QSize size);
    // An HDR sequence's frame in its working space, 16 bits a channel
    // (Format_RGBA64_Premultiplied, A1 147); flatten() tone-maps it to SDR.
    static QImage flattenHdr(const FrameLayers &frame, QSize size);
    static void grade(QImage &image, const ColorParams &color);
    // grade() at 16 bits a channel, for 16-bit exports: the image becomes
    // Format_RGBA64_Premultiplied.
    static void gradeDeep(QImage &image, const ColorParams &color);

    void setOptions(const RenderOptions &options) { m_options = options; }
    // Releases every open video/audio decoder (and its scrub cache) and
    // per-sequence caches: called when closing or switching projects.
    void clearDecoders();
    int openVideoDecoders() const { return int(m_video.size()); }
    // Playback pre-roll: video() adopts the decoders `inbox` holds.
    void setPreroll(std::shared_ptr<PrerollInbox> inbox) { m_preroll = std::move(inbox); }
    // On a worker: opens the decoders root clip `clipId` draws with at
    // `frame` and decodes them up to it, into `inbox`.
    static void preroll(const SequenceSet &scene, int clipId, qint64 frame, double scale, RenderOptions options,
                        PrerollInbox &inbox, quint64 generation);
    static QString proxyPathFor(const QString &path);
    static void setCacheDirectory(const QString &directory);
    static QString cacheDirectoryPath();
    // Media made offline in the project: drawn as offline, silent.
    static void setForcedOffline(const QSet<QString> &paths);
    static bool forcedOffline(const QString &path);
    // A file was rewritten in place (Edit in Audio Editor saved it): every
    // compositor opens it again on its next use.
    static void fileChanged(const QString &path);
    // Every open decoder reopens: frames already decoded used old settings.
    static void flushFrames();
    // Thread-safe cached check for whether a font family is installed (or
    // bundled and loaded on demand); shared by graphics and captions.
    static bool fontInstalled(const QString &family);
    // File stamp for throttled graphic image layer freshness checks.
    struct FileStamp {
        bool exists = false;
        qint64 modifiedMs = 0;
        qint64 size = 0;
        quint64 changeEpoch = 0;
        bool operator==(const FileStamp &) const = default;
    };
    // Diagnostic counters for graphic/caption cache tests and benchmarks.
    struct CacheStats {
        quint64 imageStats = 0;     // QFileInfo stat() lookups for graphic image layers
        quint64 graphicRenders = 0; // renderGraphic() calls from Compositor::build()
        quint64 captionRenders = 0; // captionanim::render()/captionImage() calls from build()
        quint64 fontDbQueries = 0;  // QFontDatabase::hasFamily() calls inside fontInstalled()
    };
    static CacheStats cacheStats();
    // The Effects panel's Accelerated, 32-bit and YUV badges for a video
    // effect: how this renderer runs it (compositor.cpp says what each means).
    enum Badge { BadgeAccelerated = 1, Badge32 = 2, BadgeYuv = 4 };
    static int effectBadges(const QString &type);

    // Where a media clip's picture comes from: a finished Warp Stabilizer or
    // Optical Flow render when it has one, else its own file. `missing` gets
    // the renders it still needs, in the order they have to run.
    struct MediaSource {
        QString path;
        double flowFactor = 0;  // an Optical Flow render: source seconds per second of the file
        QString stabilizing;    // the stabilized file still being made, if any
        QString blurring;       // the Pixel Motion Blur file still being made, if any
        bool blurred = false;   // `path` is a Pixel Motion Blur render
    };
    static MediaSource mediaSource(const TimelineState &state, const Clip &clip, QVector<MediaJob> *missing = nullptr);
    // The renders a range of `scene` needs that aren't in the cache yet.
    static QVector<MediaJob> missingJobs(const SequenceSet &scene, qint64 from, qint64 to);

private:
    // How HDR frames in `state` fit SDR: the export's override, else the
    // sequence's Auto Tone Map Media.
    hdr::ToneMap toneMapFor(const TimelineState &state) const;
    // `matteSource` builds a track only to serve as a track matte: it draws
    // even when its output is off, as Premiere's matte tracks do.
    void build(const SequenceSet &set, int sequenceId, qint64 frame, double scale, int depth, FrameLayers *out,
               int onlyTrack = -1, bool matteSource = false);
    // Keep the original layer and mix order. Prefix ends and suffix starts
    // bound a contiguous slice even when transitions overlap or clips nest.
    struct VideoPlan {
        QVector<Clip> clips;
        QVector<Track> tracks;
        struct Entry { int index; qint64 from, to, latestEnd, earliestStart; };
        QVector<QVector<Entry>> rows;
    };
    QHash<int, VideoPlan> m_videoPlans;
    VideoPlan videoPlan(const TimelineState &state, int sequenceId);
    QImage banner(const QString &text, QSize size);
    void mix(const SequenceSet &set, int sequenceId, qint64 startSample, int frames, float *out,
             QVector<float> *trackPeaks, int depth, int outChannels = 2);
    void readClipAudio(const SequenceSet &set, int sequenceId, const TimelineState &state, const Clip &clip,
                       double sourceSample, int frames, float *out, int depth);
    VideoDecoder *video(qint64 key, const QString &path);
    AudioDecoder *audio(qint64 key, const QString &path, int channels = 2, bool raw = false);
    // Time and Video effects (fx_time.cpp): the frame Posterize Time holds,
    // Echo and Ghosting turning the layer into a stack of the clip's frames,
    // and the burn-ins drawn over the clip with its motion.
    static double posterizeTime(const TimelineState &state, const Clip &clip, double frame);
    bool echo(const TimelineState &state, int sequenceId, const Clip &clip, const QString &mediaPath, double frame,
              Layer *layer);
    static void burnIns(const TimelineState &state, const Clip &clip, double frame, double time, double scale,
                        const Layer &layer, QVector<Layer> *out);
    // Radial Shadow's silhouette, cast away from its light; true when the
    // clip itself shouldn't draw (Shadow Only).
    static bool radialShadow(const Clip &clip, double time, double motionScale, const Layer &layer, QSizeF frame,
                             QVector<Layer> *out);
    struct EchoCache {
        std::map<qint64, VideoFramePtr> frames;
        quint64 used = 0;
    };
    std::unordered_map<qint64, EchoCache> m_echoFrames;
    void trim(quint64 keepAfter);

    struct VideoEntry { std::unique_ptr<VideoDecoder> decoder; QString path; quint64 used = 0; quint64 epoch = 0; };
    struct AudioEntry { std::unique_ptr<AudioDecoder> decoder; QString path; quint64 used = 0; quint64 epoch = 0; };
    // True when `path` was rewritten after a decoder opened at `epoch`.
    static bool stale(const QString &path, quint64 *epoch);
    std::unordered_map<qint64, VideoEntry> m_video;
    std::unordered_map<qint64, AudioEntry> m_audio;
    struct FxEntry { std::unique_ptr<AudioFx> fx; qint64 nextSample = -1; };
    std::unordered_map<qint64, FxEntry> m_audioFx;
    // Frozen tracks' renders, by path.
    QHash<QString, std::shared_ptr<class AudioDecoder>> m_frozen;
    std::unordered_map<qint64, float> m_lfeState; // the 5.1 panner's LFE low-pass, per bus
    int m_masterChannels = 2;
    std::array<float, 8> m_masterPeaks{};
    // The mix's sample rate: the root sequence's, nested sequences mixing at
    // it too. Decoders and effect state are rebuilt when it changes.
    int m_rate = TimelineState::defaultSampleRate;
    // mix()'s per-sequence plan: each audible clip's sample span and its
    // effects' delay, worked out once per state (every chunk of playback
    // did it for every clip, the effects' latency lookups included). Kept
    // while the state's clip and track lists are the same shared data.
    struct MixPlan {
        QVector<Clip> clips;   // held: keeps the identity unique
        QVector<Track> tracks;
        int rate = 0, fpsNum = 0, fpsDen = 0;
        struct Entry { int index; qint64 from, to; int latency; qint64 latestEnd, earliestStart; };
        QVector<Entry> entries;
    };
    QHash<int, MixPlan> m_mixPlans;
    MixPlan mixPlan(const TimelineState &state, int sequenceId);
    qint64 toSamples(const TimelineState &state, qint64 frames) const
    {
        return frames * m_rate * state.fpsDen / state.fpsNum;
    }
    RenderOptions m_options;
    quint64 m_tick = 0;
    std::shared_ptr<PrerollInbox> m_preroll;
    int m_onlyClip = -1; // a pre-roll draws this root clip alone
    // Maintain Audio Pitch, Rendered qualities: each grain's shift, keyed by
    // the clip's stretch and the grain, so playback works each out once.
    QHash<quint64, int> m_stretchShifts;
    // Percussive stretching: each grain's onsets (source samples), found
    // once; cleared past 20,000 grains (about 2 MB).
    QHash<quint64, QVector<double>> m_stretchOnsets;
    // `box`: the layers' bounds (graphicBounds), worked out only when an
    // Auto Align asks (`boxed`).
    // Structured metadata plus the shared `effects` snapshot let a graphic
    // validate or miss without per-frame JSON serialization.
    struct TitleCache {
        QImage image;
        QSizeF size;
        QRectF box;
        bool boxed = false;
        QVector<Effect> effects;
        double scale = 0;
        double time = 0;
        double fps = 0;
        QSize frameSize;
        int graphicsGen = 0;
        bool timed = false;
        QVarLengthArray<FileStamp, 4> imageStamps;
        quint64 used = 0;
    };
    std::unordered_map<qint64, TitleCache> m_titles;
    // The Sequence Style's styled copy of a set, reused while the set is the
    // very same (it copied and detached the clip list on every frame).
    struct StyledCache {
        int sequenceId = -1;
        SequenceSet original, styled;
    };
    StyledCache m_styled;
    // One per caption drawn (the active track's, then shown tracks'), with
    // its painted rows once worked out (top < 0 until then).
    // The caption lists it was drawn from (shared data) plus the rendered
    // caption/style snapshot avoid per-frame JSON serialization.
    struct CaptionCache {
        QImage image;
        int top = -1, bottom = -1;
        QVector<Caption> captions;
        QVector<CaptionStyle> styles;
        QVector<CaptionTrack> tracks;
        int id = -1, width = -1, height = -1;
        double fps = 0;
        int graphicsGen = 0;
        QString standard;
        QRectF safe;
        CaptionStyle style;
        Caption caption;
        bool moving = false;
        qint64 offset = 0;
    };
    QVector<CaptionCache> m_captions;
    QString m_bannerKey;
    QImage m_bannerImage;
};

// A graphic's gradient: its stops ("0:#ffffffff;0.5:#80ff0000;1:#ff000000",
// each a location 0..1 and an #AARRGGBB color, so each its own opacity), or
// the Fill and Gradient End colors when there are none.
QGradientStops gradientStops(const QString &stops, const QColor &start, const QColor &end);
// A graphic layer's own stroke style (dashes, Line Join, Line Cap) on `pen`.
void styleStroke(QPen &pen, const Effect &e, double time);

// Where a clip is visible or audible once transitions extend it, and how it
// looks at a given (fractional) sequence frame.
struct ClipSpan {
    qint64 from = 0;
    qint64 to = 0;
    bool active(double frame) const { return frame >= from && frame < to; }
};
ClipSpan clipSpan(const TimelineState &state, const Clip &clip);

struct EdgeState {
    double opacity = 1;   // multiplies the clip
    double dip = 0;       // alpha of the dip color drawn over the clip
    QColor dipColor = Qt::black;
    double zoom = 1;      // scales the clip (cross zoom)
    double hold = -1;     // sequence frame whose picture holds still (morph cut)
    double morph = -1;    // how far through its Morph Cut the incoming clip is, 0-1
};
EdgeState edgeState(const TimelineState &state, const Clip &clip, double frame, bool audio);
// The render of the in-between pictures for the Morph Cut at the head of
// `clip`, from the last frame of the clip before it. False when either side
// isn't a media file.
bool morphCutJob(const TimelineState &state, const Clip &clip, MediaJob *job);
// The Pixel Motion Blur render `clip` needs from `source` (its own file or
// the stabilized one): the shutter is the sequence's Shutter Angle or the
// effect's own, stretched by the clip's speed. False when the clip has no
// such effect switched on, or nothing would blur (a closed shutter, or a
// frame rate not probed yet).
bool pixelBlurJob(const TimelineState &state, const Clip &clip, const QString &source, MediaJob *job);
// The owners (MediaJob::owner) of every Pixel Motion Blur `scene` still
// has, so renders for removed or switched-off effects can be dropped.
QSet<QString> pixelBlurOwners(const SequenceSet &scene);
inline const QString kPixelBlurOwner = QStringLiteral("pixelblur|");
double clipStrength(const TimelineState &state, const Clip &clip, double frame, bool audio);
inline double dbToGain(double db) { return db <= -95.9 ? 0.0 : std::pow(10.0, db / 20.0); }

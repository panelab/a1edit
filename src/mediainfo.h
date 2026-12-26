#pragma once

#include <QJsonObject>
#include <QSize>
#include <QString>
#include <atomic>

// What a media file holds, read once on import with libavformat.
struct MediaInfo {
    QString path;
    QString name;
    bool valid = false;
    QString error;

    qint64 durationUs = 0; // -1 for stills, which last as long as they're stretched

    bool hasVideo = false;
    bool isStill = false;
    int width = 0;  // display size, after pixel aspect and rotation
    int height = 0;
    int fpsNum = 30;
    int fpsDen = 1;
    QString videoCodec;
    // The longest stretch between keyframes in seconds, from the container's
    // index (0 when it has none, as MKV without cues and TS): long-GOP media
    // a click on the timeline has to decode seconds of frames to reach.
    double keyframeGapSec = 0;
    // The start timecode the camera or recorder wrote ("01:00:00:00"),
    // or empty; Preferences > Media decides whether monitors count from it.
    QString startTimecode;

    bool hasAudio = false;
    int sampleRate = 0;
    int channels = 0;
    QString audioCodec;

    double fps() const { return fpsDen ? double(fpsNum) / fpsDen : 0; }
    QString summary() const;

    // Kept per file (path, size, modification time) and answered again
    // without opening it while those and the interpretations hold.
    // `cancel`: optional cancellation flag checked by FFmpeg's I/O interrupt callback.
    static MediaInfo probe(const QString &path, const std::atomic<bool> *cancel = nullptr);
    // Serializes/deserializes native probe metadata (stored in .a1edit and the
    // persistent disk probe cache so reopening projects avoids re-probing media).
    QJsonObject toJson() const;
    static MediaInfo fromJson(const QJsonObject &json, const QString &path = {});
    // Seeds the in-memory probe cache from project-embedded metadata if the file
    // on disk still matches its recorded size and modification time.
    static void seedProbe(const QString &path, const QJsonObject &meta);
    // Flushes any newly probed entries to the persistent disk probe cache.
    static void saveProbeCache();
    // Every kept probe goes (a file changed in a way its size and time
    // don't show, such as Source Settings).
    static void forgetProbes();
    // Display sizes of everything probed so far; proxies borrow them so a
    // smaller proxy still fills the frame like its original.
    static QSize knownDisplaySize(const QString &path);
    // The field order of a probed file (upper, lower, none), or empty.
    static QString knownFieldOrder(const QString &path);
    // True only when `path` has been probed as video with a known non-alpha
    // format (never PNG/ProRes4444/WebM-alpha/stills-with-alpha/unprobed).
    static bool knownOpaque(const QString &path);
    // Interpret Footage: play a file as if shot at another frame rate.
    // num 0 clears it. Probes after this report the assumed rate and the
    // longer or shorter duration it gives.
    static void setInterpretedRate(const QString &path, int num, int den);
    // Preferences > Media > Indeterminate Media Timebase.
    static void setIndeterminateRate(int num, int den);
    // A Broadcast WAV time reference (samples since midnight) as a
    // non-drop timecode counted at `fps`'s nominal rate.
    static QString timecodeFromSamples(qint64 samples, int sampleRate, double fps);
    // Assumed rate over the file's own: below 1 plays slower.
    static double interpretation(const QString &path);
    // The file's own frame rate as probed (before Interpret Footage), 0 if
    // it hasn't been probed or has no moving picture.
    static double knownFps(const QString &path);
    int nativeFpsNum = 0;
    int nativeFpsDen = 1;

    // Interpret Footage > Pixel Aspect Ratio and Field Order. pixelAspect is
    // what width was computed with; the native ones are what the file says.
    double pixelAspect = 1.0;
    double nativePixelAspect = 1.0;
    QString fieldOrder = "none";       // "none", "upper" or "lower"
    QString nativeFieldOrder = "none";
    int codedWidth = 0;                // stored pixels across, before aspect
    // Pixel aspect to assume for a file (0.9091 for D1/DV NTSC); 0 clears it
    // and goes back to what the file says. Probes after this report the new
    // display width, and knownDisplaySize follows, so pictures fit by it.
    static void setInterpretedAspect(const QString &path, double pixelAspect);
    // Field order to assume: "upper", "lower" or "none"; empty clears it.
    static void setInterpretedFieldOrder(const QString &path, const QString &order);
    // Interpret Footage > Alpha Channel: "ignore" (opaque), "invert", or
    // "premultiplied" (colors already multiplied by alpha, to be undone);
    // empty uses the file's alpha as it is. Decoders opened after read it.
    static void setInterpretedAlpha(const QString &path, const QString &mode);
    static QString interpretedAlpha(const QString &path);

private:
    static MediaInfo probeFile(const QString &path, const std::atomic<bool> *cancel = nullptr); // probe() without the cache

public:

    // Bits per sample of the picture, and its HDR transfer: "" for SDR,
    // "PQ" (SMPTE ST 2084) or "HLG". HDR is tone-mapped to the Rec. 709
    // sequence when drawn.
    int bitDepth = 8;
    bool hasAlpha = false; // the picture carries an alpha channel
    QString hdr;
    // Rotation in degrees (0, 90, 180, 270) applied to display width/height.
    int rotation = 0;
    // Un-interpreted duration from the file itself (for clean caching & Interpret Footage).
    qint64 nativeDurationUs = 0;
    // File stat snapshot captured when probed, for fast cache validation.
    qint64 fileSize = -1;
    qint64 fileModifiedMs = 0;
};

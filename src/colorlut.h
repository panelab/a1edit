#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>

#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

struct Effect;

// Color choices from Project Settings > Color and Preferences > Color that
// the renderers (GPU and software) read while drawing.
namespace colorpipe {
// Set on the GUI thread, read by the render and decode threads: atomics,
// so a change mid-frame is never a torn read.
struct Options {
    std::atomic<bool> tetrahedral{true};    // 3D LUT Interpolation: tetrahedral, or trilinear
    std::atomic<float> hdrWhite{203.0f};    // HDR Graphics White: the nits that sequence white stands for
    std::atomic<bool> manageLog{false};     // Color Manage Auto Detected Log and Raw Media
    std::atomic<bool> linearEffects{false}; // Enable Color Space Aware Effects: exposure in linear light
    // Project Settings > Color > Color Management Off: every file's values
    // pass through as they are (Preserve RGB on everything), no HDR or log
    // conversion, no tone mapping, no linear-light effects.
    std::atomic<bool> passthrough{false};
};
Options &options();

// Input color spaces (Premiere's Color Space Override list), as frame
// transfers after Sdr/Pq/Hlg (1, 2): each is decoded to linear light, its
// gamut taken to Rec. 709, and, for scene-referred ones (camera logs,
// ACEScct, the "(Scene)" variants, HDR), the highlights rolled off into
// the Rec. 709 sequence; display-referred ones (DCDM, Rec. 601, sRGB) are
// cut at white. The numbers are stored in projects: append only.
enum LogTransfer {
    SLog3 = 3, VLog = 4, LogC3 = 5, FLog = 6, AppleLog = 7,
    AcesCct = 8, LLog = 9, LogC4 = 10, CanonLog = 11, CanonLog2 = 12, CanonLog3 = 13, DLog = 14, Log3G10 = 15,
    SLog1 = 16, SLog2 = 17, SLog3Gamut3 = 18, FLog2020 = 19, Dcdm = 20, P3Hlg = 21, P3Pq = 22, Rec601Ntsc = 23,
    Rec601Pal = 24, Rec709Scene = 25, Rec2020Scene = 26, Rec2100HlgScene = 27, Rec2100PqScene = 28, SRgb = 29,
    LastTransfer = SRgb
};
// Every input color space in menu order (0 is Rec. 709): what the Color
// Space Override menus list.
QList<int> inputSpaces();
// True for the spaces Rec. 601 matrices decode (their YUV is 601).
inline bool uses601(int transfer) { return transfer == Rec601Ntsc || transfer == Rec601Pal; }
// An override that turns input color management off for a file (Color
// Management > Preserve RGB): HDR and log values pass through as they are.
constexpr int PreserveRgb = 99;
// The log encoding a file says it was shot in (its metadata, or the camera
// XML some put inside), 0 for none. Read once per file and remembered.
int logTransferFor(const QString &path);
QByteArray readableText(const QByteArray &bytes); // for it, and tests
// What logTransferFor last answered for `path`, without touching the file
// (no stat): -1 when it hasn't been asked yet. For the GUI thread.
int cachedLogTransferFor(const QString &path);
// Persists the log-transfer cache to log-transfers.json in the media cache
// folder when new entries were recorded. Called automatically on a debounced
// background timer and from MediaInfo::saveProbeCache().
void saveLogTransferCache();
// Clears in-memory log-transfer caches (simulating a cold restart) and resets
// the scan byte counter for tests.
void clearLogTransferCacheForTest();
// Total media bytes read by logTransferFor() scans since startup or the last
// clearLogTransferCacheForTest() call.
qint64 logTransferBytesRead();
QString logTransferName(int transfer);
// Source Settings > Color Space Override: what a file is taken to be,
// whatever its metadata says: 0 Rec. 709, a LogTransfer, or -1 to go back
// to detection. Overrides apply with or without Color Manage Log.
void setLogOverride(const QString &path, int transfer);
int logOverride(const QString &path);
// Bumps on every override change, so decoders look again.
int logGeneration();
// Color Management > Source Clip > Input LUT: a .cube every use of the
// file goes through first ("" for none).
void setInputLut(const QString &path, const QString &lut);
QString inputLut(const QString &path);
// Software path of the conversion, the same math as the shader's.
void logToSdr(float rgb[3], int transfer);
// One channel of an input encoding to linear light (1 = diffuse white for
// scene spaces, display white for display ones).
float inputToLinear(float decoded, int transfer);
}

// A 3D color lookup table stored as a 2D image, so every GPU backend and
// GLSL version can sample it: N slices of N x N side by side, blue picks the
// slice, red runs across a slice and green down it. The shader and the CPU
// path both read it with trilinear filtering.
struct ColorLut {
    int size = 0;
    // (size * size) x size, Format_RGBA64: 16 bits a channel, so a 16-bit
    // export keeps its steps through a grade (8 bits left about 300 of a
    // 1,920-step ramp on the GPU). Read as fast as 8 bits on the CPU (half
    // floats took four times as long); the GPU gets half floats.
    QImage image;
    static QImage make(int size) { return QImage(size * size, size, QImage::Format_RGBA64); }
    // One lattice point, clamped to 0..1, into a row of make()'s image.
    static void put(quint16 *px, float r, float g, float b)
    {
        px[0] = quint16(std::lround(std::clamp(r, 0.0f, 1.0f) * 65535.0f));
        px[1] = quint16(std::lround(std::clamp(g, 0.0f, 1.0f) * 65535.0f));
        px[2] = quint16(std::lround(std::clamp(b, 0.0f, 1.0f) * 65535.0f));
        px[3] = 65535;
    }
    // A number no other table ever gets, for cache keys (an address can be
    // reused once a table is freed, and a stale bake would come back).
    quint64 serial = nextSerial();
    static quint64 nextSerial()
    {
        static std::atomic<quint64> counter{0};
        return ++counter;
    }

    bool isNull() const { return size < 2 || image.isNull(); }
    void apply(float &r, float &g, float &b) const;
    void applyTetrahedral(float &r, float &g, float &b) const;
};

// A tone curve through control points in 0..1, monotone cubic between them
// so it never overshoots. Stored in effects as "x,y;x,y;...".
struct ToneCurve {
    QVector<QPointF> points;
    static ToneCurve parse(const QString &text);
    QString toString() const;
    bool isIdentity() const;
    double at(double x) const;
    // Hue curves wrap around: the last point continues into the first.
    double atPeriodic(double x) const;
    // Curves whose neutral is a flat line at 0.5 (Luma vs Saturation,
    // Saturation vs Saturation): 0.5 with no points, flat past the ends.
    double atFlat(double x) const;
};

namespace lumetri {

// Everything past Basic Correction (Creative, Curves, Color Wheels, HSL
// Secondary and a look file) baked into one table at `time`. Returns null
// when none of it is set, so plain clips cost nothing. Results are cached,
// so an unchanged grade is baked once.
std::shared_ptr<const ColorLut> bake(const Effect &lumetri, double time);
// Every color-only effect on a clip (Lumetri's look, Levels, Color Balance,
// Change to Color, Posterize), in order, baked into one table.
std::shared_ptr<const ColorLut> bakeStack(const QVector<const Effect *> &effects, double time);
bool isColorEffect(const QString &type);
// A Lumetri effect with the sections the panel turned off (basicOn,
// creativeOn, curvesOn, wheelsOn, hslOn, vignetteOn) put back to neutral,
// so every renderer reads it the same way.
Effect withSections(const Effect &lumetri);

// Writes `effects` as a 3D .cube LUT of `size` (Adobe's format, red
// fastest). `before` runs first on every entry: the Basic Correction
// numbers, which the renderer applies in its shader ahead of the table.
bool writeCube(const QString &path, const QVector<const Effect *> &effects, double time,
               const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);
// The same table as a SpeedGrade .look (Lumetri's Save .look): XML with
// the 3D LUT in <LUT><size>"N"</size><data>"…"</data></LUT>, its entries
// 32-bit little-endian floats in hex, red fastest. loadCube() reads these.
bool writeLook(const QString &path, const QVector<const Effect *> &effects, double time,
               const std::function<void(float &, float &, float &)> &before, int size = 33,
               const QString &title = {}, QString *error = nullptr);

// An Input LUT ahead of everything: `input` (a .cube), then `middle` (the
// Basic Correction numbers the shader would apply), then `after` (the rest
// of the grade, may be null), as one table. `middleKey` names `middle` for
// the cache. Without a readable input LUT it returns `after`.
std::shared_ptr<const ColorLut> bakeWithInput(const QString &inputPath, const std::function<void(float &, float &, float &)> &middle,
                                              const QString &middleKey, const std::shared_ptr<const ColorLut> &after);

// Reads an Adobe/Resolve .cube 3D LUT; empty on failure. Cached by path and
// modification time.
std::shared_ptr<const ColorLut> loadCube(const QString &path, QString *error = nullptr);
// Drops cached LUT file stat entries and bumps the LUT cache epoch so
// overwritten .cube / .look files reload immediately on next use.
void invalidateLutCache();
// Number of filesystem stat checks performed by loadCube() (for tests and benchmarks).
quint64 lutStatCount();

// The color a wheel at (x, y), radius 1, pushes toward: zero luma, so the
// wheel shifts hue without brightening.
void wheelColor(double x, double y, float rgb[3]);

// Color Mode's White Balance Selector: from a color picked off the graded
// picture and the Temperature and Tint already applied, the pair that
// makes that color neutral (each clamped to -1..1).
void colorModeWhiteBalance(double r, double g, double b, double &temperature, double &tint);

}

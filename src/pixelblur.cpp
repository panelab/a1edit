#include "pixelblur.h"

#include "mediainfo.h"
#include "parallel.h"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QtConcurrent/QtConcurrentMap>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace pixelblur {

double exposure(double angle, double sourceFps, double sequenceFps, double speed)
{
    if (sourceFps <= 0 || sequenceFps <= 0 || angle <= 0)
        return 0;
    return std::min(8.0, angle / 360.0 * sourceFps * std::abs(speed == 0 ? 1.0 : speed) / sequenceFps);
}

int maxSamples(int quality)
{
    return quality <= 0 ? 8 : 32;
}

int analysisFactor(int width, int detail)
{
    const int target = detail <= 0 ? 240 : detail == 1 ? 480 : 960;
    int factor = 1;
    while (width / (factor * 2) >= target)
        factor *= 2;
    return factor;
}

void Field::at(double x, double y, float *outX, float *outY) const
{
    const double gx = std::clamp(x / block - 0.5, 0.0, double(cols - 1));
    const double gy = std::clamp(y / block - 0.5, 0.0, double(rows - 1));
    const int x0 = int(gx), y0 = int(gy);
    const int x1 = std::min(x0 + 1, cols - 1), y1 = std::min(y0 + 1, rows - 1);
    const float ax = float(gx - x0), ay = float(gy - y0);
    const int i00 = y0 * cols + x0, i01 = y0 * cols + x1, i10 = y1 * cols + x0, i11 = y1 * cols + x1;
    const float *u = dx.constData(), *v = dy.constData();
    *outX = (u[i00] * (1 - ax) + u[i01] * ax) * (1 - ay) + (u[i10] * (1 - ax) + u[i11] * ax) * ay;
    *outY = (v[i00] * (1 - ax) + v[i01] * ax) * (1 - ay) + (v[i10] * (1 - ax) + v[i11] * ax) * ay;
}

Field Field::negated() const
{
    Field out = *this;
    for (float &v : out.dx)
        v = -v;
    for (float &v : out.dy)
        v = -v;
    return out;
}

Gray downsample(const void *luma, int w, int h, int bytes, int bits, int factor)
{
    Gray g;
    factor = std::max(1, factor);
    g.w = std::max(1, w / factor);
    g.h = std::max(1, h / factor);
    g.px.resize(qsizetype(g.w) * g.h);
    const int shift = bytes == 2 ? std::max(0, bits - 8) : 0;
    const int area = factor * factor;
    for (int y = 0; y < g.h; ++y) {
        uchar *out = g.px.data() + qsizetype(y) * g.w;
        for (int x = 0; x < g.w; ++x) {
            int sum = 0;
            for (int j = 0; j < factor; ++j) {
                const int sy = std::min(h - 1, y * factor + j);
                if (bytes == 2) {
                    const quint16 *row = static_cast<const quint16 *>(luma) + qsizetype(sy) * w;
                    for (int i = 0; i < factor; ++i)
                        sum += row[std::min(w - 1, x * factor + i)] >> shift;
                } else {
                    const uchar *row = static_cast<const uchar *>(luma) + qsizetype(sy) * w;
                    for (int i = 0; i < factor; ++i)
                        sum += row[std::min(w - 1, x * factor + i)];
                }
            }
            out[x] = uchar(std::min(255, sum / area));
        }
    }
    return g;
}

namespace {

constexpr int kBlock = 8;
// The coarsest level searches this far each way; each finer level only
// refines its prediction, so motion up to about 6 * 2^levels analysis
// pixels a frame is found (about 190 pixels a frame in 1080p at Medium).
constexpr int kCoarseRadius = 6;
constexpr int kRefineRadius = 2;
// What a pixel of motion costs against the match: in flat areas, where any
// vector matches as well, it keeps the vector still instead of random.
constexpr int kLambda = 4;

Gray half(const Gray &g)
{
    Gray out;
    out.w = std::max(1, g.w / 2);
    out.h = std::max(1, g.h / 2);
    out.px.resize(qsizetype(out.w) * out.h);
    for (int y = 0; y < out.h; ++y) {
        const uchar *a = g.px.constData() + qsizetype(std::min(g.h - 1, 2 * y)) * g.w;
        const uchar *b = g.px.constData() + qsizetype(std::min(g.h - 1, 2 * y + 1)) * g.w;
        uchar *o = out.px.data() + qsizetype(y) * out.w;
        for (int x = 0; x < out.w; ++x) {
            const int x0 = std::min(g.w - 1, 2 * x), x1 = std::min(g.w - 1, 2 * x + 1);
            o[x] = uchar((a[x0] + a[x1] + b[x0] + b[x1] + 2) / 4);
        }
    }
    return out;
}

// The difference between the block at (x0, y0) of `a` and `b` displaced by
// (vx, vy), edges repeated; stops counting once past `limit`.
int sad(const Gray &a, const Gray &b, int x0, int y0, int vx, int vy, int limit)
{
    const int x1 = std::min(x0 + kBlock, a.w), y1 = std::min(y0 + kBlock, a.h);
    const bool inside = x0 + vx >= 0 && x1 + vx <= b.w && y0 + vy >= 0 && y1 + vy <= b.h;
    int sum = 0;
    for (int y = y0; y < y1; ++y) {
        const uchar *ra = a.px.constData() + qsizetype(y) * a.w;
        if (inside) {
            const uchar *rb = b.px.constData() + qsizetype(y + vy) * b.w + vx;
            for (int x = x0; x < x1; ++x)
                sum += std::abs(int(ra[x]) - int(rb[x]));
        } else {
            const uchar *rb = b.px.constData() + qsizetype(std::clamp(y + vy, 0, b.h - 1)) * b.w;
            for (int x = x0; x < x1; ++x)
                sum += std::abs(int(ra[x]) - int(rb[std::clamp(x + vx, 0, b.w - 1)]));
        }
        if (sum >= limit)
            return sum;
    }
    return sum;
}

// Motion of one pyramid level, in that level's pixels.
Field matchLevel(const Gray &a, const Gray &b, const Field *coarse, bool finest)
{
    Field f;
    f.block = kBlock;
    f.cols = (a.w + kBlock - 1) / kBlock;
    f.rows = (a.h + kBlock - 1) / kBlock;
    f.dx.resize(qsizetype(f.cols) * f.rows);
    f.dy.resize(f.dx.size());
    for (int by = 0; by < f.rows; ++by)
        for (int bx = 0; bx < f.cols; ++bx) {
            const int x0 = bx * kBlock, y0 = by * kBlock;
            int bestX = 0, bestY = 0, best = INT_MAX;
            auto tryVector = [&](int vx, int vy) {
                const int penalty = kLambda * (std::abs(vx) + std::abs(vy));
                if (penalty >= best)
                    return;
                const int cost = sad(a, b, x0, y0, vx, vy, best - penalty) + penalty;
                if (cost < best) {
                    best = cost;
                    bestX = vx;
                    bestY = vy;
                }
            };
            tryVector(0, 0);
            int centerX = 0, centerY = 0, radius = kCoarseRadius;
            if (coarse) {
                // The coarser level's guess, twice as long here, and the
                // neighbours already found on this level.
                float px = 0, py = 0;
                coarse->at((x0 + kBlock / 2) / 2.0, (y0 + kBlock / 2) / 2.0, &px, &py);
                tryVector(int(std::lround(px * 2)), int(std::lround(py * 2)));
                const int i = by * f.cols + bx;
                if (bx > 0)
                    tryVector(int(f.dx[i - 1]), int(f.dy[i - 1]));
                if (by > 0)
                    tryVector(int(f.dx[i - f.cols]), int(f.dy[i - f.cols]));
                centerX = bestX;
                centerY = bestY;
                radius = kRefineRadius;
            }
            for (int vy = centerY - radius; vy <= centerY + radius; ++vy)
                for (int vx = centerX - radius; vx <= centerX + radius; ++vx)
                    tryVector(vx, vy);
            float outX = float(bestX), outY = float(bestY);
            if (finest) {
                // A parabola through the costs either side places the match
                // between pixels.
                const int c0 = sad(a, b, x0, y0, bestX, bestY, INT_MAX);
                auto refine = [&](int dxStep, int dyStep) {
                    const int lo = sad(a, b, x0, y0, bestX - dxStep, bestY - dyStep, INT_MAX);
                    const int hi = sad(a, b, x0, y0, bestX + dxStep, bestY + dyStep, INT_MAX);
                    const int denominator = lo - 2 * c0 + hi;
                    return denominator > 0 ? std::clamp(0.5f * float(lo - hi) / float(denominator), -0.5f, 0.5f) : 0.0f;
                };
                outX += refine(1, 0);
                outY += refine(0, 1);
            }
            f.dx[by * f.cols + bx] = outX;
            f.dy[by * f.cols + bx] = outY;
        }
    return f;
}

// Blocks whose vector disagrees with their neighbours' median take the
// median instead when it matches them about as well: a block matched to the
// wrong place (flat areas, repeating patterns) would otherwise smear its
// pixels where nothing moved. A small thing that really moves alone matches
// its own vector much better and keeps it.
void rejectOutliers(Field &f, const Gray &a, const Gray &b)
{
    if (f.cols < 3 || f.rows < 3)
        return;
    const QVector<float> inX = f.dx, inY = f.dy;
    for (int y = 0; y < f.rows; ++y)
        for (int x = 0; x < f.cols; ++x) {
            float wx[9], wy[9];
            int n = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) {
                    const int k = std::clamp(y + j, 0, f.rows - 1) * f.cols + std::clamp(x + i, 0, f.cols - 1);
                    wx[n] = inX[k];
                    wy[n++] = inY[k];
                }
            std::nth_element(wx, wx + 4, wx + 9);
            std::nth_element(wy, wy + 4, wy + 9);
            const int k = y * f.cols + x;
            const int ox = int(std::lround(inX[k])), oy = int(std::lround(inY[k]));
            const int mx = int(std::lround(wx[4])), my = int(std::lround(wy[4]));
            if (ox == mx && oy == my)
                continue;
            const int own = sad(a, b, x * kBlock, y * kBlock, ox, oy, INT_MAX);
            const int median = sad(a, b, x * kBlock, y * kBlock, mx, my, INT_MAX);
            if (median <= own + std::max(kBlock * kBlock, own / 4)) {
                f.dx[k] = wx[4];
                f.dy[k] = wy[4];
            }
        }
}

// Each block's longest vector within `radius` blocks: the direction pixels
// near a moving thing are blurred along, so it smears over what is behind
// it instead of stopping at its own edge.
Field neighbourMax(const Field &f, int radius)
{
    Field out = f;
    for (int y = 0; y < f.rows; ++y)
        for (int x = 0; x < f.cols; ++x) {
            float best = -1;
            for (int j = std::max(0, y - radius); j <= std::min(f.rows - 1, y + radius); ++j)
                for (int i = std::max(0, x - radius); i <= std::min(f.cols - 1, x + radius); ++i) {
                    const int k = j * f.cols + i;
                    const float length = f.dx[k] * f.dx[k] + f.dy[k] * f.dy[k];
                    if (length > best) {
                        best = length;
                        out.dx[y * f.cols + x] = f.dx[k];
                        out.dy[y * f.cols + x] = f.dy[k];
                    }
                }
        }
    return out;
}

// One row of a field interpolated between its block rows, so each pixel
// along it only blends two columns.
struct FieldRow {
    std::vector<float> x, y;
    float scale = 1; // block columns per field pixel
    int cols = 0;
    void build(const Field &f, double fy, float multiply)
    {
        cols = f.cols;
        scale = float(1.0 / f.block);
        x.resize(size_t(cols));
        y.resize(size_t(cols));
        const double gy = std::clamp(fy / f.block - 0.5, 0.0, double(f.rows - 1));
        const int r0 = int(gy), r1 = std::min(r0 + 1, f.rows - 1);
        const float a = float(gy - r0);
        for (int c = 0; c < cols; ++c) {
            x[size_t(c)] = (f.dx[r0 * cols + c] * (1 - a) + f.dx[r1 * cols + c] * a) * multiply;
            y[size_t(c)] = (f.dy[r0 * cols + c] * (1 - a) + f.dy[r1 * cols + c] * a) * multiply;
        }
    }
    void at(float fx, float *outX, float *outY) const
    {
        const float g = std::clamp(fx * scale - 0.5f, 0.0f, float(cols - 1));
        const int c0 = int(g), c1 = std::min(c0 + 1, cols - 1);
        const float a = g - float(c0);
        const float *px = x.data(), *py = y.data();
        *outX = px[c0] + (px[c1] - px[c0]) * a;
        *outY = py[c0] + (py[c1] - py[c0]) * a;
    }
};

// Each block's motion length (times `multiply`), for looking up where a
// sample lands without a square root per sample.
struct Lengths {
    std::vector<float> length;
    float scale = 1;
    int cols = 0, rows = 0;
    Lengths(const Field &f, float multiply)
        : length(size_t(f.dx.size())), scale(float(1.0 / f.block)), cols(f.cols), rows(f.rows)
    {
        for (qsizetype k = 0; k < f.dx.size(); ++k)
            length[size_t(k)] = std::sqrt(f.dx[k] * f.dx[k] + f.dy[k] * f.dy[k]) * multiply;
    }
    float near(float x, float y) const
    {
        const int i = std::clamp(int(x * scale), 0, cols - 1), j = std::clamp(int(y * scale), 0, rows - 1);
        return length.data()[j * cols + i];
    }
};

template <typename T>
inline float bilinear(const T *src, int w, int h, int stride, float x, float y)
{
    x = std::clamp(x, 0.0f, float(w - 1));
    y = std::clamp(y, 0.0f, float(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float ax = x - float(x0), ay = y - float(y0);
    const T *r0 = src + qsizetype(y0) * stride, *r1 = src + qsizetype(y1) * stride;
    return (float(r0[x0]) * (1 - ax) + float(r0[x1]) * ax) * (1 - ay) + (float(r1[x0]) * (1 - ax) + float(r1[x1]) * ax) * ay;
}

} // namespace

Field motion(const Gray &from, const Gray &to, int factor)
{
    // A pyramid down to a few dozen pixels across: the coarsest level finds
    // big moves cheaply, each finer one corrects its parent's guess.
    std::vector<Gray> a{from}, b{to};
    while (a.size() < 5 && a.back().w / 2 >= 32 && a.back().h / 2 >= 16) {
        a.push_back(half(a.back()));
        b.push_back(half(b.back()));
    }
    Field field;
    for (int level = int(a.size()) - 1; level >= 0; --level) {
        Field next = matchLevel(a[level], b[level], field.isEmpty() ? nullptr : &field, level == 0);
        field = std::move(next);
    }
    rejectOutliers(field, a[0], b[0]);
    for (float &v : field.dx)
        v *= float(factor);
    for (float &v : field.dy)
        v *= float(factor);
    field.block = kBlock * factor;
    return field;
}

template <typename T>
void blurPlane(const T *src, T *dst, int w, int h, int stride, const Field &forward, const Field &backward,
               double exposure, int maxSamples, double fieldScale)
{
    const float halfOpen = float(exposure / 2 * fieldScale);
    const double toField = 1.0 / fieldScale;
    const float top = float((1 << (8 * sizeof(T))) - 1);
    // How far the neighbour search reaches: as many blocks as the longest
    // move covers in half the shutter, so streaks reach their full length.
    float longest = 0;
    for (const Field *f : {&forward, &backward})
        for (qsizetype k = 0; k < f->dx.size(); ++k)
            longest = std::max(longest, f->dx[k] * f->dx[k] + f->dy[k] * f->dy[k]);
    const int radius = std::clamp(int(std::ceil(std::sqrt(longest) * exposure / 2 / forward.block)), 1, 4);
    const Field reachForward = neighbourMax(forward, radius), reachBackward = neighbourMax(backward, radius);
    const Lengths aheadLengths(forward, halfOpen), behindLengths(backward, halfOpen);
    const float toFieldF = float(toField);
    // Bands of rows on the background pool (half the cores, low priority),
    // so playback keeps its share of the machine while this renders.
    const int bandRows = std::max(1, std::min(32, h / 16));
    std::vector<int> bands;
    for (int y = 0; y < h; y += bandRows)
        bands.push_back(y);
    QtConcurrent::blockingMap(backgroundPool(), bands, [&](int first) {
        const int last = std::min(h, first + bandRows);
        FieldRow reachAhead, reachBehind, ownAheadRow, ownBehindRow;
        for (int y = first; y < last; ++y) {
            const T *in = src + qsizetype(y) * stride;
            T *out = dst + qsizetype(y) * stride;
            const double fy = (y + 0.5) * toField;
            reachAhead.build(reachForward, fy, halfOpen);
            reachBehind.build(reachBackward, fy, halfOpen);
            ownAheadRow.build(forward, fy, halfOpen);
            ownBehindRow.build(backward, fy, halfOpen);
            for (int x = 0; x < w; ++x) {
                const float fx = (float(x) + 0.5f) * toFieldF;
                // The direction to blur along: the longest motion nearby,
                // half a shutter each way.
                float ax, ay, bx, by;
                reachAhead.at(fx, &ax, &ay);
                reachBehind.at(fx, &bx, &by);
                const float aheadLength = std::sqrt(ax * ax + ay * ay), behindLength = std::sqrt(bx * bx + by * by);
                // About a sample per pixel of travel, so a long streak has no
                // gaps; pixels with nothing moving near them are copied.
                const float travel = aheadLength + behindLength;
                if (travel < 0.5f) {
                    out[x] = in[x];
                    continue;
                }
                // This pixel's own motion.
                float ox, oy;
                ownAheadRow.at(fx, &ox, &oy);
                const float ownAhead = std::sqrt(ox * ox + oy * oy) + 0.5f;
                ownBehindRow.at(fx, &ox, &oy);
                const float ownBehind = std::sqrt(ox * ox + oy * oy) + 0.5f;
                const float center = float(in[x]);
                const int n = std::min(maxSamples, int(travel) + 2);
                const float step = 2.0f / float(n);
                float sum = 0;
                for (int k = 0; k < n; ++k) {
                    // Spread evenly over the shutter, which opens half a
                    // frame time before this frame and closes half after.
                    const float s = -1.0f + step * (float(k) + 0.5f);
                    const bool ahead = s > 0;
                    const float t = ahead ? s : -s;
                    const float sx = float(x) + (ahead ? ax : bx) * t, sy = float(y) + (ahead ? ay : by) * t;
                    const float distance = (ahead ? aheadLength : behindLength) * t;
                    // A sample counts when this pixel's motion reaches it, or
                    // its own motion reaches this pixel (a moving thing passing
                    // over still background); otherwise the shutter saw this
                    // pixel's own picture there.
                    bool counts = distance <= (ahead ? ownAhead : ownBehind);
                    if (!counts) {
                        const Lengths &theirs = ahead ? aheadLengths : behindLengths;
                        counts = distance <= theirs.near((sx + 0.5f) * toFieldF, (sy + 0.5f) * toFieldF) + 0.5f;
                    }
                    sum += counts ? bilinear(src, w, h, stride, sx, sy) : center;
                }
                out[x] = T(std::clamp(sum / float(n) + 0.5f, 0.0f, top));
            }
        }
    });
}

template void blurPlane<uchar>(const uchar *, uchar *, int, int, int, const Field &, const Field &, double, int, double);
template void blurPlane<quint16>(const quint16 *, quint16 *, int, int, int, const Field &, const Field &, double, int, double);

bool render(const QString &source, const QString &target, double exposure, int quality, int detail,
            const std::function<bool(double)> &progress, QString *error)
{
    auto fail = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    const MediaInfo info = MediaInfo::probe(source);
    if (!info.valid || !info.hasVideo || info.isStill)
        return fail(QCoreApplication::translate("MediaJobs", "Pixel Motion Blur needs moving footage."));
    // The display size (after pixel aspect and rotation), even for 4:2:0;
    // the compositor fits the render where the original would have gone.
    const int W = std::max(2, info.width & ~1), H = std::max(2, info.height & ~1);
    // The file's own rate, so the render lines up frame for frame with the
    // source and Interpret Footage applies to both alike.
    const int num = info.nativeFpsNum > 0 ? info.nativeFpsNum : info.fpsNum;
    const int den = info.nativeFpsNum > 0 ? std::max(1, info.nativeFpsDen) : std::max(1, info.fpsDen);
    const bool deep = info.bitDepth > 8;
    const int bytes = deep ? 2 : 1;
    const QString format = deep ? "yuv420p10le" : "yuv420p";
    const int cw = W / 2, ch = H / 2;
    const qsizetype samples = qsizetype(W) * H + 2 * qsizetype(cw) * ch;
    const qsizetype frameBytes = samples * bytes;
    const qint64 expected = std::max<qint64>(1, std::llround(info.durationUs / 1e6 * num / den));
    const QString rate = QString("%1/%2").arg(num).arg(den);

    QProcess decode;
    decode.setProcessChannelMode(QProcess::SeparateChannels);
    decode.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-nostdin", "-i", source, "-map", "0:v:0", "-an",
                            "-vf", QString("scale=%1:%2:flags=bicubic,setsar=1").arg(W).arg(H),
                            "-fps_mode", "cfr", "-r", rate, "-f", "rawvideo", "-pix_fmt", format, "-"});
    QStringList encodeArgs{"-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", format,
                           "-s", QString("%1x%2").arg(W).arg(H), "-r", rate, "-i", "-",
                           "-an", "-c:v", "libx264", "-preset", "veryfast", "-crf", "12", "-g", "12", "-pix_fmt", format};
    if (!info.hdr.isEmpty())
        encodeArgs << "-color_primaries" << "bt2020" << "-colorspace" << "bt2020nc"
                   << "-color_trc" << (info.hdr == "PQ" ? "smpte2084" : "arib-std-b67");
    encodeArgs << "-f" << "mp4" << target;
    QProcess encode;
    encode.setProcessChannelMode(QProcess::SeparateChannels);
    encode.start("ffmpeg", encodeArgs);
    auto stop = [&] {
        decode.kill();
        encode.kill();
        decode.waitForFinished(5'000);
        encode.waitForFinished(5'000);
        QFile::remove(target);
    };
    if (!decode.waitForStarted(10'000) || !encode.waitForStarted(10'000)) {
        stop();
        return fail(QCoreApplication::translate("MediaJobs", "Couldn't start ffmpeg."));
    }

    struct Frame {
        QByteArray raw;
        Gray gray;
    };
    const int factor = analysisFactor(W, detail);
    const int most = maxSamples(quality);
    bool stopped = false;
    auto read = [&](Frame &frame) {
        frame.raw.resize(frameBytes);
        qsizetype got = 0;
        while (got < frameBytes) {
            const qint64 n = decode.read(frame.raw.data() + got, frameBytes - got);
            if (n > 0) {
                got += n;
                continue;
            }
            if (n < 0)
                return false;
            if (!decode.waitForReadyRead(500)) {
                if (decode.state() == QProcess::NotRunning && decode.bytesAvailable() == 0)
                    return false;
                // A slow source (a long seek, a network drive) can still be
                // stopped while it is waited for.
                if (!progress(-1)) {
                    stopped = true;
                    return false;
                }
            }
        }
        frame.gray = downsample(frame.raw.constData(), W, H, bytes, deep ? 10 : 8, factor);
        return true;
    };

    Frame prev, cur, next;
    if (!read(cur)) {
        stop();
        if (stopped)
            return fail(QCoreApplication::translate("MediaJobs", "Canceled."));
        const QString log = QString::fromUtf8(decode.readAllStandardError()).trimmed().right(300);
        return fail(log.isEmpty() ? QCoreApplication::translate("MediaJobs", "Couldn't read the footage.") : log);
    }
    bool havePrev = false, haveCur = true, haveNext = read(next);
    QByteArray out(frameBytes, Qt::Uninitialized);
    qint64 index = 0;
    while (haveCur) {
        Field forward = haveNext ? motion(cur.gray, next.gray, factor) : Field();
        Field backward = havePrev ? motion(cur.gray, prev.gray, factor) : Field();
        if ((forward.isEmpty() && backward.isEmpty()) || exposure <= 0) {
            std::memcpy(out.data(), cur.raw.constData(), size_t(frameBytes));
        } else {
            // The first and last frames have a neighbour on one side only;
            // the motion there is taken to carry on the same way.
            if (forward.isEmpty())
                forward = backward.negated();
            if (backward.isEmpty())
                backward = forward.negated();
            const qsizetype planes[3] = {0, qsizetype(W) * H, qsizetype(W) * H + qsizetype(cw) * ch};
            for (int p = 0; p < 3; ++p) {
                const int pw = p ? cw : W, ph = p ? ch : H;
                const double scale = p ? 0.5 : 1.0;
                if (deep)
                    blurPlane(reinterpret_cast<const quint16 *>(cur.raw.constData()) + planes[p],
                              reinterpret_cast<quint16 *>(out.data()) + planes[p], pw, ph, pw, forward, backward, exposure,
                              most, scale);
                else
                    blurPlane(reinterpret_cast<const uchar *>(cur.raw.constData()) + planes[p],
                              reinterpret_cast<uchar *>(out.data()) + planes[p], pw, ph, pw, forward, backward, exposure,
                              most, scale);
            }
        }
        encode.write(out);
        // At most a frame waits in the pipe, so memory stays flat.
        while (encode.bytesToWrite() > frameBytes)
            if (!encode.waitForBytesWritten(30'000)) {
                const QString log = QString::fromUtf8(encode.readAllStandardError()).trimmed().right(300);
                stop();
                return fail(log.isEmpty() ? QCoreApplication::translate("MediaJobs", "ffmpeg stopped taking frames.") : log);
            }
        ++index;
        if (!progress(std::min(1.0, double(index) / double(expected)))) {
            stop();
            return fail(QCoreApplication::translate("MediaJobs", "Canceled."));
        }
        // Slide the window along, reusing the buffers.
        std::swap(prev, cur);
        std::swap(cur, next);
        havePrev = true;
        haveCur = haveNext;
        if (haveCur)
            haveNext = read(next);
        if (stopped) {
            stop();
            return fail(QCoreApplication::translate("MediaJobs", "Canceled."));
        }
    }
    encode.closeWriteChannel();
    const bool encoded = encode.waitForFinished(600'000) && encode.exitStatus() == QProcess::NormalExit && encode.exitCode() == 0;
    decode.waitForFinished(5'000);
    if (!encoded) {
        const QString log = QString::fromUtf8(encode.readAllStandardError()).trimmed().right(300);
        QFile::remove(target);
        return fail(log.isEmpty() ? QCoreApplication::translate("MediaJobs", "ffmpeg failed.") : log);
    }
    return true;
}

} // namespace pixelblur

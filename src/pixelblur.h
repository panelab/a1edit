#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>
#include <functional>

// Pixel Motion Blur (Video Effects > Blur & Sharpen): footage blurred along
// each pixel's own motion, as a camera with a slower shutter would have
// caught it, so 60 fps game and screen captures look shot on film. The
// motion comes from block matching each frame against the ones either side
// at a reduced size; every pixel is then averaged along its path forward
// and back over the time the shutter stays open. The result is rendered
// once in the background (MediaJobs) and played in place of the clip.
namespace pixelblur {

// How long the shutter stays open, counted in source frames: a 180 degree
// shutter on 60 fps footage in a 24 fps sequence is open for 1.25 of them
// (half of a sequence frame, which spans 2.5 source frames). A speed change
// stretches it the same way. Capped at 8 so a wild setting stays finite.
double exposure(double angle, double sourceFps, double sequenceFps, double speed);
// The most samples taken along one pixel's path: Draft or Full. Pixels that
// barely move take one, so the cost follows how much of the frame moves.
int maxSamples(int quality);
// How many times smaller than the picture the motion is measured, for
// Vector Detail 0 (Low), 1 (Medium) or 2 (High): about 240, 480 or 960
// pixels across whatever the source size, so 4K costs no more to analyze.
int analysisFactor(int width, int detail);

// A motion field: where each block of a picture went in another, in the
// picture's own pixels; `block` is a block's size in those pixels.
struct Field {
    int cols = 0, rows = 0;
    double block = 8;
    QVector<float> dx, dy;
    bool isEmpty() const { return cols == 0; }
    // The motion at a point (picture pixels), interpolated between blocks.
    void at(double x, double y, float *outX, float *outY) const;
    Field negated() const;
};

// A grey picture for matching.
struct Gray {
    int w = 0, h = 0;
    QVector<uchar> px;
};

// `luma` (w x h, `bytes` 1 for 8-bit or 2 for 16-bit samples holding
// `bits` bits) boxed down `factor` times.
Gray downsample(const void *luma, int w, int h, int bytes, int bits, int factor);
// The motion of every block of `from` into `to`, coarse to fine over a
// pyramid, in `from`'s pixels multiplied by `factor` (so in the source
// picture's pixels when the grey pictures were made `factor` times smaller).
Field motion(const Gray &from, const Gray &to, int factor);

// One plane (w x h, `stride` samples a row) averaged along each pixel's
// path: forward along `forward` for the second half of the shutter and back
// along `backward` for the first, `exposure` source frames long in all.
// Each pixel follows the longest motion near it, so a moving thing smears
// over the still background beside it; samples neither that pixel's motion
// nor the sample's own reaches count as the pixel's own picture.
// `fieldScale` maps plane pixels to the fields' (0.5 for 4:2:0 chroma).
template <typename T>
void blurPlane(const T *src, T *dst, int w, int h, int stride, const Field &forward, const Field &backward,
               double exposure, int maxSamples, double fieldScale);

// Renders `source` blurred into `target` (H.264 in MP4, near lossless,
// 10-bit for deep sources) at the source's own frame rate and display size.
// `progress` gets 0..1 (or -1 while it waits on the source) and returns
// false to stop.
bool render(const QString &source, const QString &target, double exposure, int quality, int detail,
            const std::function<bool(double)> &progress, QString *error);

} // namespace pixelblur

#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

#include <array>
#include <vector>

// Background removal without trained models (A1): a GrabCut graph cut
// between color models of subject and backdrop, carried from frame to
// frame by the last frame's cut; a clean plate difference matte; and the
// matte clean-up passes (guided filter edge refine, shift edge, choke,
// feather, temporal smoothing). Mattes are Grayscale8 pictures, 255 where
// the subject is. Everything here is plain CPU work for a worker thread.
namespace matte {

// The size the cut works at: the longer side, in pixels. Big enough to
// hold a person's outline, small enough for a few frames a second.
constexpr int kWorkSize = 384;

// A brush stroke on one frame: include (subject) or exclude (backdrop),
// its points in fractions of the picture, its radius a fraction of the
// picture's height. A click is a stroke of one point.
struct Stroke {
    bool include = true;
    double radius = 0.02;
    QVector<QPointF> points;
    bool operator==(const Stroke &) const = default;
};
// Strokes keyed by source time (sequence frames into the media), as the
// Remove Background effect stores them in its "strokes" string.
struct KeyStrokes {
    double time = 0;
    QVector<Stroke> strokes;
};
QString strokesToJson(const QVector<KeyStrokes> &keys);
QVector<KeyStrokes> strokesFromJson(const QString &json);

// The picture at the working size, RGB32.
QImage working(const QImage &picture);

// A Gaussian mixture color model (GrabCut's: five components, full
// covariance), fitted by k-means.
struct Gmm {
    static constexpr int K = 5;
    struct Component {
        double weight = 0;
        std::array<double, 3> mean{};
        std::array<double, 9> inverse{}; // inverse covariance
        double logNorm = 0;              // log of weight / sqrt((2 pi)^3 det)
    };
    std::array<Component, K> parts;
    int used = 0;
    // From colors 0..255 (r, g, b triples); false when there are too few.
    bool fit(const std::vector<float> &rgb);
    // -log of the likelihood of a color.
    double cost(const float *c) const;
};
struct Models {
    Gmm subject, backdrop;
    bool valid = false;
};

// The cut on a key frame (picture at working size): include strokes are
// subject, exclude strokes and far edges backdrop; GrabCut refines the
// guess grown from the clicks. Returns 0/255, or a null image with no
// include stroke. `models` gets the fitted color models.
QImage cutKey(const QImage &picture, const QVector<Stroke> &strokes, Models *models = nullptr);
// The next frame's cut, from the frame before (`previousPicture` and its
// `previous` cut): the subject is followed by block matching, then cut
// again in a band round its old edge. Strokes on this frame override.
QImage cutNext(const QImage &picture, const QImage &previousPicture, const QImage &previous, Models &models,
               const QVector<Stroke> &strokes = {});

// Clean plate difference matte: what differs from `plate` (the same shot
// without the subject) by more than `threshold` (0..1 of the color range)
// is kept, `softness` wide; the graph cut then cleans the edge along the
// picture's own edges and specks are dropped.
QImage difference(const QImage &picture, const QImage &plate, double threshold, double softness);

// Edge detail at full size: structures thinner than the working size can
// hold (hair, wires, three-pixel strands) and the gaps between them. Each
// pixel of `picture` (the frame at up to kDetailSize) within `reach` cut
// pixels of the cut's edge is judged on its own, by the color models when
// `plate` is null, else by its difference from the plate (threshold and
// softness as difference()'s). What it adds must join the cut's subject,
// and what it takes away the cut's backdrop, so nothing far from the edge
// changes. Returns 255 where it adds, 0 where it takes away and 128
// elsewhere: the box round the changes, its place in the picture in its
// "detail" text ("x,y,width,height"); a 1 x 1 picture when nothing changes.
constexpr int kDetailSize = 1920;
QImage detail(const QImage &picture, const QImage &cut, const Models &models, const QImage &plate = {}, double threshold = 0.12,
              double softness = 0.08, int reach = 15);
// The cut at the detail's size as detail() sees it (smooth scaling, then
// 0/255 at half), and `matte` with a detail's changes applied.
QImage detailBase(const QImage &cut, QSize size);
QImage withDetail(const QImage &matte, const QImage &detail);
// Color models fitted from a picture and its cut: the subject's colors and
// the backdrop's near it.
Models fitModels(const QImage &picture, const QImage &cut);

// Guided filter edge refine (He, Sun and Tang): the matte follows the
// guide picture's edges, so hair and soft edges keep their detail.
// `radius` in matte pixels, `epsilon` the smoothing (about 1e-4 to 1e-1).
// Only the matte's edges are worked (the rest comes back as it is, as
// the filter would give it); `everywhere` works every pixel (the tests).
QImage guided(const QImage &guide, const QImage &matte, int radius, double epsilon, bool everywhere = false);
// Matte controls, in matte pixels: shift edge grows (positive) or shrinks
// the matte; choke 0..1 hardens the soft edge inward; feather blurs it.
// Like guided(), only the edges are worked unless `everywhere`.
QImage adjust(const QImage &matte, double shift, double choke, double feather, bool everywhere = false);
// Temporal smoothing: a weighted average of neighboring frames' mattes
// (any null ones are skipped), so the edge does not flicker.
QImage blend(const QVector<QImage> &mattes, const QVector<double> &weights);
// The backdrop's mean color: the picture where the matte is clear.
QColor backdrop(const QImage &picture, const QImage &matte);
// Pixels painted by strokes, at a matte's size: 1 include, 2 exclude.
std::vector<uint8_t> paint(const QVector<Stroke> &strokes, int w, int h);

// One-click smart key: the backdrop's color from the picture's border,
// with tolerance and softness set from how much it varies.
struct KeySetup {
    QColor color;
    double tolerance = 30; // percent, as Ultra Key's
    double softness = 12;
    double spill = 50;
    double coverage = 0;   // how much of the border is that color, 0..1
};
KeySetup smartKey(const QImage &picture);

}

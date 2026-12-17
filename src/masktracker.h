#pragma once

#include <QImage>
#include <QVector>

#include <atomic>
#include <functional>

// Effect Controls > Mask Path tracking: follows what's inside an opacity
// mask from frame to frame, as Premiere's Track Selected Mask does. The
// mask is in the layer's own fractions (center, size) with a rotation in
// degrees; each next picture is searched around where the last one was
// for the best match of the area under the mask (mean-removed, so a
// change of light doesn't throw it), at the scales and turns the method
// allows.
namespace masktrack {

enum Method { Location = 0, LocationScale = 1, LocationScaleRotation = 2 };
// Premiere 26's independent check boxes: any mix of Position, Scale and
// Rotation. A method is one of the three above, or kFlagged | flags.
enum Track { TrackPosition = 1, TrackScale = 2, TrackRotation = 4 };
constexpr int kFlagged = 8;
// AI Shape: MobileSAM finds the object again on every frame and the mask
// takes its outline (position, size and shape), not a box moved along
// (Timeline::trackMask runs it; this file's track() doesn't).
constexpr int kShape = 16;
// #106: Perspective (4-corner planar homography tracking).
constexpr int kPerspective = 32;
// What a method tracks, as Track bits (never 0).
int flagsOf(int method);
// The method for a set of Track bits: the plain method when there is one.
int methodOf(int flags);
bool validMethod(int method);

struct Mask {
    double x = 0.5, y = 0.5;          // center, fractions of the layer
    double width = 0.5, height = 0.5; // fractions of the layer
    double rotation = 0;              // degrees
};

// #106: One frame of 4-corner planar perspective tracking (normalized 0..1 corners).
struct PlanarFrame {
    QVector<QPointF> corners; // 4 points in [0..1] x [0..1]
    double confidence = 1.0;  // NCC similarity in [-1..1]
    bool uncertain = false;   // true when confidence drops (e.g. occlusion)
};

// How a track went: refused at the start (tracking position, with nothing
// under the mask to follow: a flat or blank patch), or stopped at the picture where the match
// fell too low to trust (occluded, out of frame, lost), and how good each
// accepted match was (normalized cross-correlation, -1 to 1).
struct Outcome {
    bool weakSeed = false;
    int lostAt = -1; // index of the picture it stopped at, or -1
    QVector<double> confidence;
};

// Follows `start` (as it sits on `first`) through `pictures`, one result per
// picture. Stops early when `cancel` turns true or `progress` returns false,
// and (when it tracks position) at the first picture it loses the mask in.
QVector<Mask> track(const QImage &first, const Mask &start, const std::function<QImage(int)> &picture, int count, int method,
                    const std::function<bool(double)> &progress = {}, Outcome *outcome = nullptr);

// #106: Tracks a 4-corner planar mask via corner NCC + projective homography fit.
QVector<PlanarFrame> trackPerspective(const QImage &first, const QVector<QPointF> &startCorners,
                                      const std::function<QImage(int)> &picture, int count,
                                      const std::function<bool(double)> &progress = {});

}

#pragma once

#include "onnxrt.h"

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

#include <memory>
#include <vector>

// The AI models' pictures in and mattes out (aimodels.h has the models).
// Every call is plain CPU work for a worker thread; none touches Qt's GUI.
namespace aiseg {

// ---- Promptable selection (MobileSAM) ------------------------------------------------

// A picture's embedding: worked out once (a few hundred ms), then each
// prompt on it decodes in a few tens of ms, fast enough to follow the
// pointer.
struct Embedding {
    onnx::Tensor tensor;
    QSize picture; // the picture's size, for the prompts' fractions
};
// Null on failure (no runtime, no model), with why in `error`.
std::shared_ptr<const Embedding> embed(const QImage &picture, QString *error = nullptr);

struct Point {
    QPointF at;   // fractions of the picture
    bool include = true;
};
struct Prompt {
    QVector<Point> points;
    QRectF box;            // fractions; empty for none
    std::vector<float> previous; // an earlier result's lowRes, to refine
};
struct Selection {
    QImage mask;               // Grayscale8, 255 inside, at the size asked for
    std::vector<float> lowRes; // 256 x 256 logits, for the next refinement
    double score = 0;          // the model's own estimate of its quality
    int area = 0;              // pixels inside
};
// The object the prompt points at, its mask at `size` (the picture's
// aspect). One include point and no box: the largest of the guesses the
// model rates near its best (the whole object, not a part of it); more
// points, a box or a previous mask: its single answer.
Selection select(const Embedding &embedding, const Prompt &prompt, QSize size, QString *error = nullptr);

// A point inside a mask near its middle (its centroid when that is
// inside) and the box round it padded 8% (the object moves between
// frames), both in fractions: the prompt that follows an object from one
// frame to the next. False when the mask is empty.
bool maskPrompt(const QImage &mask, QPointF *point, QRectF *box);

// ---- Matting ----------------------------------------------------------------------------

// Each returns a Grayscale8 matte at the picture's size (255 the
// subject), or a null image and why.
// BiRefNet-lite: any subject, fine edges; about a second or more a frame.
QImage subject(const QImage &picture, QString *error = nullptr);
// MODNet: people, light.
QImage portrait(const QImage &picture, QString *error = nullptr);

// Robust Video Matting: people in video, frame after frame in order; it
// carries what it learned from the frames before (four recurrent states).
class VideoMatting {
public:
    // `downsample` sets the size its coarse pass works at (0.25 to 1).
    QImage next(const QImage &picture, double downsample, QString *error = nullptr);
    void reset();

private:
    onnx::Tensor m_state[4];
    QSize m_size;
};
// A downsample ratio for a picture: its coarse pass about 256 to 512
// pixels across, as the model's authors suggest.
double videoDownsample(QSize picture);

}

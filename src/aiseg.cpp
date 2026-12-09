#include "aiseg.h"

#include "aimodels.h"

#include <QCoreApplication>

#include <algorithm>
#include <mutex>
#include <cmath>
#include <limits>

namespace aiseg {

namespace {

constexpr int kSamSide = 1024; // the encoder's input, longer side
constexpr int kLowRes = 256;

// RGB rows of a picture at `size` (scaled smoothly), for filling tensors.
QImage rgb(const QImage &picture, QSize size)
{
    QImage out = picture.size() == size ? picture : picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return out.convertToFormat(QImage::Format_RGB888);
}

// Planar 1 x 3 x h x w: (value / 255 - mean) / std per channel.
onnx::Tensor planar(const QImage &image, const float mean[3], const float std[3])
{
    const int w = image.width(), h = image.height();
    onnx::Tensor t{{1, 3, h, w}, std::vector<float>(size_t(3) * w * h)};
    float *planes[3] = {t.data.data(), t.data.data() + size_t(w) * h, t.data.data() + size_t(2) * w * h};
    for (int y = 0; y < h; ++y) {
        const uchar *row = image.constScanLine(y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                planes[c][size_t(y) * w + x] = (row[x * 3 + c] / 255.0f - mean[c]) / std[c];
    }
    return t;
}

// A 1 x 1 x h x w output (0..1, or logits through a sigmoid) as a matte.
QImage matteOf(const onnx::Tensor &t, bool logits, QSize size)
{
    if (t.shape.size() != 4 || t.shape[1] != 1)
        return {};
    const int h = int(t.shape[2]), w = int(t.shape[3]);
    QImage out(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar *row = out.scanLine(y);
        const float *in = t.data.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const float v = logits ? 1.0f / (1.0f + std::exp(-in[x])) : in[x];
            row[x] = uchar(std::clamp(int(std::lround(v * 255.0f)), 0, 255));
        }
    }
    return out.size() == size ? out : out.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QString noPicture() { return QCoreApplication::translate("AiModels", "There is no picture to work on."); }

}

std::shared_ptr<const Embedding> embed(const QImage &picture, QString *error)
{
    if (picture.isNull()) {
        if (error)
            *error = noPicture();
        return {};
    }
    const auto session = aimodels::session("sam", 0, aimodels::interactiveThreads(), error);
    if (!session)
        return {};
    // The encoder takes the picture with its longer side 1024, as 0..255
    // floats, height x width x 3; it normalizes and pads it itself.
    const QSize size = picture.size().scaled(kSamSide, kSamSide, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    const QImage image = rgb(picture, size);
    onnx::Tensor input{{size.height(), size.width(), 3}, std::vector<float>(size_t(size.width()) * size.height() * 3)};
    for (int y = 0; y < size.height(); ++y) {
        const uchar *row = image.constScanLine(y);
        std::transform(row, row + size.width() * 3, input.data.begin() + ptrdiff_t(y) * size.width() * 3, [](uchar v) { return float(v); });
    }
    std::vector<onnx::Tensor> out;
    if (!session->run({{"input_image", &input}}, {"image_embeddings"}, &out, error))
        return {};
    auto result = std::make_shared<Embedding>();
    result->tensor = std::move(out[0]);
    result->picture = picture.size();
    return result;
}

Selection select(const Embedding &embedding, const Prompt &prompt, QSize size, QString *error)
{
    Selection result;
    if (size.isEmpty() || (prompt.points.isEmpty() && prompt.box.isEmpty()))
        return result;
    const auto session = aimodels::session("sam", 1, aimodels::interactiveThreads(), error);
    if (!session)
        return result;
    // Points in the encoder's input pixels (the longer side 1024).
    const double scale = double(kSamSide) / std::max(1, std::max(embedding.picture.width(), embedding.picture.height()));
    const double pw = embedding.picture.width() * scale, ph = embedding.picture.height() * scale;
    std::vector<float> coords, labels;
    for (const Point &p : prompt.points) {
        coords.push_back(float(std::clamp(p.at.x(), 0.0, 1.0) * pw));
        coords.push_back(float(std::clamp(p.at.y(), 0.0, 1.0) * ph));
        labels.push_back(p.include ? 1.0f : 0.0f);
    }
    if (!prompt.box.isEmpty()) {
        coords.insert(coords.end(), {float(prompt.box.left() * pw), float(prompt.box.top() * ph), float(prompt.box.right() * pw),
                                     float(prompt.box.bottom() * ph)});
        labels.insert(labels.end(), {2.0f, 3.0f});
    } else {
        // No box: a padding point, as SAM's own predictor adds.
        coords.insert(coords.end(), {0.0f, 0.0f});
        labels.push_back(-1.0f);
    }
    const int64_t n = int64_t(labels.size());
    const onnx::Tensor pointCoords{{1, n, 2}, coords}, pointLabels{{1, n}, labels};
    const bool refining = prompt.previous.size() == size_t(kLowRes * kLowRes);
    const onnx::Tensor maskInput{{1, 1, kLowRes, kLowRes}, refining ? prompt.previous : std::vector<float>(size_t(kLowRes * kLowRes), 0.0f)};
    const onnx::Tensor hasMask{{1}, {refining ? 1.0f : 0.0f}};
    const onnx::Tensor original{{2}, {float(size.height()), float(size.width())}};
    std::vector<onnx::Tensor> out;
    if (!session->run({{"image_embeddings", &embedding.tensor},
                       {"point_coords", &pointCoords},
                       {"point_labels", &pointLabels},
                       {"mask_input", &maskInput},
                       {"has_mask_input", &hasMask},
                       {"orig_im_size", &original}},
                      {"masks", "iou_predictions", "low_res_masks"}, &out, error))
        return result;
    const onnx::Tensor &masks = out[0], &scores = out[1], &low = out[2];
    if (masks.shape.size() != 4 || masks.shape[2] != size.height() || masks.shape[3] != size.width())
        return result;
    const int count = int(masks.shape[1]);
    const size_t plane = size_t(size.width()) * size.height();
    // One point is ambiguous (a button, the shirt, the person): of the
    // guesses the model rates nearly as well as its best, the largest, so
    // a click picks the whole object as an editor means it. Its own top
    // rating often goes to a small part (a suit's zip over the astronaut).
    // Several points, a box or a mask to refine: its single answer (0).
    int best = 0;
    const bool single = prompt.points.size() == 1 && prompt.box.isEmpty() && !refining && count >= 4;
    if (single) {
        float top = scores.data[0];
        for (int i = 1; i < count; ++i)
            top = std::max(top, scores.data[size_t(i)]);
        // Nearly the whole picture is the backdrop, not an object.
        qint64 largest = -1;
        int topIndex = 0;
        for (int i = 0; i < count; ++i) {
            if (scores.data[size_t(i)] > scores.data[size_t(topIndex)])
                topIndex = i;
            if (scores.data[size_t(i)] < std::max(top - 0.15f, 0.7f))
                continue;
            const float *m = masks.data.data() + plane * size_t(i);
            const qint64 area = std::count_if(m, m + plane, [](float v) { return v > 0; });
            if (area > largest && area < qint64(plane) * 9 / 10)
                largest = area, best = i;
        }
        if (largest < 0)
            best = topIndex;
    }
    result.score = scores.data[size_t(best)];
    const float *m = masks.data.data() + plane * size_t(best);
    result.mask = QImage(size, QImage::Format_Grayscale8);
    for (int y = 0; y < size.height(); ++y) {
        uchar *row = result.mask.scanLine(y);
        for (int x = 0; x < size.width(); ++x) {
            const bool inside = m[size_t(y) * size.width() + x] > 0;
            row[x] = inside ? 255 : 0;
            result.area += inside;
        }
    }
    const size_t lowPlane = size_t(kLowRes * kLowRes);
    if (low.data.size() >= lowPlane * size_t(best + 1))
        result.lowRes.assign(low.data.begin() + ptrdiff_t(lowPlane * best), low.data.begin() + ptrdiff_t(lowPlane * (best + 1)));
    return result;
}

bool maskPrompt(const QImage &matte, QPointF *point, QRectF *box)
{
    const int w = matte.width(), h = matte.height();
    double sx = 0, sy = 0;
    qint64 count = 0;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        const uchar *row = matte.constScanLine(y);
        for (int x = 0; x < w; ++x)
            if (row[x] > 127) {
                sx += x;
                sy += y;
                ++count;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
    }
    if (count == 0)
        return false;
    int cx = int(sx / double(count)), cy = int(sy / double(count));
    if (matte.constScanLine(cy)[cx] <= 127) {
        // A ring or a C: the inside pixel nearest the centroid.
        qint64 best = std::numeric_limits<qint64>::max();
        int bx = cx, by = cy;
        for (int y = y0; y <= y1; ++y) {
            const uchar *row = matte.constScanLine(y);
            for (int x = x0; x <= x1; ++x)
                if (row[x] > 127) {
                    const qint64 d = qint64(x - cx) * (x - cx) + qint64(y - cy) * (y - cy);
                    if (d < best)
                        best = d, bx = x, by = y;
                }
        }
        cx = bx, cy = by;
    }
    *point = QPointF((cx + 0.5) / w, (cy + 0.5) / h);
    // The box a little larger: the object moves between frames.
    const double padX = std::max(2.0, (x1 - x0) * 0.08), padY = std::max(2.0, (y1 - y0) * 0.08);
    *box = QRectF(QPointF(std::max(0.0, (x0 - padX) / w), std::max(0.0, (y0 - padY) / h)),
                  QPointF(std::min(1.0, (x1 + 1 + padX) / w), std::min(1.0, (y1 + 1 + padY) / h)));
    return true;
}

QImage subject(const QImage &picture, QString *error)
{
    if (picture.isNull()) {
        if (error)
            *error = noPicture();
        return {};
    }
    const auto session = aimodels::session("birefnet", 0, aimodels::backgroundThreads(), error);
    if (!session)
        return {};
    static const float mean[3] = {0.485f, 0.456f, 0.406f}, std[3] = {0.229f, 0.224f, 0.225f};
    const onnx::Tensor input = planar(rgb(picture, QSize(1024, 1024)), mean, std);
    std::vector<onnx::Tensor> out;
    // One run at a time, whatever asks (two clips analyzing at once): each
    // takes gigabytes while it works.
    static std::mutex oneAtATime;
    std::lock_guard<std::mutex> guard(oneAtATime);
    if (!session->run({{"input_image", &input}}, {"output_image"}, &out, error))
        return {};
    return matteOf(out[0], true, picture.size());
}

QImage portrait(const QImage &picture, QString *error)
{
    if (picture.isNull()) {
        if (error)
            *error = noPicture();
        return {};
    }
    const auto session = aimodels::session("modnet", 0, aimodels::backgroundThreads(), error);
    if (!session)
        return {};
    // About 512 on the longer side, both sides a multiple of 32.
    const QSize near = picture.size().scaled(512, 512, Qt::KeepAspectRatio);
    const QSize size(std::max(32, int(std::lround(near.width() / 32.0)) * 32), std::max(32, int(std::lround(near.height() / 32.0)) * 32));
    static const float mean[3] = {0.5f, 0.5f, 0.5f}, std[3] = {0.5f, 0.5f, 0.5f};
    const onnx::Tensor input = planar(rgb(picture, size), mean, std);
    std::vector<onnx::Tensor> out;
    if (!session->run({{"input", &input}}, {"output"}, &out, error))
        return {};
    return matteOf(out[0], false, picture.size());
}

double videoDownsample(QSize picture)
{
    const int side = std::max(picture.width(), picture.height());
    return std::clamp(384.0 / std::max(1, side), 0.25, 1.0);
}

void VideoMatting::reset()
{
    for (onnx::Tensor &t : m_state)
        t = onnx::Tensor{};
    m_size = {};
}

QImage VideoMatting::next(const QImage &picture, double downsample, QString *error)
{
    if (picture.isNull()) {
        if (error)
            *error = noPicture();
        return {};
    }
    const auto session = aimodels::session("rvm", 0, aimodels::backgroundThreads(), error);
    if (!session)
        return {};
    // Its inputs are even-sized multiples it can halve four times cleanly.
    const QSize size(std::max(16, picture.width() / 2 * 2), std::max(16, picture.height() / 2 * 2));
    if (size != m_size)
        reset();
    m_size = size;
    static const float mean[3] = {0, 0, 0}, std[3] = {1, 1, 1};
    const onnx::Tensor input = planar(rgb(picture, size), mean, std);
    // The first frame starts from empty states (1 x 1 x 1 x 1 zeros).
    for (onnx::Tensor &t : m_state)
        if (t.shape.empty())
            t = onnx::Tensor{{1, 1, 1, 1}, {0.0f}};
    const onnx::Tensor ratio{{1}, {float(std::clamp(downsample, 0.1, 1.0))}};
    std::vector<onnx::Tensor> out;
    if (!session->run({{"src", &input}, {"r1i", &m_state[0]}, {"r2i", &m_state[1]}, {"r3i", &m_state[2]}, {"r4i", &m_state[3]},
                       {"downsample_ratio", &ratio}},
                      {"pha", "r1o", "r2o", "r3o", "r4o"}, &out, error)) {
        reset();
        return {};
    }
    for (int i = 0; i < 4; ++i)
        m_state[i] = std::move(out[size_t(i + 1)]);
    return matteOf(out[0], false, picture.size());
}

}

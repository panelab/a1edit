#include "objectpicker.h"

#include "aimodels.h"
#include "objectmask.h"
#include "parallel.h"

#include <QCoreApplication>
#include <QThreadPool>

#include <cmath>

namespace {

constexpr int kSmartSide = 1024;  // the picture the model sees
constexpr int kBasicSide = 480;   // the graph cut's
constexpr int kMaskSide = 512;    // masks and their red pictures
constexpr int kMaxPoints = 24;    // the model's prompt, at most

QImage maskImage(const objectmask::Selection &s)
{
    QImage out(s.width, s.height, QImage::Format_Grayscale8);
    for (int y = 0; y < s.height; ++y) {
        uchar *row = out.scanLine(y);
        for (int x = 0; x < s.width; ++x)
            row[x] = s.inside[size_t(y) * s.width + x] ? 255 : 0;
    }
    return out;
}

// A stroke's points, at most `most` of them spread along it, as prompts.
QVector<aiseg::Point> spread(const QVector<QPointF> &points, bool include, int most)
{
    QVector<aiseg::Point> out;
    if (points.isEmpty())
        return out;
    const int n = int(points.size());
    const int take = std::min(n, most);
    for (int i = 0; i < take; ++i) {
        const int at = take == 1 ? 0 : int(std::lround(double(i) * (n - 1) / (take - 1)));
        out.append(aiseg::Point{points[at], include});
    }
    return out;
}

}

ObjectPicker::ObjectPicker(Timeline *timeline, QObject *parent) : QObject(parent), m_timeline(timeline) {}

ObjectPicker::~ObjectPicker()
{
    // A job still running finds its generation stale and posts nothing.
    ++m_generation;
}

void ObjectPicker::setBusy(bool busy)
{
    if (m_busy != busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

void ObjectPicker::prepare(int id, qint64 frame)
{
    if (!m_timeline)
        return;
    if (id <= 0)
        id = m_timeline->objectMaskTarget(frame);
    const bool smart = aimodels::installed("sam") && onnx::available();
    if (id == m_clip && frame == m_frame && smart == m_smart && m_state != "failed" && !m_state.isEmpty())
        return;
    ++m_generation;
    m_clip = id;
    m_frame = frame;
    m_smart = smart;
    m_points.clear();
    m_lowRes.clear();
    m_strokes.clear();
    m_box = {};
    m_queue.clear();
    m_pendingHover.reset();
    m_problem.clear();
    if (!m_selectionImage.isNull()) {
        m_selectionImage = {};
        ++m_selectionRevision;
        emit selectionChanged();
    }
    if (!m_hoverImage.isNull()) {
        m_hoverImage = {};
        ++m_hoverRevision;
        emit hoverChanged();
    }
    if (!id) {
        m_state.clear();
        m_problem = tr("No video clip with Opacity under the playhead.");
        emit stateChanged();
        return;
    }
    m_state = "preparing";
    emit stateChanged();
    Job job;
    job.kind = Job::Prepare;
    job.scene = m_timeline->scene();
    post(std::move(job));
}

void ObjectPicker::hover(double fx, double fy)
{
    if (m_state != "ready" && m_state != "preparing")
        return;
    if (fx < 0 || fy < 0 || fx > 1 || fy > 1) {
        leave();
        return;
    }
    Job job;
    job.kind = Job::Hover;
    job.at = QPointF(fx, fy);
    job.prompt.points = {aiseg::Point{job.at, true}};
    post(std::move(job));
}

void ObjectPicker::leave()
{
    m_pendingHover.reset();
    if (!m_hoverImage.isNull()) {
        m_hoverImage = {};
        ++m_hoverRevision;
        emit hoverChanged();
    }
}

void ObjectPicker::click(double fx, double fy, const QString &mode)
{
    if (!m_clip || fx < 0 || fy < 0 || fx > 1 || fy > 1)
        return;
    const bool fresh = mode == "new" || (m_points.isEmpty() && m_box.isEmpty());
    const bool include = mode != "subtract";
    if (fresh && !include)
        return; // nothing to take from
    QVariantList one{QVariantMap{{"x", fx}, {"y", fy}}};
    if (fresh) {
        m_points.clear();
        m_lowRes.clear();
        m_strokes.clear();
        m_box = {};
        m_first = QPointF(fx, fy);
    }
    stroke(one, include, 0.012);
}

void ObjectPicker::box(double x0, double y0, double x1, double y1)
{
    const QRectF r = QRectF(QPointF(std::clamp(std::min(x0, x1), 0.0, 1.0), std::clamp(std::min(y0, y1), 0.0, 1.0)),
                            QPointF(std::clamp(std::max(x0, x1), 0.0, 1.0), std::clamp(std::max(y0, y1), 0.0, 1.0)));
    if (!m_clip || r.width() < 0.005 || r.height() < 0.005)
        return;
    m_points.clear();
    m_lowRes.clear();
    m_first = r.center();
    m_box = r;
    // The graph cut: the box's middle as a painted stroke, its rim outside.
    m_strokes = {matte::Stroke{true, std::clamp(std::min(r.width(), r.height()) / 6, 0.004, 0.1), {r.center()}},
                 matte::Stroke{false, 0.004, {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()}}};
    Job job;
    job.kind = Job::Commit;
    job.at = m_first;
    job.fresh = false; // the graph cut takes the strokes, not a click
    job.prompt.box = r;
    job.strokes = m_strokes;
    m_pendingHover.reset();
    post(std::move(job));
}

void ObjectPicker::stroke(const QVariantList &points, bool include, double radius)
{
    if (!m_clip || points.isEmpty())
        return;
    QVector<QPointF> at;
    for (const QVariant &p : points) {
        const QVariantMap m = p.toMap();
        at.append(QPointF(std::clamp(m.value("x").toDouble(), 0.0, 1.0), std::clamp(m.value("y").toDouble(), 0.0, 1.0)));
    }
    const bool fresh = m_points.isEmpty() && m_box.isEmpty();
    if (fresh && !include)
        return;
    if (fresh)
        m_first = at.first();
    // The model: the stroke as a few points (a click is one).
    m_points += spread(at, include, at.size() > 1 ? 6 : 1);
    if (m_points.size() > kMaxPoints)
        m_points.erase(m_points.begin() + 1, m_points.begin() + (m_points.size() - kMaxPoints + 1)); // the first click stays
    // The graph cut: the stroke as painted.
    m_strokes.append(matte::Stroke{include, std::clamp(radius, 0.002, 0.2), at});
    Job job;
    job.kind = Job::Commit;
    job.at = m_first;
    job.fresh = fresh;
    job.prompt.points = m_points;
    job.prompt.box = m_box;
    if (!fresh)
        job.prompt.previous = m_lowRes;
    job.strokes = m_strokes;
    m_pendingHover.reset();
    post(std::move(job));
}

void ObjectPicker::clear()
{
    m_box = {};
    m_points.clear();
    m_lowRes.clear();
    m_strokes.clear();
    if (!m_selectionImage.isNull()) {
        m_selectionImage = {};
        ++m_selectionRevision;
        emit selectionChanged();
    }
}

void ObjectPicker::reset()
{
    ++m_generation;
    m_queue.clear();
    m_pendingHover.reset();
    m_clip = 0;
    m_frame = -1;
    m_state.clear();
    m_problem.clear();
    clear();
    leave();
    emit stateChanged();
}

void ObjectPicker::post(Job job)
{
    job.generation = m_generation;
    if (job.kind == Job::Hover)
        m_pendingHover = std::make_unique<Job>(std::move(job));
    else
        m_queue.push_back(std::move(job));
    drain();
}

// The next job: prepares and commits in order, then the newest hover.
void ObjectPicker::drain()
{
    if (m_running)
        return;
    Job job;
    if (!m_queue.empty()) {
        job = std::move(m_queue.front());
        m_queue.pop_front();
    } else if (m_pendingHover) {
        job = std::move(*m_pendingHover);
        m_pendingHover.reset();
    } else {
        setBusy(false);
        return;
    }
    if (job.generation != m_generation) {
        drain();
        return;
    }
    m_running = true;
    if (job.kind != Job::Hover)
        setBusy(true);
    QThreadPool::globalInstance()->start([self = QPointer<ObjectPicker>(this), job = std::move(job), shared = m_shared,
                                          lock = m_lock, clip = m_clip, frame = m_frame, smart = m_smart] {
        becomeBackgroundThread();
        // Results come back to the interface thread as one call.
        std::function<void()> deliver;
        {
            std::lock_guard<std::mutex> guard(*lock);
            if (job.kind == Job::Prepare) {
                Frame next;
                next.generation = job.generation;
                next.clip = clip;
                next.frame = frame;
                QString problem;
                next.ready = Timeline::objectPicture(job.scene, clip, frame, smart ? kSmartSide : kBasicSide, &next.picture, &next.geometry);
                if (!next.ready)
                    problem = tr("The clip shows nothing at this frame.");
                bool usedModel = smart;
                if (next.ready && smart) {
                    next.embedding = aiseg::embed(next.picture, &problem);
                    if (!next.embedding) {
                        // The model failed: the graph cut on a smaller picture.
                        usedModel = false;
                        next.picture = next.picture.scaled(next.picture.size().scaled(kBasicSide, kBasicSide, Qt::KeepAspectRatio),
                                                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                        next.geometry.frame = next.picture.size();
                    }
                }
                *shared = next;
                const bool ok = next.ready;
                deliver = [self, generation = job.generation, ok, usedModel, problem] {
                    if (!self || generation != self->m_generation)
                        return;
                    self->m_state = ok ? "ready" : "failed";
                    self->m_smart = usedModel;
                    self->m_problem = problem;
                    emit self->stateChanged();
                };
            } else if (shared->generation == job.generation && shared->ready) {
                const Frame &f = *shared;
                const QSize maskSize = f.picture.size().scaled(kMaskSide, kMaskSide, Qt::KeepAspectRatio);
                objectmask::Selection selection;
                std::vector<float> lowRes;
                QString problem;
                if (f.embedding) {
                    const aiseg::Selection found = aiseg::select(*f.embedding, job.prompt, maskSize, &problem);
                    if (!found.mask.isNull())
                        selection = objectmask::fromMask(found.mask, job.at);
                    lowRes = found.lowRes;
                } else if (job.kind == Job::Hover || job.fresh) {
                    const QPointF at = job.at;
                    selection = objectmask::select(f.picture, QPoint(int(at.x() * f.picture.width()), int(at.y() * f.picture.height())));
                } else {
                    const QImage cut = matte::cutKey(matte::working(f.picture), job.strokes);
                    if (!cut.isNull())
                        selection = objectmask::fromMask(cut, job.at);
                }
                const QImage mask = selection.area > 0 ? maskImage(selection) : QImage();
                if (job.kind == Job::Hover) {
                    // Nothing standing out (or the whole frame) shows nothing.
                    const int total = selection.width * selection.height;
                    const bool shown = total > 0 && selection.area >= std::max(12, total / 2000) && selection.area <= total * 0.97;
                    const QImage red = shown ? tint(mask, 80) : QImage();
                    deliver = [self, generation = job.generation, red] {
                        if (!self || generation != self->m_generation)
                            return;
                        self->m_hoverImage = red;
                        ++self->m_hoverRevision;
                        emit self->hoverChanged();
                    };
                } else {
                    const QVariantMap values = Timeline::objectMaskValues(selection, f.geometry, f.embedding ? 128 : 64, &problem);
                    const QImage red = values.isEmpty() ? QImage() : tint(mask, 110);
                    deliver = [self, generation = job.generation, values, red, lowRes, problem, clip = f.clip, frame = f.frame] {
                        if (!self || generation != self->m_generation)
                            return;
                        if (values.isEmpty()) {
                            if (!problem.isEmpty())
                                emit self->message(problem);
                            return;
                        }
                        self->m_lowRes = lowRes;
                        self->m_selectionImage = red;
                        ++self->m_selectionRevision;
                        emit self->selectionChanged();
                        if (self->m_timeline) {
                            const QVariantMap done = self->m_timeline->applyObjectMask(clip, frame, values);
                            if (!done.isEmpty())
                                emit self->applied(clip, done);
                        }
                    };
                }
            }
        }
        QMetaObject::invokeMethod(qApp, [self, deliver] {
            if (deliver)
                deliver();
            if (self) {
                self->m_running = false;
                self->drain();
            }
        }, Qt::QueuedConnection);
    });
}

// The mask in red: a translucent fill and a solid edge two pixels wide.
QImage ObjectPicker::tint(const QImage &mask, int fillAlpha)
{
    if (mask.isNull())
        return {};
    const int w = mask.width(), h = mask.height();
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && mask.constScanLine(y)[x] > 127; };
    const QRgb fill = qPremultiply(qRgba(255, 48, 48, fillAlpha));
    const QRgb edge = qPremultiply(qRgba(255, 70, 70, 235));
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (!inside(x, y))
                continue;
            const bool border = !inside(x - 1, y) || !inside(x + 1, y) || !inside(x, y - 1) || !inside(x, y + 1) || !inside(x - 2, y)
                                || !inside(x + 2, y) || !inside(x, y - 2) || !inside(x, y + 2);
            row[x] = border ? edge : fill;
        }
    }
    return out;
}

QImage ObjectPickerImages::requestImage(const QString &id, QSize *size, const QSize &)
{
    QImage image;
    if (m_picker)
        image = id.startsWith("selection") ? m_picker->selectionImage() : m_picker->hoverImage();
    if (image.isNull()) {
        image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    }
    if (size)
        *size = image.size();
    return image;
}

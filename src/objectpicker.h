#pragma once

#include "aiseg.h"
#include "matte.h"
#include "timeline.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QVariantList>

#include <deque>
#include <memory>
#include <mutex>

// The Object Mask tool's live side on the Program Monitor (registered as
// "objectPicker"): with the tool up, the frame under the playhead is
// prepared in the background (the clip alone rendered, and with MobileSAM
// installed, its embedding); then the object under the pointer shows in
// red as it moves, a click masks it (the clip's Opacity mask, one undo
// step), and the Add and Subtract brushes (or Shift and Alt) paint more
// of it in or take it away, each stroke one undo step. Without the model
// it falls back to the color graph cut (objectmask.h, matte.h).
// The red pictures come from the "objectmask" image provider:
// image://objectmask/selection/<revision> and .../hover/<revision>.
class ObjectPicker : public QObject {
    Q_OBJECT
    // "", "preparing", "ready" or "failed".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // The AI model is doing the selecting (else the color graph cut).
    Q_PROPERTY(bool smart READ smart NOTIFY stateChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int clip READ clip NOTIFY stateChanged)
    Q_PROPERTY(int selectionRevision READ selectionRevision NOTIFY selectionChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(int hoverRevision READ hoverRevision NOTIFY hoverChanged)
    Q_PROPERTY(bool hasHover READ hasHover NOTIFY hoverChanged)

public:
    explicit ObjectPicker(Timeline *timeline, QObject *parent = nullptr);
    ~ObjectPicker() override;

    QString state() const { return m_state; }
    bool smart() const { return m_smart; }
    QString problem() const { return m_problem; }
    bool busy() const { return m_busy; }
    int clip() const { return m_clip; }
    int selectionRevision() const { return m_selectionRevision; }
    bool hasSelection() const { return !m_selectionImage.isNull(); }
    int hoverRevision() const { return m_hoverRevision; }
    bool hasHover() const { return !m_hoverImage.isNull(); }
    QImage selectionImage() const { return m_selectionImage; }
    QImage hoverImage() const { return m_hoverImage; }

    // Gets the frame ready for clip `id` (0: the clip Object Mask would
    // pick at `frame`). The same clip and frame again does nothing.
    Q_INVOKABLE void prepare(int id, qint64 frame);
    // The pointer at (fx, fy), fractions of the sequence frame: the object
    // there shows in red (the newest position wins; older ones are
    // skipped while one is worked out).
    Q_INVOKABLE void hover(double fx, double fy);
    Q_INVOKABLE void leave();
    // A click: "new" picks the object there (replacing the selection);
    // "add" and "subtract" grow or cut the selection at that point.
    Q_INVOKABLE void click(double fx, double fy, const QString &mode);
    // A box dragged round the object (fractions of the sequence frame): the
    // object inside it, replacing the selection; later strokes refine it.
    Q_INVOKABLE void box(double x0, double y0, double x1, double y1);
    // A brush stroke ({x, y} fractions of the sequence frame) adding to or
    // taking from the selection; `radius` a fraction of the frame height.
    Q_INVOKABLE void stroke(const QVariantList &points, bool include, double radius);
    // Forgets the selection (the mask on the clip stays).
    Q_INVOKABLE void clear();
    // The tool was put down: everything goes, the worker stops.
    Q_INVOKABLE void reset();

signals:
    void stateChanged();
    void busyChanged();
    void selectionChanged();
    void hoverChanged();
    // The mask went onto clip `id` (values as Timeline::objectMask's).
    void applied(int id, const QVariantMap &values);
    void message(const QString &text);

private:
    // What the worker shares with the interface thread.
    struct Frame {
        int generation = 0;
        int clip = 0;
        qint64 frame = 0;
        QImage picture; // the sequence frame, the clip alone
        Timeline::ObjectGeometry geometry;
        std::shared_ptr<const aiseg::Embedding> embedding;
        bool ready = false;
    };
    struct Job {
        enum Kind { Prepare, Hover, Commit } kind = Hover;
        int generation = 0;
        SequenceSet scene;
        QPointF at;
        aiseg::Prompt prompt;            // with the model
        QVector<matte::Stroke> strokes;  // without it
        bool fresh = true;               // a new object, not a refinement
    };
    void post(Job job);
    void drain();
    void run(const Job &job);
    static QImage tint(const QImage &mask, int fillAlpha);
    void setBusy(bool busy);

    QPointer<Timeline> m_timeline;
    QString m_state, m_problem;
    bool m_smart = false, m_busy = false;
    int m_clip = 0;
    qint64 m_frame = -1;
    int m_generation = 0;
    // The selection so far, on the interface thread.
    QVector<aiseg::Point> m_points;
    std::vector<float> m_lowRes;
    QVector<matte::Stroke> m_strokes;
    QPointF m_first; // the click that picked the object
    QRectF m_box;    // the box dragged round it, if it was
    QImage m_selectionImage, m_hoverImage;
    int m_selectionRevision = 0, m_hoverRevision = 0;

    // The worker: one job at a time in order, except that only the newest
    // hover waits (a stale one is dropped).
    std::shared_ptr<std::mutex> m_lock = std::make_shared<std::mutex>();
    std::shared_ptr<Frame> m_shared = std::make_shared<Frame>();
    std::deque<Job> m_queue;
    std::unique_ptr<Job> m_pendingHover;
    bool m_running = false;
};

// Serves ObjectPicker's red pictures.
class ObjectPickerImages : public QQuickImageProvider {
public:
    explicit ObjectPickerImages(ObjectPicker *picker) : QQuickImageProvider(QQuickImageProvider::Image), m_picker(picker) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;

private:
    QPointer<ObjectPicker> m_picker;
};

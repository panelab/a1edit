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
class ObjectPicker : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool smart READ smart NOTIFY stateChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int clip READ clip NOTIFY stateChanged)
    Q_PROPERTY(int selectionRevision READ selectionRevision NOTIFY selectionChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(int hoverRevision READ hoverRevision NOTIFY hoverChanged)
    Q_PROPERTY(bool hasHover READ hasHover NOTIFY hoverChanged)
public:
    explicit ObjectPicker(Timeline *timeline, QObject *parent = nullptr); ~ObjectPicker() override;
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
    Q_INVOKABLE void prepare(int id, qint64 frame);
    Q_INVOKABLE void hover(double fx, double fy);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void click(double fx, double fy, const QString &mode);
    Q_INVOKABLE void box(double x0, double y0, double x1, double y1);
    Q_INVOKABLE void stroke(const QVariantList &points, bool include, double radius);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void reset();
signals:
    void stateChanged(); void busyChanged(); void selectionChanged(); void hoverChanged();
    void applied(int id, const QVariantMap &values); void message(const QString &text);
private:
    struct Frame {
        int generation = 0;
        int clip = 0;
        qint64 frame = 0;
        QImage picture;
        Timeline::ObjectGeometry geometry;
        std::shared_ptr<const aiseg::Embedding> embedding;
        bool ready = false;
    };
    struct Job {
        enum Kind { Prepare, Hover, Commit } kind = Hover;
        int generation = 0;
        SequenceSet scene;
        QPointF at;
        aiseg::Prompt prompt;
        QVector<matte::Stroke> strokes;
        bool fresh = true;
    };
    void post(Job job); void drain(); void run(const Job &job);
    static QImage tint(const QImage &mask, int fillAlpha);
    void setBusy(bool busy);
    QPointer<Timeline> m_timeline;
    QString m_state, m_problem;
    bool m_smart = false, m_busy = false;
    int m_clip = 0;
    qint64 m_frame = -1;
    int m_generation = 0;
    QVector<aiseg::Point> m_points;
    std::vector<float> m_lowRes;
    QVector<matte::Stroke> m_strokes;
    QPointF m_first;
    QRectF m_box;
    QImage m_selectionImage, m_hoverImage;
    int m_selectionRevision = 0, m_hoverRevision = 0;
    std::shared_ptr<std::mutex> m_lock = std::make_shared<std::mutex>();
    std::shared_ptr<Frame> m_shared = std::make_shared<Frame>();
    std::deque<Job> m_queue;
    std::unique_ptr<Job> m_pendingHover;
    bool m_running = false;
};
class ObjectPickerImages : public QQuickImageProvider {
public:
    explicit ObjectPickerImages(ObjectPicker *picker) : QQuickImageProvider(QQuickImageProvider::Image), m_picker(picker) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
private:
    QPointer<ObjectPicker> m_picker;
};

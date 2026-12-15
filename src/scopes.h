#pragma once
#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QQuickPaintedItem>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
class QThread;
namespace scopes {
double pqOf(double nits);
}

class ScopeSource : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool picking READ picking NOTIFY pickingChanged)
    Q_PROPERTY(QString pickPurpose READ pickPurpose NOTIFY pickingChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY frameChanged)
public:
    ScopeSource();
    static ScopeSource *instance();
    QImage frame() const { return m_frame; }
    bool hasFrame() const { return !m_frame.isNull(); }
    void deliver(const QImage &image, const QRectF &covered = QRectF(0, 0, 1, 1), int transfer = 0);
    int transfer() const { return m_transfer; }
    void deliverLater(std::function<void()> job);
    bool wanted() const { return m_viewers.load() > 0; }
    void addViewer() {
        if (++m_viewers == 1) emit wantedChanged();
    }
    void removeViewer() {
        if (--m_viewers == 0) emit wantedChanged();
    }
    Q_INVOKABLE void watch(bool on) { on ? addViewer() : removeViewer(); }
    bool picking() const { return !m_purpose.isEmpty(); }
    QString pickPurpose() const { return m_purpose; }
    Q_INVOKABLE void startPick(const QString &purpose);
    Q_INVOKABLE void cancelPick();
    Q_INVOKABLE void pick(double x, double y, int radius = -1);
    Q_INVOKABLE QColor colorAt(double x, double y) const {
        return sample(m_frame, (x - m_covered.x()) / std::max(1e-9, m_covered.width()), (y - m_covered.y()) / std::max(1e-9, m_covered.height()), 2);
    }
    static QColor sample(const QImage &frame, double x, double y, int radius);
    static QColor samplePixels(const QImage &frame, double x, double y, int radius);
    Q_INVOKABLE QVariantMap levels() const { return levelsOf(m_frame); }
    static QVariantMap levelsOf(const QImage &frame);
    Q_INVOKABLE QVariantMap cost() const { return {{"guiMs", s_guiNs.load() / 1e6}, {"paintMs", s_paintNs.load() / 1e6}, {"plots", s_plots.load()}}; }
    Q_INVOKABLE void resetCost() { s_guiNs = 0; s_paintNs = 0; s_plots = 0; }
    static inline std::atomic<qint64> s_guiNs{0}, s_paintNs{0}, s_plots{0};
    static class QThreadPool *pool();
signals:
    void frameChanged(); void pickingChanged(); void wantedChanged(); void picked(const QString &purpose, const QColor &color);
private:
    QImage m_frame;
    int m_transfer = 0;
    QImage m_full;
    QRectF m_covered{0, 0, 1, 1};
    std::atomic<int> m_viewers{0};
    struct Feed;
    std::shared_ptr<Feed> m_feed;
    QString m_purpose;
    bool m_pending = false;
    QPointF m_pendingAt;
    int m_pendingRadius = -1;
};
class ScopeItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY brightnessChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
    Q_PROPERTY(QString paradeType READ paradeType WRITE setParadeType NOTIFY optionsChanged)
    Q_PROPERTY(QString colorspace READ colorspace WRITE setColorspace NOTIFY optionsChanged)
    Q_PROPERTY(QString scale READ scale WRITE setScale NOTIFY optionsChanged)
    Q_PROPERTY(bool clamp READ clamp WRITE setClamp NOTIFY optionsChanged)
    Q_PROPERTY(double overlayOpacity READ overlayOpacity WRITE setOverlayOpacity NOTIFY optionsChanged)
    Q_PROPERTY(bool hueAngles READ hueAngles WRITE setHueAngles NOTIFY optionsChanged)
    Q_PROPERTY(bool minMax READ minMax WRITE setMinMax NOTIFY optionsChanged)
    Q_PROPERTY(double referenceWhite READ referenceWhite WRITE setReferenceWhite NOTIFY optionsChanged)
public:
    explicit ScopeItem(QQuickItem *parent = nullptr); ~ScopeItem() override;
    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    double brightness() const { return m_brightness; }
    void setBrightness(double value);
    bool hasFrame() const { return !m_shown.image.isNull(); }
    QString paradeType() const { return m_options.paradeType; }
    void setParadeType(const QString &type);
    QString colorspace() const { return m_options.colorspace; }
    void setColorspace(const QString &space);
    QString scale() const { return m_scale; }
    void setScale(const QString &scale);
    bool clamp() const { return m_options.clamp; }
    void setClamp(bool on);
    double overlayOpacity() const { return m_options.overlay; }
    void setOverlayOpacity(double value);
    bool hueAngles() const { return m_options.hueAngles; }
    void setHueAngles(bool on);
    bool minMax() const { return m_options.minMax; }
    void setMinMax(bool on);
    double referenceWhite() const { return m_options.referenceWhite; }
    void setReferenceWhite(double level); void paint(QPainter *painter) override;
    Q_INVOKABLE double levelY(double level) const;
    Q_INVOKABLE QPointF huePoint(double hueDegrees, double fraction) const;
    struct Options {
        QString colorspace = "rec709";
        bool clamp = true;
        double brightness = 1;
        double overlay = 1;
        bool hueAngles = false;
        bool minMax = false;
        double referenceWhite = -1;
        QString paradeType = "rgb";
        int transfer = 0;
        bool operator==(const Options &) const = default;
    };
    struct Request {
        QImage frame;
        QString mode;
        Options options;
        QString scale = "8bit";
        QSizeF size;
        QSize device;
        qreal devicePixelRatio = 1;
        QTransform transform;
        QPainter::RenderHints hints;
        QFont font;
    };
    struct Plot {
        QImage image;
        QVector<int> hist[4];
        QString mode;
        Options options;
        QImage view;
        Request drawn;
        QThread *thread = nullptr;
        float minLevel = 0, maxLevel = 0;
    };
    static Plot compute(const Request &request);
    static double pqNits(double level);
    static Plot compute(const QImage &frame, const QString &mode, const Options &options) { return compute(Request{frame, mode, options}); }
    static void draw(QPainter *painter, const QRectF &bounds, const Plot &plot, const QString &scale);
    class Plotter {
    public:
        explicit Plotter(std::function<void(Plot &&)> ready); ~Plotter(); void request(const Request &request);
        void request(const QImage &frame, const QString &mode, const Options &options) { request(Request{frame, mode, options}); }
        bool busy() const;
    private:
        struct State;
        static void start(const std::shared_ptr<State> &state, const Request &request);
        std::shared_ptr<State> m_state;
    };
    static void weights(const QString &colorspace, float &kr, float &kb);
    static QImage waveform(const QImage &frame, bool rgb, double brightness);
    static QImage parade(const QImage &frame, double brightness, bool ycbcr = false);
    static QImage vectorscope(const QImage &frame, double brightness);
    static QVector<int> histogram(const QImage &frame, int channel);
    static QImage waveform(const QImage &frame, const QString &type, const Options &options);
    static QImage parade(const QImage &frame, const Options &options);
    static QImage vectorscope(const QImage &frame, bool hls, const Options &options);
    static QVector<int> histogram(const QImage &frame, int channel, const QString &colorspace);
    static QImage texture(const QImage &frame, const Options &options);
signals:
    void modeChanged(); void brightnessChanged(); void hasFrameChanged(); void optionsChanged();
protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;
private:
    void rebuild();
    static void paintGraticule(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale);
    static void paintVectorscope(QPainter *painter, const QRectF &area, const Plot &plot);
    static void paintHistogram(QPainter *painter, const QRectF &area, const Plot &plot, const QString &scale);
    QString m_mode = "waveform";
    double m_brightness = 1;
    Options m_options;
    QString m_scale = "8bit";
    Plot m_shown; Plotter m_plotter;
    bool m_viewing = false;
    Request m_painted; Request m_asked;
    bool m_redrawPosted = false;
};

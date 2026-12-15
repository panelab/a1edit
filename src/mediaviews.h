#pragma once
#include "timelinestate.h"
#include <QCache>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <QQuickPaintedItem>
#include <QSet>
#include <QThreadPool>
#include <QVector>
class ThumbnailProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static QImage render(const QString &path, qint64 us, QSize size, bool keyframe = false);
    static void setCacheLimit(int count);
};
class LookPreviewProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static QImage render(const QString &path, qint64 us, const QString &look, QSize size);
};
class SequenceThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static void setScene(const SequenceSet &scene);
    static QImage render(int sequenceId, qint64 us, const QString &mode, QSize size);
};
class SourceFxThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static QImage render(const QString &path, qint64 us, QSize size);
};
class FxPreviewProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
class WaveformItem;
class WaveformStore : public QObject {
    Q_OBJECT
public:
    static WaveformStore *instance();
    QVector<float> peaks(const QString &path, int channel = -1);
    static QVector<float> compute(const QString &path);
    static constexpr int kBucketsPerSecond = 100;
    void setOptions(bool multithreaded, bool nextToMedia, const QString &cacheFolder);
    QString cacheFileFor(const QString &path) const;
    Q_INVOKABLE void forget(const QString &path);
    void setLive(const QString &path, const QVector<float> &peaks);
    bool appendLive(const QString &path, qsizetype from, const float *peaks, qsizetype count);
    void subscribe(const QString &path, WaveformItem *item); void unsubscribe(const QString &path, WaveformItem *item);
signals:
    void ready(const QString &path);
private:
    void announce(const QString &path); void touch(const QString &path); void trim();
    QMutex m_mutex;
    QHash<QString, QVector<float>> m_peaks;
    QHash<QString, QVector<float>> m_left, m_right;
    QHash<QString, quint64> m_used;
    quint64 m_clock = 0;
    QHash<QString, QList<WaveformItem *>> m_subscribers;
    QSet<QString> m_running;
    QThreadPool *m_pool = nullptr;
    bool m_nextToMedia = false;
    QString m_cacheFolder;
};
class WaveformItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY changed)
    Q_PROPERTY(double startUs READ startUs WRITE setStartUs NOTIFY changed)
    Q_PROPERTY(double endUs READ endUs WRITE setEndUs NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
    Q_PROPERTY(double gain READ gain WRITE setGain NOTIFY changed)
    Q_PROPERTY(bool rectified MEMBER m_rectified NOTIFY changed)
    Q_PROPERTY(bool logarithmic MEMBER m_logarithmic NOTIFY changed)
    Q_PROPERTY(int channel READ channel WRITE setChannel NOTIFY changed)
    Q_PROPERTY(bool showClipping MEMBER m_showClipping NOTIFY changed)
    Q_PROPERTY(QColor clipColor MEMBER m_clipColor NOTIFY changed)
public:
    explicit WaveformItem(QQuickItem *parent = nullptr); ~WaveformItem() override;
    void peaksReady(const QString &path); void paint(QPainter *painter);
    QString path() const { return m_path; }
    void setPath(const QString &path);
    double startUs() const { return m_startUs; }
    void setStartUs(double us);
    double endUs() const { return m_endUs; }
    void setEndUs(double us);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);
    double gain() const { return m_gain; }
    void setGain(double gain);
    int channel() const { return m_channel; }
    void setChannel(int channel);
signals:
    void changed();
protected:
    void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &next, const QRectF &last) override;
private:
    struct Column {
        float top, bottom;
        float bodyTop, bodyBottom;
        bool red;
    };
    static int parts(const Column &c, bool rectified, float out[4][2], int kind[4]);
    QVector<Column> columns(int from, int to);
    QRectF viewportPart() const;
    void redraw();
    QVector<Column> m_columns;
    int m_columnsFrom = 0, m_columnsTo = 0;
    bool m_dirty = true;
    QImage m_picture;
    bool software() const;
    QString m_path;
    double m_startUs = 0;
    double m_endUs = 0;
    QColor m_color{"#9fe2b0"};
    double m_gain = 1;
    int m_channel = -1;
    bool m_rectified = true;
    bool m_logarithmic = true;
    bool m_showClipping = true;
    QColor m_clipColor{"#ff4040"};
    QColor envelopeColor() const {
        QColor c = m_color;
        c.setAlphaF(c.alphaF() * 0.45f);
        return c;
    }
    QVector<float> m_peaks;
public:
    int clippedColumns() const { return m_clippedColumns; }
    Q_INVOKABLE int peakCount() const { return int(m_peaks.size()); }
private:
    int m_clippedColumns = 0;
};

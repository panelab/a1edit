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

// image://thumb/<microseconds>/<percent-encoded path>: one frame of a file,
// decoded on the thread pool for bin tiles and clip heads.
class ThumbnailProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    // `keyframe`: the keyframe at or before `us` will do (timeline tiles).
    static QImage render(const QString &path, qint64 us, QSize size, bool keyframe = false);
    // Thumbnails kept in memory (Preferences > Memory).
    static void setCacheLimit(int count);
    // Cache reset and decoder-lookup counter, for tests.
    static void clearCache();
    static quint64 decoderLookups();
};

// image://lookpreview/<microseconds>/<media path>/<look path> (paths in
// UTF-8 hex, Timeline::lookPreviewId): Lumetri's Creative Look preview, the
// media's frame with the look applied, made on the thumbnail threads
// (newest first; a request the preview has moved past is dropped).
class LookPreviewProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static QImage render(const QString &path, qint64 us, const QString &look, QSize size);
};

// image://seqthumb/<sequence id>/<microseconds>/<mode>/<revision>: one
// frame of a sequence for its Project panel tile, rendered in software from
// the scene the main thread last handed over. A Multi-Camera Source
// Sequence shows its angles in a grid (mode "grid") or one camera alone
// (mode "camera1").
class SequenceThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static void setScene(const SequenceSet &scene);
    static QImage render(int sequenceId, qint64 us, const QString &mode, QSize size, const QString &revision = {});
    // Cache reset and cold Compositor render counter, for tests.
    static void clearCache();
    static quint64 renderCount();
};

// image://srcfx/<microseconds>/<key>/<percent-encoded path>: a media
// file's frame with its master clip (source) effects, for the Project
// panel's tiles when Show Source Clip Effects is on. Rendered in software
// on the thread pool from the scene setScene() last got; `key` changes
// with the effects (Timeline::masterEffectsKey), so an edit asks again.
// Kept in a cache of 120 tiles.
class SourceFxThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
    static QImage render(const QString &path, qint64 us, QSize size);
};

// image://fxpreview/<e|t>/<type>/<per mille>: an effect on color bars or
// a transition between A and B frames at that point of its run, at the
// size asked for; rendered on the thread pool (the Effects panel's row
// thumbnails, its hover card and the Dashboard), kept in 12 MB of tiles.
class FxPreviewProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};

// Peak envelopes for audio, 100 buckets a second, computed once per file in
// the background and shared by every clip that shows it.
class WaveformItem;

class WaveformStore : public QObject {
    Q_OBJECT
public:
    static WaveformStore *instance();
    // Returns the peaks if ready, otherwise starts computing them: both
    // channels together (channel -1), or the left (0) or right (1) alone.
    QVector<float> peaks(const QString &path, int channel = -1);
    // Left and right peaks, interleaved: L0 R0 L1 R1...
    static QVector<float> compute(const QString &path);
    static constexpr int kBucketsPerSecond = 100;
    // Preferences: compute several files at once (Audio > multithreading),
    // and keep each file's peaks on disk, in `cacheFolder`/waveforms or as
    // a .pek file beside the media (Media Cache).
    void setOptions(bool multithreaded, bool nextToMedia, const QString &cacheFolder);
    // The .pek file for `path` under the current options.
    QString cacheFileFor(const QString &path) const;
    Q_INVOKABLE void forget(const QString &path);
    // A file still being written (a voice-over take): its peaks so far, as
    // the recorder measured them; forget() it once the file is finished.
    void setLive(const QString &path, const QVector<float> &peaks);
    // The next `count` buckets of a live take, which has `from` so far (the
    // store keeps its own copies, so the recorder's list never detaches);
    // false when the store has a different count, and setLive is needed.
    bool appendLive(const QString &path, qsizetype from, const float *peaks, qsizetype count);

    // Items showing `path` (GUI thread): told when its peaks are ready,
    // instead of every item hearing about every file.
    void subscribe(const QString &path, WaveformItem *item);
    void unsubscribe(const QString &path, WaveformItem *item);

signals:
    void ready(const QString &path);

private:
    void announce(const QString &path);
    // Least recently used files go once the kept peaks pass a budget (an
    // hour of stereo is ~3M floats; every file ever shown stayed).
    void touch(const QString &path);
    void trim();
    QMutex m_mutex;
    QHash<QString, QVector<float>> m_peaks;  // both channels: the louder of the two
    QHash<QString, QVector<float>> m_left, m_right; // each side alone
    QHash<QString, quint64> m_used;
    quint64 m_clock = 0;
    QHash<QString, QList<WaveformItem *>> m_subscribers;
    QSet<QString> m_running;
    QThreadPool *m_pool = nullptr;
    bool m_nextToMedia = false;
    QString m_cacheFolder;
};

// Drawn as scene graph geometry: the columns are worked out in
// updatePolish() on the GUI thread, before the render thread syncs, and the
// sync only copies them into a vertex buffer. (A QQuickPaintedItem painted
// every visible waveform into an image there while the GUI waited, and
// uploaded each as a texture, on every zoom step.)
class WaveformItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY changed)
    Q_PROPERTY(double startUs READ startUs WRITE setStartUs NOTIFY changed)
    Q_PROPERTY(double endUs READ endUs WRITE setEndUs NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
    Q_PROPERTY(double gain READ gain WRITE setGain NOTIFY changed)
    Q_PROPERTY(bool rectified MEMBER m_rectified NOTIFY changed)
    // Logarithmic Waveform Scaling: decibels up the height, so quiet
    // passages read; off draws the peaks linearly.
    Q_PROPERTY(bool logarithmic MEMBER m_logarithmic NOTIFY changed)
    // -1 draws both channels as one; 0 and 1 the left or right alone, for
    // a stereo clip's L and R lanes.
    Q_PROPERTY(int channel READ channel WRITE setChannel NOTIFY changed)
    // Clipping in red (Audacity's Show Clipping): a column whose peak, with
    // the clip's gain, reaches full scale.
    Q_PROPERTY(bool showClipping MEMBER m_showClipping NOTIFY changed)
    Q_PROPERTY(QColor clipColor MEMBER m_clipColor NOTIFY changed)

public:
    explicit WaveformItem(QQuickItem *parent = nullptr);
    ~WaveformItem() override;
    // From the store: `path`'s peaks are ready.
    void peaksReady(const QString &path);
    // The same columns with a painter (tests, exports of a picture).
    void paint(QPainter *painter);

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
    // One pixel column, in item pixels: the loudest peak's extent (drawn
    // lighter), the average level's inside it (the solid body, so a loud
    // master still shows its beats instead of one flat block), and whether
    // it clips (its tips turn red, not the whole column).
    struct Column {
        float top, bottom;
        float bodyTop, bodyBottom;
        bool red;
    };
    // The rectangles a column draws as (top, bottom, which colour): 0 the
    // envelope, 1 the body, 2 the clipping red. Returns how many.
    static int parts(const Column &c, bool rectified, float out[4][2], int kind[4]);
    // Columns for item pixels [from, to).
    QVector<Column> columns(int from, int to);
    QRectF viewportPart() const;
    void redraw();
    // Only the part of the item near the viewport (a clip's waveform can be
    // hundreds of thousands of pixels wide): columns [m_columnsFrom,
    // m_columnsTo), made again when the view scrolls past them or a
    // property changes (m_dirty).
    QVector<Column> m_columns;
    int m_columnsFrom = 0, m_columnsTo = 0;
    bool m_dirty = true;
    // The software renderer draws no custom geometry: there the columns are
    // painted into this picture in updatePolish() and shown as an image.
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
    // The peaks' envelope behind the solid body: the clip's colour, lighter.
    QColor envelopeColor() const
    {
        QColor c = m_color;
        c.setAlphaF(c.alphaF() * 0.45f);
        return c;
    }
    QVector<float> m_peaks;
public:
    // Columns (of `width` pixels) drawn as clipping last paint, for tests.
    int clippedColumns() const { return m_clippedColumns; }
    // Peaks this item has (100 a second), for tests.
    Q_INVOKABLE int peakCount() const { return int(m_peaks.size()); }
    // Scene-graph column rebuilds (m_dirty or cache miss), for tests.
    Q_INVOKABLE int rebuildCount() const { return m_rebuildCount; }
private:
    int m_clippedColumns = 0;
    int m_rebuildCount = 0;
};

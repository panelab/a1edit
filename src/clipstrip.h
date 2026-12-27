#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickItem>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

#include "timeline.h"
#include "timelinestate.h"

// The timeline's clips too narrow to show anything but their colour (a
// long sequence zoomed out): one batched scene-graph node for all bars,
// instead of a clip item each or a full-width raster texture. At full
// zoom-out a 2,000-clip sequence had 2,000 items to move, resize and draw on
// every zoom step; the model leaves those clips out of view
// (Timeline::setViewRange's `wideFrames`) and this draws them directly as
// GPU triangles. When empty, updatePaintNode returns nullptr so no stale
// texture or bars can ever remain on screen across project or sequence
// switches.
class ClipStrip : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(Timeline *timeline READ timeline WRITE setTimeline NOTIFY timelineChanged)
    Q_PROPERTY(bool video MEMBER m_video WRITE setVideo NOTIFY layoutChanged)
    Q_PROPERTY(double ppf MEMBER m_ppf WRITE setPpf NOTIFY layoutChanged)
    Q_PROPERTY(double minWidth MEMBER m_minWidth WRITE setMinWidth NOTIFY layoutChanged)
    // [[y, height], ...] for each display row, in this item's coordinates.
    Q_PROPERTY(QVariantList rows MEMBER m_rows WRITE setRows NOTIFY layoutChanged)
    // The label palette (colours by index), the label each kind takes by
    // default ({"video": 3, ...}; -1 or missing keeps the fallback), and
    // the fallbacks by kind.
    Q_PROPERTY(QVariantList labelColors MEMBER m_labelColors WRITE setLabelColors NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap defaultLabels MEMBER m_defaultLabels WRITE setDefaultLabels NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap fallbackColors MEMBER m_fallbackColors WRITE setFallbackColors NOTIFY layoutChanged)
    // Clips drawn elsewhere for now (those being dragged).
    Q_PROPERTY(QVariantList hidden MEMBER m_hidden WRITE setHidden NOTIFY layoutChanged)
    // How many clips it shows.
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit ClipStrip(QQuickItem *parent = nullptr);

    Timeline *timeline() const;
    void setTimeline(Timeline *timeline);
    void setVideo(bool video);
    void setPpf(double ppf);
    void setMinWidth(double minWidth);
    void setRows(const QVariantList &rows);
    void setLabelColors(const QVariantList &colors);
    void setDefaultLabels(const QVariantMap &labels);
    void setFallbackColors(const QVariantMap &colors);
    void setHidden(const QVariantList &hidden);
    int count() const { return m_bars.size(); }

    // The clip drawn under (x, y) in this item, 0 when none.
    Q_INVOKABLE int clipAt(double x, double y) const;

signals:
    void timelineChanged();
    void layoutChanged();
    void countChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data) override;

private:
    struct Bar {
        QRectF rect;
        QColor color;
        int id = 0;
        QColor outline;
        bool operator==(const Bar &) const = default;
    };
    struct RowSpan {
        double y = 0;
        double h = 0;
    };
    // The clips short enough to show as bars, by start, made again only when
    // the clip list, the zoom or the kind changes (every scroll step walked
    // every clip), and the hidden ids as a set.
    QVector<Clip> m_shortFor;
    QVector<int> m_short;
    double m_shortPpf = -1, m_shortMin = -1;
    QSet<int> m_hiddenSet;
    QVariantList m_hiddenFor;
    // Every clip of this strip's kind by start, and the longest, for the clips
    // in view that have no item drawn yet (Timeline::isDrawn): one being made,
    // or a zoom that ran ahead of the items. Made again only when the clip list
    // or kind changes.
    QVector<Clip> m_allFor;
    QVector<int> m_all;
    qint64 m_longest = 0;
    // Cached track -> display row map (keyed on state.tracks) and unpacked
    // row [y, height] spans so appendBar() never allocates per clip.
    QVector<Track> m_trackToRowFor;
    QVector<int> m_trackToRow;
    QVector<RowSpan> m_rowSpans;
    bool m_refreshPending = false;
    void invalidateShortCache();
    void appendBar(QVector<Bar> &bars, const Clip &clip, double left, double right) const;
    void scheduleRefresh();
    void refresh();
    QColor colorOf(int label, const QString &kind, bool video, bool still, bool linked) const;

    QPointer<Timeline> m_timeline;
    bool m_video = true;
    double m_ppf = 1;
    double m_minWidth = 4;
    QVariantList m_rows;
    QVariantList m_labelColors;
    QVariantMap m_defaultLabels;
    QVariantMap m_fallbackColors;
    QVariantList m_hidden;
    QVector<Bar> m_bars;
    bool m_geometryDirty = true;
};

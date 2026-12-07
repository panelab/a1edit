#include "clipstrip.h"

#include "timeline.h"

#include <QPainter>
#include <QTimer>

ClipStrip::ClipStrip(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    // Bars are pixel-aligned rectangles: no smoothing to pay for.
    setAntialiasing(false);
    setOpaquePainting(false);
    connect(this, &QQuickItem::visibleChanged, this, &ClipStrip::refresh);
}

Timeline *ClipStrip::timeline() const
{
    return m_timeline;
}

void ClipStrip::setTimeline(Timeline *timeline)
{
    if (m_timeline == timeline)
        return;
    if (m_timeline)
        disconnect(m_timeline, nullptr, this, nullptr);
    m_timeline = timeline;
    if (timeline) {
        // Edits, picks and a new sequence change what it shows; changes
        // arriving together are drawn once.
        const auto queue = [this] {
            if (m_refreshQueued)
                return;
            m_refreshQueued = true;
            QTimer::singleShot(0, this, [this] {
                m_refreshQueued = false;
                refresh();
            });
        };
        connect(timeline, &Timeline::changed, this, queue);
        connect(timeline, &Timeline::selectionChanged, this, queue);
        connect(timeline, &Timeline::tracksChanged, this, queue);
        connect(timeline, &QAbstractItemModel::modelReset, this, queue);
    }
    emit timelineChanged();
    refresh();
}

#define SETTER(name, member, type)                                                                                     \
    void ClipStrip::name(type value)                                                                                    \
    {                                                                                                                   \
        if (member == value)                                                                                            \
            return;                                                                                                     \
        member = value;                                                                                                 \
        emit layoutChanged();                                                                                           \
        refresh();                                                                                                      \
    }
SETTER(setVideo, m_video, bool)
SETTER(setPpf, m_ppf, double)
SETTER(setMinWidth, m_minWidth, double)
SETTER(setRows, m_rows, const QVariantList &)
SETTER(setLabelColors, m_labelColors, const QVariantList &)
SETTER(setDefaultLabels, m_defaultLabels, const QVariantMap &)
SETTER(setFallbackColors, m_fallbackColors, const QVariantMap &)
SETTER(setHidden, m_hidden, const QVariantList &)
#undef SETTER

void ClipStrip::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    // A scroll moves it with the view: the bars move the other way.
    if (newGeometry != oldGeometry)
        refresh();
}

QColor ClipStrip::colorOf(int label, const QString &kind, bool video, bool still, bool linked) const
{
    // As TimelineClip.qml's body: the clip's label, else its kind's default
    // label, else the kind's colour.
    const QString labelKind = kind == QLatin1String("title")        ? QStringLiteral("title")
                              : kind == QLatin1String("sequence")   ? QStringLiteral("sequence")
                              : kind == QLatin1String("adjustment") ? QStringLiteral("adjustment")
                              : kind != QLatin1String("media")      ? QStringLiteral("video")
                              : still                               ? QStringLiteral("still")
                              : !video                              ? QStringLiteral("audio")
                              : linked                              ? QStringLiteral("movie")
                                                                    : QStringLiteral("video");
    const int shown = label >= 0 ? label : m_defaultLabels.value(labelKind, -1).toInt();
    const QString fallback = kind == QLatin1String("title")      ? QStringLiteral("title")
                             : kind == QLatin1String("sequence") ? QStringLiteral("sequence")
                             : video                             ? QStringLiteral("video")
                                                                 : QStringLiteral("audio");
    if (shown >= 0 && shown < m_labelColors.size())
        return m_labelColors.at(shown).value<QColor>();
    return m_fallbackColors.value(fallback).value<QColor>();
}

void ClipStrip::refresh()
{
    const int before = m_bars.size();
    QVector<Bar> bars;
    if (m_timeline && m_ppf > 0 && isVisible()) {
        const TimelineState &state = m_timeline->state();
        const double left = x(), right = x() + width();
        if (m_hiddenFor != m_hidden) {
            m_hiddenSet.clear();
            for (const QVariant &id : std::as_const(m_hidden))
                m_hiddenSet.insert(id.toInt());
            m_hiddenFor = m_hidden;
        }
        if (!m_shortFor.isSharedWith(state.clips) || m_shortPpf != m_ppf || m_shortMin != m_minWidth) {
            m_short.clear();
            for (int i = 0; i < state.clips.size(); ++i)
                if (state.clips.at(i).duration * m_ppf < m_minWidth)
                    m_short.append(i);
            std::sort(m_short.begin(), m_short.end(), [&](int a, int b) { return state.clips.at(a).start < state.clips.at(b).start; });
            m_shortFor = state.clips;
            m_shortPpf = m_ppf;
            m_shortMin = m_minWidth;
        }
        // Short clips last under minWidth pixels: only those starting from
        // that far left of the view can reach it.
        const double firstStart = (left - std::max(1.0, m_minWidth)) / m_ppf;
        auto from = std::lower_bound(m_short.cbegin(), m_short.cend(), firstStart,
                                     [&](int i, double v) { return double(state.clips.at(i).start) < v; });
        for (auto at = from; at != m_short.cend(); ++at) {
            const Clip &clip = state.clips.at(*at);
            if (clip.start * m_ppf > right)
                break;
            if (clip.video != m_video || m_hiddenSet.contains(clip.id))
                continue;
            const double x0 = clip.start * m_ppf;
            const double x1 = x0 + std::max(1.0, clip.duration * m_ppf);
            if (x1 < left || x0 > right)
                continue;
            const int row = state.displayRow(clip.track);
            if (row < 0 || row >= m_rows.size())
                continue;
            const QVariantList r = m_rows.at(row).toList();
            if (r.size() < 2)
                continue;
            const double y = r.at(0).toDouble() + 1, h = r.at(1).toDouble() - 2;
            if (h <= 0)
                continue;
            const bool media = clip.kind == QLatin1String("media");
            const bool selected = m_timeline->isSelected(clip.id);
            QColor color;
            if (!clip.video && media && clip.label < 0 && m_defaultLabels.value(QStringLiteral("audio"), -1).toInt() < 0)
                color = m_fallbackColors.value(selected ? QStringLiteral("audioSelected") : QStringLiteral("audio")).value<QColor>();
            else {
                color = colorOf(clip.label, clip.kind, clip.video, clip.sourceUs < 0, clip.link != 0);
                if (selected)
                    color = color.lighter(!clip.video && media ? 112 : 118);
            }
            const Track *track = clip.track >= 0 && clip.track < state.tracks.size() ? &state.tracks.at(clip.track) : nullptr;
            const bool off = !clip.enabled || (track && (clip.video ? track->hidden : track->muted));
            if (off)
                color.setAlphaF(0.35);
            // Whole pixels, at least one wide, so neighbours stay apart.
            const double px0 = std::floor(x0 - left), px1 = std::max(px0 + 1, std::floor(x1 - left));
            bars.append({QRectF(px0, y, px1 - px0, h), color, clip.id});
        }
    }
    const bool changed = bars != m_bars; // the same bars (a scroll among none, an edit elsewhere): no repaint
    m_bars = std::move(bars);
    // Empty, it has no node at all: a transparent image the size of the
    // timeline was still blended on every frame (the software renderer
    // dropped from 17 to 13 frames a second zooming a 420-clip sequence).
    setFlag(ItemHasContents, !m_bars.isEmpty());
    // Nothing shown before or now: no paint (a scroll zoomed in costs
    // nothing here).
    if (changed)
        update();
    if (m_bars.size() != before)
        emit countChanged();
}

int ClipStrip::clipAt(double x, double y) const
{
    // The last drawn wins, as on screen; a bar a pixel wide takes clicks a
    // pixel either side of it.
    for (int i = m_bars.size() - 1; i >= 0; --i)
        if (m_bars.at(i).rect.adjusted(-1, 0, 1, 0).contains(x, y))
            return m_bars.at(i).id;
    return 0;
}

void ClipStrip::paint(QPainter *painter)
{
    for (const Bar &bar : std::as_const(m_bars)) {
        painter->fillRect(bar.rect, bar.color);
        // A darker first column marks where one clip meets the next.
        if (bar.rect.width() >= 3)
            painter->fillRect(QRectF(bar.rect.x(), bar.rect.y(), 1, bar.rect.height()), bar.color.darker(150));
    }
}

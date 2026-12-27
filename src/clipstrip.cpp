#include "clipstrip.h"

#include "timeline.h"

#include <QQuickWindow>
#include <QSGSimpleRectNode>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <cmath>

ClipStrip::ClipStrip(QQuickItem *parent)
    : QQuickItem(parent)
{
    // Always keep ItemHasContents on so updatePaintNode is always invoked when
    // transitioning to empty (returning nullptr tears down the SG node cleanly
    // with zero stale pixels or blending cost).
    setFlag(ItemHasContents, true);
    connect(this, &QQuickItem::visibleChanged, this, &ClipStrip::scheduleRefresh);
}

Timeline *ClipStrip::timeline() const
{
    return m_timeline;
}

void ClipStrip::invalidateShortCache()
{
    m_allFor.clear();
    m_all.clear();
    m_longest = 0;
    m_shortFor.clear();
    m_short.clear();
    m_shortPpf = -1;
    m_shortMin = -1;
    m_trackToRowFor.clear();
    m_trackToRow.clear();
}

void ClipStrip::scheduleRefresh()
{
    // polish() coalesces multiple signals arriving in the same tick and runs
    // updatePolish() before scene-graph sync of the very same frame (no
    // 1-frame flicker lag like QTimer::singleShot(0)). Without a window
    // (headless unit tests), refresh immediately so count()/clipAt() stay live.
    m_refreshPending = true;
    if (window())
        polish();
    else
        refresh();
}

void ClipStrip::setTimeline(Timeline *timeline)
{
    if (m_timeline == timeline)
        return;
    if (m_timeline)
        disconnect(m_timeline, nullptr, this, nullptr);
    m_timeline = timeline;
    invalidateShortCache();
    if (timeline) {
        connect(timeline, &Timeline::changed, this, &ClipStrip::scheduleRefresh);
        connect(timeline, &Timeline::stateChanged, this, &ClipStrip::scheduleRefresh);
        connect(timeline, &Timeline::selectionChanged, this, &ClipStrip::scheduleRefresh);
        connect(timeline, &Timeline::drawnChanged, this, &ClipStrip::scheduleRefresh);
        connect(timeline, &Timeline::tracksChanged, this, [this] {
            invalidateShortCache();
            scheduleRefresh();
        });
        connect(timeline, &QAbstractItemModel::modelReset, this, [this] {
            invalidateShortCache();
            refresh();
        });
    }
    emit timelineChanged();
    refresh();
}

void ClipStrip::setVideo(bool video)
{
    if (m_video == video)
        return;
    m_video = video;
    invalidateShortCache();
    emit layoutChanged();
    scheduleRefresh();
}

void ClipStrip::setRows(const QVariantList &rows)
{
    if (m_rows == rows)
        return;
    m_rows = rows;
    m_rowSpans.resize(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        const QVariantList r = rows.at(i).toList();
        if (r.size() >= 2)
            m_rowSpans[i] = {r.at(0).toDouble() + 1.0, r.at(1).toDouble() - 2.0};
        else
            m_rowSpans[i] = {0.0, 0.0};
    }
    emit layoutChanged();
    scheduleRefresh();
}

#define SETTER(name, member, type)                                                                                     \
    void ClipStrip::name(type value)                                                                                    \
    {                                                                                                                   \
        if (member == value)                                                                                            \
            return;                                                                                                     \
        member = value;                                                                                                 \
        emit layoutChanged();                                                                                           \
        scheduleRefresh();                                                                                              \
    }
SETTER(setPpf, m_ppf, double)
SETTER(setMinWidth, m_minWidth, double)
SETTER(setLabelColors, m_labelColors, const QVariantList &)
SETTER(setDefaultLabels, m_defaultLabels, const QVariantMap &)
SETTER(setFallbackColors, m_fallbackColors, const QVariantMap &)
SETTER(setHidden, m_hidden, const QVariantList &)
#undef SETTER

void ClipStrip::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    // A scroll moves it with the view: the bars move the other way.
    if (newGeometry != oldGeometry)
        scheduleRefresh();
}

void ClipStrip::updatePolish()
{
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
    m_refreshPending = false;
    const int before = m_bars.size();
    QVector<Bar> bars;
    if (m_timeline && m_ppf > 0 && isVisible() && width() > 0 && height() > 0) {
        const TimelineState &state = m_timeline->state();
        if (state.clips.isEmpty() || m_rowSpans.isEmpty()) {
            if (state.clips.isEmpty())
                invalidateShortCache();
        } else {
            const double left = x(), right = x() + width();
            const double rightFrame = right / m_ppf;
            const double minEndFrame = (left - 1.0) / m_ppf;
            if (m_hiddenFor != m_hidden) {
                m_hiddenSet.clear();
                for (const QVariant &id : std::as_const(m_hidden))
                    m_hiddenSet.insert(id.toInt());
                m_hiddenFor = m_hidden;
            }
            if (!m_allFor.isSharedWith(state.clips)) {
                m_all.clear();
                m_all.reserve(state.clips.size());
                m_longest = 0;
                for (int i = 0; i < state.clips.size(); ++i) {
                    const Clip &c = state.clips.at(i);
                    if (c.duration > 0 && c.video == m_video) {
                        m_all.append(i);
                        m_longest = std::max(m_longest, c.duration);
                    }
                }
                std::sort(m_all.begin(), m_all.end(), [&](int a, int b) {
                    return state.clips.at(a).start < state.clips.at(b).start;
                });
                m_allFor = state.clips;
            }
            if (!m_shortFor.isSharedWith(state.clips) || m_shortPpf != m_ppf || m_shortMin != m_minWidth) {
                m_short.clear();
                for (const int i : std::as_const(m_all)) {
                    const Clip &c = state.clips.at(i);
                    if (c.kind != "sequence" && c.duration * m_ppf < m_minWidth)
                        m_short.append(i);
                }
                m_shortFor = state.clips;
                m_shortPpf = m_ppf;
                m_shortMin = m_minWidth;
            }
            if (!m_all.isEmpty()) {
                auto ensureTrackRows = [&] {
                    if (!m_trackToRowFor.isSharedWith(state.tracks) || m_trackToRow.size() != state.tracks.size()) {
                        m_trackToRow.resize(state.tracks.size());
                        m_trackToRow.fill(-1);
                        const QVector<int> order = state.displayOrder();
                        for (int row = 0; row < order.size(); ++row) {
                            const int track = order.at(row);
                            if (track >= 0 && track < m_trackToRow.size())
                                m_trackToRow[track] = row;
                        }
                        m_trackToRowFor = state.tracks;
                    }
                };
                // Short clips last under minWidth pixels: only those starting from
                // that far left of the view can reach it.
                if (!m_short.isEmpty()) {
                    ensureTrackRows();
                    const double firstStart = (left - std::max(1.0, m_minWidth)) / m_ppf;
                    auto from = std::lower_bound(m_short.cbegin(), m_short.cend(), firstStart,
                                                 [&](int i, double v) { return double(state.clips.at(i).start) < v; });
                    for (auto at = from; at != m_short.cend(); ++at) {
                        const Clip &clip = state.clips.at(*at);
                        if (clip.start > rightFrame)
                            break;
                        if (clip.start + clip.duration < minEndFrame)
                            continue;
                        appendBar(bars, clip, left, right);
                    }
                }
                // The wider clips in view with no item drawn for them yet, under
                // where it will be.
                const double firstStart = left / m_ppf - double(m_longest);
                auto from = std::lower_bound(m_all.cbegin(), m_all.cend(), firstStart,
                                             [&](int i, double v) { return double(state.clips.at(i).start) < v; });
                bool rowsReady = !m_short.isEmpty();
                for (auto at = from; at != m_all.cend(); ++at) {
                    const Clip &clip = state.clips.at(*at);
                    if (clip.start > rightFrame)
                        break;
                    if (clip.start + clip.duration < minEndFrame || (clip.kind != "sequence" && clip.duration * m_ppf < m_minWidth)
                        || m_timeline->isDrawn(clip.id))
                        continue;
                    if (!rowsReady) {
                        ensureTrackRows();
                        rowsReady = true;
                    }
                    appendBar(bars, clip, left, right);
                }
            }
        }
    }
    if (bars.isEmpty() && m_bars.isEmpty())
        return;
    const bool changed = bars != m_bars;
    m_bars = std::move(bars);
    if (changed) {
        m_geometryDirty = true;
        update();
    }
    if (m_bars.size() != before)
        emit countChanged();
}

void ClipStrip::appendBar(QVector<Bar> &bars, const Clip &clip, double left, double right) const
{
    const TimelineState &state = m_timeline->state();
    const int trackCount = state.tracks.size();
    if (clip.duration <= 0 || clip.video != m_video || m_hiddenSet.contains(clip.id))
        return;
    if (clip.track < 0 || clip.track >= trackCount || clip.track >= m_trackToRow.size())
        return;
    const double x0 = clip.start * m_ppf;
    const double x1 = x0 + std::max(1.0, clip.duration * m_ppf);
    if (x1 < left || x0 > right)
        return;
    const int row = m_trackToRow.at(clip.track);
    if (row < 0 || row >= trackCount || row >= m_rowSpans.size())
        return;
    const RowSpan &span = m_rowSpans.at(row);
    if (span.h <= 0)
        return;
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
    const Track &track = state.tracks.at(clip.track);
    const bool off = !clip.enabled || (clip.video ? track.hidden : track.muted);
    if (off)
        color.setAlphaF(0.35);
    // Whole pixels, at least one wide, so neighbours stay apart; clipped to
    // the strip (a long clip's bar would reach far past it).
    const double px0 = std::max(-1.0, std::floor(x0 - left));
    const double px1 = std::max(px0 + 1, std::min(right - left + 1, std::floor(x1 - left)));
    bars.append({QRectF(px0, span.y, px1 - px0, span.h), color, clip.id,
                 selected ? m_fallbackColors.value(QStringLiteral("outline")).value<QColor>() : QColor()});
}

int ClipStrip::clipAt(double x, double y) const
{
    if (m_refreshPending)
        const_cast<ClipStrip *>(this)->refresh();
    // The last drawn wins, as on screen; a bar a pixel wide takes clicks a
    // pixel either side of it.
    for (int i = m_bars.size() - 1; i >= 0; --i)
        if (m_bars.at(i).rect.adjusted(-1, 0, 1, 0).contains(x, y))
            return m_bars.at(i).id;
    return 0;
}

static inline void emitQuad(QSGGeometry::ColoredPoint2D *&v, float x0, float y0, float x1, float y1, const QColor &c)
{
    // Qt Quick's QSGVertexColorMaterial expects premultiplied RGBA bytes.
    const int a = c.alpha();
    const unsigned char r = static_cast<unsigned char>((c.red() * a + 127) / 255);
    const unsigned char g = static_cast<unsigned char>((c.green() * a + 127) / 255);
    const unsigned char b = static_cast<unsigned char>((c.blue() * a + 127) / 255);
    const unsigned char aa = static_cast<unsigned char>(a);
    v[0].set(x0, y0, r, g, b, aa);
    v[1].set(x1, y0, r, g, b, aa);
    v[2].set(x0, y1, r, g, b, aa);
    v[3].set(x1, y0, r, g, b, aa);
    v[4].set(x1, y1, r, g, b, aa);
    v[5].set(x0, y1, r, g, b, aa);
    v += 6;
}

QSGNode *ClipStrip::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    if (m_bars.isEmpty() || !isVisible()) {
        delete oldNode;
        m_geometryDirty = false;
        return nullptr;
    }
    // Qt's software scene graph skips custom vertex materials. Reuse its
    // native rectangles instead, keeping the batched path on GPU backends.
    if (window() && window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
        auto *root = oldNode ? oldNode : new QSGNode;
        if (oldNode && !m_geometryDirty)
            return root;
        auto *next = root->firstChild();
        auto rect = [&](const QRectF &box, const QColor &color) {
            if (next) {
                auto *item = static_cast<QSGSimpleRectNode *>(next);
                next = next->nextSibling();
                item->setRect(box);
                item->setColor(color);
            } else {
                root->appendChildNode(new QSGSimpleRectNode(box, color));
            }
        };
        for (const Bar &bar : std::as_const(m_bars)) {
            if (bar.outline.isValid()) {
                rect(bar.rect, bar.outline);
                if (bar.rect.width() > 4 && bar.rect.height() > 4)
                    rect(bar.rect.adjusted(2, 2, -2, -2), bar.color);
            } else {
                rect(bar.rect, bar.color);
                if (bar.rect.width() >= 3)
                    rect(QRectF(bar.rect.x(), bar.rect.y(), 1, bar.rect.height()), bar.color.darker(150));
            }
        }
        while (next) {
            auto *unused = next;
            next = next->nextSibling();
            root->removeChildNode(unused);
            delete unused;
        }
        m_geometryDirty = false;
        return root;
    }
    auto *node = static_cast<QSGGeometryNode *>(oldNode);
    if (!node) {
        node = new QSGGeometryNode;
        auto *geom = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geom->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geom);
        node->setFlag(QSGNode::OwnsGeometry);
        auto *mat = new QSGVertexColorMaterial;
        node->setMaterial(mat);
        node->setFlag(QSGNode::OwnsMaterial);
        m_geometryDirty = true;
    }
    if (m_geometryDirty) {
        int quadCount = 0;
        for (const Bar &bar : std::as_const(m_bars))
            quadCount += bar.outline.isValid() ? (bar.rect.width() > 4 && bar.rect.height() > 4 ? 2 : 1)
                                                : (bar.rect.width() >= 3.0 ? 2 : 1);
        QSGGeometry *geom = node->geometry();
        geom->allocate(quadCount * 6);
        auto *v = geom->vertexDataAsColoredPoint2D();
        for (const Bar &bar : std::as_const(m_bars)) {
            const float x0 = float(bar.rect.x());
            const float y0 = float(bar.rect.y());
            const float x1 = float(bar.rect.x() + bar.rect.width());
            const float y1 = float(bar.rect.y() + bar.rect.height());
            // Draw the selection in screen pixels, even at overview zoom.
            if (bar.outline.isValid()) {
                emitQuad(v, x0, y0, x1, y1, bar.outline);
                if (bar.rect.width() > 4 && bar.rect.height() > 4)
                    emitQuad(v, x0 + 2, y0 + 2, x1 - 2, y1 - 2, bar.color);
                continue;
            }
            emitQuad(v, x0, y0, x1, y1, bar.color);
            // A darker first column marks where one clip meets the next.
            if (bar.rect.width() >= 3.0) {
                QColor edge = bar.color.darker(150);
                edge.setAlpha(bar.color.alpha());
                emitQuad(v, x0, y0, x0 + 1.0f, y1, edge);
            }
        }
        node->markDirty(QSGNode::DirtyGeometry);
        m_geometryDirty = false;
    }
    return node;
}

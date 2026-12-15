#pragma once
#include <QColor>
#include <QPointer>
#include <QQuickItem>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include "timeline.h"
#include "timelinestate.h"
class ClipStrip : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(Timeline *timeline READ timeline WRITE setTimeline NOTIFY timelineChanged)
    Q_PROPERTY(bool video MEMBER m_video WRITE setVideo NOTIFY layoutChanged)
    Q_PROPERTY(double ppf MEMBER m_ppf WRITE setPpf NOTIFY layoutChanged)
    Q_PROPERTY(double minWidth MEMBER m_minWidth WRITE setMinWidth NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList rows MEMBER m_rows WRITE setRows NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList labelColors MEMBER m_labelColors WRITE setLabelColors NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap defaultLabels MEMBER m_defaultLabels WRITE setDefaultLabels NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap fallbackColors MEMBER m_fallbackColors WRITE setFallbackColors NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList hidden MEMBER m_hidden WRITE setHidden NOTIFY layoutChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    explicit ClipStrip(QQuickItem *parent = nullptr); Timeline *timeline() const; void setTimeline(Timeline *timeline); void setVideo(bool video);
    void setPpf(double ppf); void setMinWidth(double minWidth);
    void setRows(const QVariantList &rows); void setLabelColors(const QVariantList &colors);
    void setDefaultLabels(const QVariantMap &labels); void setFallbackColors(const QVariantMap &colors); void setHidden(const QVariantList &hidden);
    int count() const { return m_bars.size(); }
    Q_INVOKABLE int clipAt(double x, double y) const;
signals:
    void timelineChanged(); void layoutChanged(); void countChanged();
protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override; void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data) override;
private:
    struct Bar {
        QRectF rect;
        QColor color;
        int id = 0;
        bool operator==(const Bar &) const = default;
    };
    QVector<Clip> m_shortFor;
    QVector<int> m_short;
    double m_shortPpf = -1, m_shortMin = -1;
    QSet<int> m_hiddenSet;
    QVariantList m_hiddenFor;
    void invalidateShortCache(); void scheduleRefresh(); void refresh();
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

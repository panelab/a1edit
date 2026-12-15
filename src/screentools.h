#pragma once
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
class Timeline;
class ScreenTools : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QVariantMap editing READ editing WRITE setEditing NOTIFY editingChanged)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY analyzingChanged)
public:
    explicit ScreenTools(Timeline *timeline, QObject *parent = nullptr);
    int revision() const { return m_revision; }
    QVariantMap editing() const { return m_editing; }
    void setEditing(const QVariantMap &editing);
    bool analyzing() const { return m_analyzing; }
    Q_INVOKABLE QVariantList zoomBlocks(int clipId) const;
    Q_INVOKABLE bool hasZoom(int clipId) const;
    Q_INVOKABLE int addZoom(int clipId, qint64 frame, double scale = 2);
    Q_INVOKABLE bool setZoomBlock(int clipId, int index, const QVariantMap &values, bool merge = false);
    Q_INVOKABLE bool removeZoom(int clipId, int index);
    Q_INVOKABLE bool splitZoom(int clipId, int index, qint64 frame);
    Q_INVOKABLE bool cycleZoom(int clipId, int index);
    Q_INVOKABLE QVariantMap pictureRect(int clipId, qint64 frame) const;
    Q_INVOKABLE QVariantMap blockAt(qint64 frame) const;
    Q_INVOKABLE bool hasSidecar(int clipId) const;
    Q_INVOKABLE int autoZoomFromClicks(int clipId, double scale = 2);
    Q_INVOKABLE bool autoZoomFromMotion(int clipId);
    Q_INVOKABLE int addClickSounds(int clipId);
    Q_INVOKABLE bool removeClickSounds(int clipId);
    Q_INVOKABLE bool hasClickSounds(int clipId) const;
    Q_INVOKABLE bool setStackBypassed(const QVariantList &ids, bool bypassed);
    Q_INVOKABLE bool stackBypassed(int clipId) const;
    Q_INVOKABLE bool toggleStackBypass(const QVariantList &ids);
signals:
    void changed(); void editingChanged(); void analyzingChanged(); void autoZoomDone(int clipId, int count);
private:
    Timeline *m_timeline;
    int m_revision = 0;
    size_t m_signature = 0;
    size_t signature() const;
    QVariantMap m_editing;
    bool m_analyzing = false;
};

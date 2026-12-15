#pragma once
#include "compositor.h"
#include "player.h"
#include <QPointer>
#include <QQuickRhiItem>
#include <atomic>
#include <QTimer>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
class QPainter;
class ProgramView : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(Player *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(QRectF frameRect READ frameRect NOTIFY frameRectChanged)
    Q_PROPERTY(bool showSafeMargins READ showSafeMargins WRITE setShowSafeMargins NOTIFY showSafeMarginsChanged)
    Q_PROPERTY(double zoom READ zoom WRITE setZoom NOTIFY frameRectChanged)
    Q_PROPERTY(QPointF pan READ pan WRITE setPan NOTIFY frameRectChanged)
    Q_PROPERTY(bool feedsScopes MEMBER m_feedsScopes NOTIFY feedsScopesChanged)
    Q_PROPERTY(bool transparencyGrid MEMBER m_transparencyGrid NOTIFY displayChanged)
    Q_PROPERTY(QString displayMode MEMBER m_displayMode NOTIFY displayChanged)
    Q_PROPERTY(QSizeF titleSafe MEMBER m_titleSafe NOTIFY displayChanged)
    Q_PROPERTY(QSizeF actionSafe MEMBER m_actionSafe NOTIFY displayChanged)
    Q_PROPERTY(double displayGamma MEMBER m_displayGamma NOTIFY displayChanged)
    Q_PROPERTY(int displayField MEMBER m_displayField NOTIFY displayChanged)
    Q_PROPERTY(bool vrView MEMBER m_vrView NOTIFY displayChanged)
    Q_PROPERTY(double vrPan MEMBER m_vrPan NOTIFY displayChanged)
    Q_PROPERTY(double vrTilt MEMBER m_vrTilt NOTIFY displayChanged)
    Q_PROPERTY(double vrFov MEMBER m_vrFov NOTIFY displayChanged)
    Q_PROPERTY(QString vrLayout MEMBER m_vrLayout NOTIFY displayChanged)
    Q_PROPERTY(double pixelAspect READ pixelAspect WRITE setPixelAspect NOTIFY frameRectChanged)
public:
    explicit ProgramView(QQuickItem *parent = nullptr); ~ProgramView() override;
    Player *player() const { return m_player; }
    void setPlayer(Player *player);
    QRectF frameRect() const;
    bool showSafeMargins() const { return m_safe; }
    void setShowSafeMargins(bool on);
    double zoom() const { return m_zoom; }
    void setZoom(double zoom);
    QPointF pan() const { return m_pan; }
    double pixelAspect() const { return m_pixelAspect; }
    void setPixelAspect(double aspect); void setPan(QPointF pan); void paintFlat(QPainter *painter); FrameLayers m_frame;
    static FrameLayers forDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize, float gamma = 1.0f, int field = 0);
    static FrameLayers vrViewOf(const FrameLayers &frame, double pan, double tilt, double fov, double aspect, int layout);
    static FrameLayers layersForDisplay(const FrameLayers &frame, const QString &mode, bool grid, QSize gridSize);
    static void feedScopes(QImage image, float gamma, const QRectF &covered = QRectF(0, 0, 1, 1), int transfer = 0);
public:
    Q_INVOKABLE void refreshSize() { pushViewSize(); }
signals:
    void playerChanged(); void frameRectChanged(); void showSafeMarginsChanged(); void feedsScopesChanged(); void displayChanged();
protected:
    QQuickRhiItemRenderer *createRenderer() override;
    void geometryChange(const QRectF &next, const QRectF &old) override; void itemChange(ItemChange change, const ItemChangeData &value) override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *data) override;
private:
    void pushViewSize(); void refresh();
    bool software() const;
    std::atomic<bool> m_gpuFailed{false};
public:
    void gpuRendererFailed(const QString &why);
    static void trimGpuMemory();
    static quint64 trimSerial();
    static void setColdStart(bool cold, std::function<void()> ready = {});
    static bool coldStart();
    static void reportDrawn();
private:
    void flattenLater(); void flattenLoop();
    QQuickItem *m_picture = nullptr;
    QImage m_flat;
    bool m_flatFedScopes = false;
    std::thread m_flatThread;
    std::mutex m_flatMutex;
    std::condition_variable m_flatWake;
    std::function<void()> m_flatJob;
    bool m_flatQuit = false;
    QPointer<Player> m_player;
    QTimer m_resize;
    QTimer m_scopeTick;
    bool m_safe = false;
    double m_zoom = 0;
    double m_pixelAspect = 1;
    QPointF m_pan;
public:
    bool m_feedsScopes = false;
    quint64 m_frameStamp = 1; quint64 m_scopeStamp = 0;
    bool m_scopesWanted = false;
    bool m_transparencyGrid = false;
    QString m_displayMode = "composite";
    QSizeF m_titleSafe{20, 20};
    QSizeF m_actionSafe{10, 10};
    double m_displayGamma = 1.0;
    int m_displayField = 0;
    bool m_vrView = false;
    double m_vrPan = 0, m_vrTilt = 0, m_vrFov = 90;
    QString m_vrLayout = "mono";
};

#pragma once
#include "compositor.h"
#include <QMutex>
#include <QPointer>
#include <QWindow>
#include <atomic>
#include <functional>
#include <memory>
class GpuRenderer;
class Player;
class QRhi;
class QRhiRenderPassDescriptor;
class QRhiSwapChain;
class QOffscreenSurface;
class QThread;
class QVulkanInstance;
class HdrOutputWindow : public QWindow {
    Q_OBJECT
public:
    explicit HdrOutputWindow(QScreen *screen = nullptr); ~HdrOutputWindow() override;
    void setPlayer(Player *player); void setFrame(const FrameLayers &frame);
    bool hdr() const { return m_hdr; }
    QString reason() const { return m_reason; }
    int framesShown() const { return m_frames; }
    static FrameLayers forOutput(FrameLayers frame, bool hdr);
signals:
    void frameShown(); void dismissRequested();
protected:
    void exposeEvent(QExposeEvent *) override;
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override; void mouseDoubleClickEvent(QMouseEvent *e) override;
private:
    void requestRender(); void stopRendering();
    bool init();
    void resizeSwapChain(); void render(); void release();
    QPointer<Player> m_player;
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    std::unique_ptr<QVulkanInstance> m_vulkan;
#endif
    std::unique_ptr<QOffscreenSurface> m_fallbackSurface;
    std::unique_ptr<QThread> m_thread;
    QObject *m_worker = nullptr;
    QMutex m_frameLock;
    FrameLayers m_frame;
    std::atomic_bool m_renderQueued{false};
    std::atomic_bool m_exposed{false};
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<QRhiSwapChain> m_swapChain;
    std::unique_ptr<QRhiRenderPassDescriptor> m_pass;
    std::unique_ptr<GpuRenderer> m_renderer;
    quint64 m_trimSeen = 0;
    bool m_tried = false, m_hasSwapChain = false, m_hdrSwapChain = false;
    int m_lost = 0;
    bool m_abandoned = false;
    bool onWorker(std::function<void()> task, int timeoutMs = 3000);
    bool m_hdr = false;
    QString m_reason;
    int m_frames = 0;
};
class HdrOutput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY changed)
    Q_PROPERTY(bool hdr READ hdr NOTIFY changed)
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(QString unsupportedReason READ unsupportedReason CONSTANT)
public:
    explicit HdrOutput(Player *player, QObject *parent = nullptr); ~HdrOutput() override;
    Q_INVOKABLE void show(const QString &screenName, bool fullScreen);
    Q_INVOKABLE void close();
    bool isOpen() const { return m_window != nullptr; }
    static bool supported();
    static QString unsupportedReason();
    static QString guardReason();
    bool hdr() const { return m_window && m_window->hdr(); }
    QString reason() const { return m_window ? m_window->reason() : QString(); }
signals:
    void changed(); void dismissed();
private:
    QPointer<Player> m_player;
    HdrOutputWindow *m_window = nullptr;
};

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

// The Program picture on an HDR display (A1 146): a window of its own with
// its own swapchain, HDR10 (PQ, Rec. 2020) where the display and the
// graphics API offer it: Direct3D 11 on Windows, Metal on macOS, Vulkan on
// Linux. The rest of the app stays an ordinary SDR window: Qt Quick
// doesn't tone-map its interface, so an HDR swapchain there would show
// every panel wrong.
//
// It draws the player's layers with GpuRenderer, as the monitors do, but
// leaves an HDR sequence in HDR. The picture goes out as PQ, HLG converted
// to it, and an SDR sequence sits at HDR graphics white. Without an HDR
// swapchain it shows the SDR the monitors show. Transmit uses it when
// Preferences > Playback > "HDR to an HDR display" is on.
//
// It renders on a thread of its own (its QRhi lives there): beginFrame
// waits for the display's refresh, which on the GUI thread stalled the
// whole interface by up to a refresh a frame while the window was open.
class HdrOutputWindow : public QWindow {
    Q_OBJECT
public:
    explicit HdrOutputWindow(QScreen *screen = nullptr);
    ~HdrOutputWindow() override;

    void setPlayer(Player *player);
    // A frame to show without a player (the tests, a still).
    void setFrame(const FrameLayers &frame);
    // After the first frame: whether the swapchain is HDR10, and if not why.
    bool hdr() const { return m_hdr; }
    QString reason() const { return m_reason; }
    int framesShown() const { return m_frames; }
    // The frame as this window draws it, for the tests: the working space
    // and output it asks the renderer for.
    static FrameLayers forOutput(FrameLayers frame, bool hdr);

signals:
    void frameShown();
    void dismissRequested(); // Escape or a double-click

protected:
    void exposeEvent(QExposeEvent *) override;
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;

private:
    // GUI thread: hands the latest frame to the render thread.
    void requestRender();
    void stopRendering();
    // Render thread only.
    bool init();
    void resizeSwapChain();
    void render();
    void release();

    QPointer<Player> m_player;
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    std::unique_ptr<QVulkanInstance> m_vulkan;
#endif
    std::unique_ptr<QOffscreenSurface> m_fallbackSurface; // OpenGL: made on the GUI thread
    std::unique_ptr<QThread> m_thread;
    QObject *m_worker = nullptr; // lives on m_thread; queued calls run there
    // The newest frame, written by the GUI thread and taken by the render one.
    QMutex m_frameLock;
    FrameLayers m_frame;
    std::atomic_bool m_renderQueued{false};
    std::atomic_bool m_exposed{false};
    // Render thread state.
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<QRhiSwapChain> m_swapChain;
    std::unique_ptr<QRhiRenderPassDescriptor> m_pass;
    std::unique_ptr<GpuRenderer> m_renderer;
    quint64 m_trimSeen = 0;
    bool m_tried = false, m_hasSwapChain = false, m_hdrSwapChain = false;
    int m_lost = 0;          // device losses in a row (render thread)
    bool m_abandoned = false; // the render thread hung and was left behind
    // Runs `task` on the render thread and waits for it, up to the timeout.
    bool onWorker(std::function<void()> task, int timeoutMs = 3000);
    // GUI thread copies, posted by the render thread.
    bool m_hdr = false;
    QString m_reason;
    int m_frames = 0;
};

// What QML drives: Transmit's HDR window, opened on a screen and closed.
class HdrOutput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY changed)
    Q_PROPERTY(bool hdr READ hdr NOTIFY changed)
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    // Whether this platform can have an HDR window at all: Windows and
    // macOS, and Wayland on Linux. X11 has no HDR output, so Transmit keeps
    // its ordinary window there (and lavapipe's present on Xvfb can stall).
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(QString unsupportedReason READ unsupportedReason CONSTANT)
public:
    explicit HdrOutput(Player *player, QObject *parent = nullptr);
    ~HdrOutput() override;
    // The screen by name (empty: the next one, as Transmit picks).
    Q_INVOKABLE void show(const QString &screenName, bool fullScreen);
    Q_INVOKABLE void close();
    bool isOpen() const { return m_window != nullptr; }
    static bool supported();
    static QString unsupportedReason();
    // Why the crash guard keeps the window off; empty when it does not.
    static QString guardReason();
    bool hdr() const { return m_window && m_window->hdr(); }
    QString reason() const { return m_window ? m_window->reason() : QString(); }

signals:
    void changed();
    // Escape or a double-click in the window.
    void dismissed();

private:
    QPointer<Player> m_player;
    HdrOutputWindow *m_window = nullptr;
};

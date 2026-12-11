#include "hdroutput.h"

#include "gpuguard.h"
#include "gpurenderer.h"
#include "interfacebackend.h"
#include "player.h"
#include "videodecoder.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QOffscreenSurface>
#include <QPlatformSurfaceEvent>
#include <QScreen>
#include <QSemaphore>
#include <QScopeGuard>
#include <QThread>
#include <rhi/qrhi.h>
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#include <QVulkanInstance>
#endif

namespace {
// A platform whose windows have a native surface a swapchain can draw to.
// Offscreen, minimal and VNC have none: Qt's Metal swapchain would message
// a layer that isn't there (a crash), and the others can't present either.
bool nativeSurfaces()
{
    const QString platform = QGuiApplication::platformName();
#if defined(Q_OS_MACOS)
    return platform == QLatin1String("cocoa");
#elif defined(Q_OS_WIN)
    return platform == QLatin1String("windows");
#else
    return !platform.isEmpty() && platform != QLatin1String("offscreen") && platform != QLatin1String("minimal")
           && platform != QLatin1String("vnc") && platform != QLatin1String("linuxfb");
#endif
}
}

HdrOutputWindow::HdrOutputWindow(QScreen *screen) : QWindow(screen)
{
    // The surface the graphics API wants, set before the window exists.
#if defined(Q_OS_WIN)
    setSurfaceType(QSurface::Direct3DSurface);
#elif defined(Q_OS_MACOS)
    setSurfaceType(QSurface::MetalSurface);
#else
#if QT_CONFIG(vulkan)
    m_vulkan = std::make_unique<QVulkanInstance>();
    m_vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    if (m_vulkan->create()) {
        setSurfaceType(QSurface::VulkanSurface);
        setVulkanInstance(m_vulkan.get());
    } else {
        m_vulkan.reset();
        setSurfaceType(QSurface::OpenGLSurface);
    }
#else
    setSurfaceType(QSurface::OpenGLSurface);
#endif
#endif
    setTitle(tr("HDR Output"));
#if QT_CONFIG(opengl) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    if (surfaceType() == QSurface::OpenGLSurface)
        m_fallbackSurface.reset(QRhiGles2InitParams::newFallbackSurface());
#endif
    m_thread = std::make_unique<QThread>();
    m_thread->setObjectName("HDR output");
    m_worker = new QObject;
    m_worker->moveToThread(m_thread.get());
    connect(m_thread.get(), &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread->start();
}

HdrOutputWindow::~HdrOutputWindow()
{
    stopRendering();
    // The surface goes while the Vulkan instance it was made from is alive.
    destroy();
}

void HdrOutputWindow::stopRendering()
{
    if (!m_thread)
        return;
    const bool released = onWorker([this] { release(); });
    m_thread->quit();
    if (released && m_thread->wait(3000)) {
        m_thread.reset();
    } else {
        // The driver has the thread (a present that never returns, a device
        // being reset). Closing the window must not take the GUI with it:
        // the thread is left behind, and so is what it holds.
        qWarning("HDR output: the render thread didn't stop; leaving it");
        m_abandoned = true;
        (void)m_thread.release();
    }
    m_worker = nullptr;
}

bool HdrOutputWindow::onWorker(std::function<void()> task, int timeoutMs)
{
    if (!m_worker || m_abandoned)
        return false;
    // A blocking queued call waits as long as the driver does. This one
    // gives up; the task and the semaphore outlive the wait either way.
    auto done = std::make_shared<QSemaphore>();
    QMetaObject::invokeMethod(m_worker, [task = std::move(task), done] {
        task();
        done->release();
    }, Qt::QueuedConnection);
    return done->tryAcquire(1, timeoutMs);
}

void HdrOutputWindow::requestRender()
{
    // One render queued at a time; it takes whatever frame is newest then.
    if (!m_worker || !m_exposed || m_renderQueued.exchange(true))
        return;
    QMetaObject::invokeMethod(m_worker, [this] {
        m_renderQueued = false;
        render();
    }, Qt::QueuedConnection);
}

void HdrOutputWindow::release()
{
    m_renderer.reset();
    m_pass.reset();
    m_swapChain.reset();
    m_rhi.reset();
    m_hasSwapChain = false;
}

void HdrOutputWindow::setPlayer(Player *player)
{
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    if (!player)
        return;
    {
        QMutexLocker lock(&m_frameLock);
        m_frame = player->frame();
    }
    connect(player, &Player::frameReady, this, [this] {
        {
            QMutexLocker lock(&m_frameLock);
            m_frame = m_player->frame();
        }
        requestUpdate();
    });
    requestUpdate();
}

void HdrOutputWindow::setFrame(const FrameLayers &frame)
{
    {
        QMutexLocker lock(&m_frameLock);
        m_frame = frame;
    }
    requestUpdate();
}

FrameLayers HdrOutputWindow::forOutput(FrameLayers frame, bool hdr)
{
    if (!hdr) {
        // SDR out: what the monitors show (an HDR sequence tone-mapped).
        frame.output = 0;
        return frame;
    }
    // HDR10 is PQ: an HDR sequence goes as it is (HLG converted), an SDR
    // one composites in PQ with its white at HDR graphics white.
    if (frame.working == 0)
        frame.working = VideoFrame::Pq;
    frame.output = VideoFrame::Pq;
    return frame;
}

bool HdrOutputWindow::init()
{
    if (m_tried)
        return m_rhi != nullptr;
    m_tried = true;
    bool hdr = false;
    QString reason;
    // What init found goes to the GUI thread's copies (ahead of the first
    // frame's notice, posted after it).
    auto report = qScopeGuard([&] {
        QMetaObject::invokeMethod(this, [this, hdr, reason] {
            m_hdr = hdr;
            m_reason = reason;
        }, Qt::QueuedConnection);
    });
    if (!nativeSurfaces()) {
        reason = tr("The %1 platform has no display surface for the HDR window").arg(QGuiApplication::platformName());
        return false;
    }
    // A second device on a machine whose first one crashed or runs on the
    // CPU: the guard's answer for the interface holds here too, and a crash
    // in this one is remembered under its own step.
    QString why;
    if (!gpuguard::begin(QStringLiteral("hdr"), &why)) {
        reason = tr("The HDR window is off after a graphics crash (%1). Try the GPU Again in Preferences > Graphics turns it back on.").arg(why);
        return false;
    }
    const auto guarded = qScopeGuard([] { gpuguard::end(QStringLiteral("hdr")); });
#if defined(Q_OS_WIN)
    QRhiD3D11InitParams params;
    m_rhi.reset(QRhi::create(QRhi::D3D11, &params));
#elif defined(Q_OS_MACOS)
    QRhiMetalInitParams params;
    m_rhi.reset(QRhi::create(QRhi::Metal, &params));
#else
#if QT_CONFIG(vulkan)
    if (m_vulkan) {
        QRhiVulkanInitParams params;
        params.inst = m_vulkan.get();
        params.window = this;
        m_rhi.reset(QRhi::create(QRhi::Vulkan, &params));
    }
#endif
#if QT_CONFIG(opengl)
    if (!m_rhi && surfaceType() == QSurface::OpenGLSurface) {
        QRhiGles2InitParams params;
        params.fallbackSurface = m_fallbackSurface.get();
        params.window = this;
        m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
    }
#endif
#endif
    if (!m_rhi) {
        reason = tr("No graphics device for the output window");
        return false;
    }
    {
        const QRhiDriverInfo info = m_rhi->driverInfo();
        if (gpuguard::isUnfitDevice(QString::fromUtf8(info.deviceName), info.deviceType == QRhiDriverInfo::CpuDevice)) {
            reason = tr("%1 draws on the CPU: no HDR output from it").arg(QString::fromUtf8(info.deviceName));
            m_rhi.reset();
            return false;
        }
    }
    m_swapChain.reset(m_rhi->newSwapChain());
    m_swapChain->setWindow(this);
    // HDR10 where the display (and the API) can show it.
    hdr = m_swapChain->isFormatSupported(QRhiSwapChain::HDR10);
    if (hdr) {
        m_swapChain->setFormat(QRhiSwapChain::HDR10);
    } else {
        reason = screen() && screen()->name().isEmpty() ? tr("This display doesn't take HDR")
                                                          : tr("%1 doesn't take HDR (or HDR is off for it)").arg(screen() ? screen()->name() : QString());
    }
    m_pass.reset(m_swapChain->newCompatibleRenderPassDescriptor());
    m_swapChain->setRenderPassDescriptor(m_pass.get());
    m_renderer = std::make_unique<GpuRenderer>(m_rhi.get());
    if (!m_renderer->isValid()) {
        reason = tr("The output window's renderer couldn't start");
        hdr = false;
        release();
        return false;
    }
    m_hdrSwapChain = hdr;
    return true;
}

void HdrOutputWindow::resizeSwapChain()
{
    m_hasSwapChain = m_swapChain->createOrResize();
}

void HdrOutputWindow::render()
{
    if (!m_exposed || !init() || !m_rhi || !m_swapChain)
        return;
    if (!m_hasSwapChain || m_swapChain->currentPixelSize() != m_swapChain->surfacePixelSize())
        resizeSwapChain();
    if (!m_hasSwapChain)
        return;
    // Memory pressure: free the pools before the frame, as the monitors do.
    if (const quint64 serial = GpuRenderer::trimSerial(); serial != m_trimSeen && m_renderer) {
        m_trimSeen = serial;
        m_renderer->trim();
    }
    const QRhi::FrameOpResult begun = m_rhi->beginFrame(m_swapChain.get());
    if (begun == QRhi::FrameOpSwapChainOutOfDate) {
        resizeSwapChain();
        if (!m_hasSwapChain || m_rhi->beginFrame(m_swapChain.get()) != QRhi::FrameOpSuccess)
            return;
    } else if (begun == QRhi::FrameOpDeviceLost) {
        // A driver update, a reset, the GPU unplugged: everything made on
        // the device is gone. Start over at the next frame, a few times.
        release();
        if (++m_lost <= 3) {
            m_tried = false;
            QMetaObject::invokeMethod(this, [this] { requestUpdate(); }, Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(this, [this] { m_reason = tr("The graphics device was lost"); }, Qt::QueuedConnection);
        }
        return;
    } else if (begun != QRhi::FrameOpSuccess) {
        return;
    }
    QRhiCommandBuffer *cb = m_swapChain->currentFrameCommandBuffer();
    QRhiRenderTarget *target = m_swapChain->currentFrameRenderTarget();
    // The frame fitted to the window, black around it.
    const QSizeF out = QSizeF(m_swapChain->currentPixelSize());
    FrameLayers frame;
    {
        QMutexLocker lock(&m_frameLock);
        frame = m_frame;
    }
    const QSizeF frameSize(qMax(1, frame.width), qMax(1, frame.height));
    const double fit = std::min(out.width() / frameSize.width(), out.height() / frameSize.height());
    const QSizeF shown = frameSize * fit;
    const QRectF viewport(QPointF((out.width() - shown.width()) / 2, (out.height() - shown.height()) / 2), shown);
    m_renderer->render(cb, target, forOutput(frame, m_hdrSwapChain), viewport, Qt::black);
    if (m_rhi->endFrame(m_swapChain.get()) == QRhi::FrameOpDeviceLost) {
        release();
        if (++m_lost <= 3)
            m_tried = false;
        QMetaObject::invokeMethod(this, [this] { requestUpdate(); }, Qt::QueuedConnection);
        return;
    }
    m_lost = 0;
    QMetaObject::invokeMethod(this, [this] {
        ++m_frames;
        emit frameShown();
    }, Qt::QueuedConnection);
}

void HdrOutputWindow::exposeEvent(QExposeEvent *)
{
    m_exposed = isExposed() && nativeSurfaces();
    if (!isExposed())
        return;
    if (!nativeSurfaces()) {
        // Offscreen, minimal: no surface to make a swapchain for.
        m_reason = tr("The %1 platform has no display surface for the HDR window").arg(QGuiApplication::platformName());
        return;
    }
    requestRender();
}

bool HdrOutputWindow::event(QEvent *e)
{
    switch (e->type()) {
    case QEvent::UpdateRequest:
        requestRender();
        break;
    case QEvent::PlatformSurface:
        // The surface goes before the swapchain may: let go of it first.
        if (static_cast<QPlatformSurfaceEvent *>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            m_exposed = false;
            onWorker([this] {
                release();
                m_tried = false; // a new surface may come (shown again)
                m_lost = 0;
            });
        }
        break;
    default:
        break;
    }
    return QWindow::event(e);
}

void HdrOutputWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape)
        emit dismissRequested();
    QWindow::keyPressEvent(e);
}

void HdrOutputWindow::mouseDoubleClickEvent(QMouseEvent *e)
{
    emit dismissRequested();
    QWindow::mouseDoubleClickEvent(e);
}

bool HdrOutput::supported()
{
    if (!nativeSurfaces() || guardReason().isEmpty() == false)
        return false;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return true;
#else
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
#endif
}

QString HdrOutput::guardReason()
{
    // WARP, llvmpipe, a remote session's adapter, or a GPU the guard turned
    // off: a second device there is the crash the guard exists for.
    if (gpuguard::mode() == gpuguard::Mode::Off)
        return tr("The GPU is turned off for this session");
    if (interfacebackend::software())
        return tr("The interface draws on the CPU here, and the HDR window needs a GPU");
    QString why;
    if (gpuguard::blocked(QStringLiteral("ui"), &why) || gpuguard::blocked(QStringLiteral("hdr"), &why))
        return tr("The GPU is off after a graphics crash (%1)").arg(why);
    return QString();
}

QString HdrOutput::unsupportedReason()
{
    if (supported())
        return QString();
    if (const QString guard = guardReason(); !guard.isEmpty())
        return guard;
    if (!nativeSurfaces())
        return tr("The %1 platform has no display to send HDR to").arg(QGuiApplication::platformName());
    return tr("X11 has no HDR output; under Wayland the HDR window is used where the display offers HDR");
}

HdrOutput::HdrOutput(Player *player, QObject *parent) : QObject(parent), m_player(player) {}

HdrOutput::~HdrOutput() { close(); }

void HdrOutput::show(const QString &screenName, bool fullScreen)
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    QScreen *screen = nullptr;
    for (QScreen *s : screens)
        if (s->name() == screenName)
            screen = s;
    if (!screen)
        screen = screens.size() > 1 ? screens.at(1) : QGuiApplication::primaryScreen();
    if (!m_window) {
        m_window = new HdrOutputWindow(screen);
        m_window->setPlayer(m_player);
        connect(m_window, &HdrOutputWindow::frameShown, this, [this] {
            // The first frame settles hdr and reason.
            if (m_window && m_window->framesShown() == 1)
                emit changed();
        });
        connect(m_window, &HdrOutputWindow::dismissRequested, this, &HdrOutput::dismissed);
    } else {
        m_window->setScreen(screen);
    }
    if (screen)
        m_window->setGeometry(screen->geometry());
    if (fullScreen)
        m_window->showFullScreen();
    else
        m_window->show();
    emit changed();
}

void HdrOutput::close()
{
    if (!m_window)
        return;
    m_window->setPlayer(nullptr);
    delete m_window;
    m_window = nullptr;
    emit changed();
}
